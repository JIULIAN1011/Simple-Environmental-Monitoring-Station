#include "serial_console.h"
#include "flash_store.h"
#include "stm32f10x.h"
#include <stdio.h>
#include <string.h>

enum { RX_SIZE = 64, TX_SIZE = 160, LINE_SIZE = 24 };
static uint8_t rx[RX_SIZE];
static volatile uint8_t rx_head, rx_tail;
static volatile bool rx_fault;
static char tx[TX_SIZE];
static uint8_t tx_cursor;
static volatile uint8_t tx_size;
static char line[LINE_SIZE];
static uint8_t line_size;
static bool discard_line;
static bool exporting;
static bool export_temperature;
static LogReader reader;

void console_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    (void)RCC->APB2ENR;
    /* PA9 TX alternate push-pull, PA10 RX input with pull-up. */
    GPIOA->BSRR = 1u << 10;
    GPIOA->CRH = (GPIOA->CRH & ~0x00000ff0u) | 0x000008a0u;
    USART1->BRR = (8000000u + 57600u) / 115200u;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    NVIC_EnableIRQ(USART1_IRQn);
}

void USART1_IRQHandler(void)
{
    const uint32_t status = USART1->SR;
    const uint32_t errors = USART_SR_ORE | USART_SR_NE | USART_SR_FE | USART_SR_PE;
    if (status & (USART_SR_RXNE | errors)) {
        const uint8_t data = (uint8_t)USART1->DR;
        const uint8_t next = (rx_head + 1u) % RX_SIZE;
        if ((status & errors) || next == rx_tail) rx_fault = true;
        else {
            rx[rx_head] = data;
            rx_head = next;
        }
    }
    if ((status & USART_SR_TXE) && (USART1->CR1 & USART_CR1_TXEIE)) {
        USART1->DR = (uint8_t)tx[tx_cursor++];
        if (tx_cursor == tx_size) {
            USART1->CR1 &= ~USART_CR1_TXEIE;
            tx_size = 0;
        }
    }
}

static void transmit(void)
{
    tx_cursor = 0;
    tx_size = (uint8_t)strlen(tx);
    if (tx_size != 0u) USART1->CR1 |= USART_CR1_TXEIE;
}

static void say(const char *text)
{
    snprintf(tx, sizeof(tx), "%s\r\n", text);
    transmit();
}

static unsigned dump_count(const char *args)
{
    unsigned count = 0;
    while (*args >= '0' && *args <= '9') {
        count = count * 10u + (unsigned)(*args++ - '0');
        if (count > 100u) return 0;
    }
    return *args == '\0' ? count : 0;
}

static void temperature_text(char *value, size_t size, Temperature temperature, const char *invalid)
{
    if (temperature.state != TEMP_ESTIMATE) {
        snprintf(value, size, "%s", invalid);
        return;
    }
    const unsigned tenths = (unsigned)temperature.tenths;
    snprintf(value, size, "%u.%u", tenths / 10u, tenths % 10u);
}

static void run_command(const ConsoleStatus *status)
{
    if (strcmp(line, "status") == 0) {
        snprintf(tx, sizeof(tx), "HEAT=%u LIGHT_ADC=%u LIGHT=%u%% VALID=%u%u LIMIT=%u%% ALARM=%u FLASH=%s REC=%u\r\n",
                 (unsigned)status->heat, (unsigned)status->light, (unsigned)status->brightness,
                 (unsigned)status->heat_ok, (unsigned)status->light_ok, (unsigned)status->limit,
                 (unsigned)status->alarm, store_healthy() ? "OK" : "ERR", (unsigned)store_log_count());
        transmit();
        return;
    }
    if (strcmp(line, "temp") == 0) {
        char value[12];
        temperature_text(value, sizeof(value), status->temperature, "NA");
        snprintf(tx, sizeof(tx),
                 "HEAT=%u TEMP_EST_C=%s STATE=%s CAL_ID=%u REF_C=%u.%u REF_ADC=%u ASSUMED_BETA_K=%u REF_ACC=UNKNOWN OLED=%s\r\n",
                 (unsigned)status->heat, value, temperature_state_name(status->temperature.state),
                 TEMP_CAL_ID, (unsigned)(TEMP_ANCHOR_TENTHS / 10), (unsigned)(TEMP_ANCHOR_TENTHS % 10),
                 TEMP_ANCHOR_ADC, TEMP_BETA_ASSUMED_K, status->oled_ack ? "ACK" : "ERR");
        transmit();
        return;
    }
    const bool requested_temperature = strncmp(line, "dump_temp ", 10) == 0;
    if (requested_temperature || strncmp(line, "dump ", 5) == 0) {
        const unsigned count = dump_count(line + (requested_temperature ? 10 : 5));
        if (count == 0u) say("Usage: dump <1-100>");
        else if (!store_healthy()) say("ERR FLASH");
        else if (!store_read_begin(&reader, (uint16_t)count)) say("BUSY FLASH; retry");
        else {
            exporting = true;
            export_temperature = requested_temperature;
            say(requested_temperature ?
                "seq,uptime_s,heat_adc,light_adc,brightness_pct,flags,cal_id,temp_est_c,temp_state" :
                "seq,uptime_s,heat_adc,light_adc,brightness_pct,flags");
        }
        return;
    }
    say("Commands: status | dump <1-100> | temp | dump_temp <1-100>");
}

static void export_next(void)
{
    LogReading reading;
    switch (store_read_next(&reader, &reading)) {
    case LOG_READ_ITEM: {
        const unsigned flags = reading.flags & STORE_VALID_MASK;
        if (export_temperature) {
            const unsigned profile = reading.flags >> STORE_PROFILE_SHIFT;
            const Temperature estimate = temperature_estimate(reading.heat, (flags & STORE_HEAT_VALID) != 0u, (uint8_t)profile);
            char value[12];
            temperature_text(value, sizeof(value), estimate, "");
            snprintf(tx, sizeof(tx), "%lu,%lu,%u,%u,%u,%u,%u,%s,%s\r\n",
                     (unsigned long)reading.sequence, (unsigned long)reading.seconds,
                     (unsigned)reading.heat, (unsigned)reading.light, (unsigned)reading.brightness,
                     flags, profile, value, temperature_state_name(estimate.state));
        } else {
            snprintf(tx, sizeof(tx), "%lu,%lu,%u,%u,%u,%u\r\n",
                     (unsigned long)reading.sequence, (unsigned long)reading.seconds,
                     (unsigned)reading.heat, (unsigned)reading.light,
                     (unsigned)reading.brightness, flags);
        }
        transmit();
        break;
    }
    case LOG_READ_END:
        exporting = false;
        say("END");
        break;
    case LOG_READ_ERROR:
        exporting = false;
        say("ERR FLASH");
        break;
    default:
        break;
    }
}

bool console_exporting(void) { return exporting; }

void console_poll(const ConsoleStatus *status)
{
    if (tx_size != 0u) return;
    if (exporting) {
        export_next();
        return;
    }
    if (rx_fault) {
        NVIC_DisableIRQ(USART1_IRQn);
        rx_tail = rx_head;
        rx_fault = false;
        NVIC_EnableIRQ(USART1_IRQn);
        discard_line = true;
        line_size = 0;
    }
    while (rx_tail != rx_head) {
        const char ch = (char)rx[rx_tail];
        rx_tail = (rx_tail + 1u) % RX_SIZE;
        if (ch == '\r' || ch == '\n') {
            if (discard_line) {
                discard_line = false;
                line_size = 0;
                say("ERR INPUT; retry");
                return;
            }
            if (line_size == 0u) continue;
            line[line_size] = '\0';
            run_command(status);
            line_size = 0;
            return;
        }
        if (!discard_line) {
            if (line_size >= LINE_SIZE - 1u || ch < ' ' || ch > '~') discard_line = true;
            else line[line_size++] = ch;
        }
    }
}
