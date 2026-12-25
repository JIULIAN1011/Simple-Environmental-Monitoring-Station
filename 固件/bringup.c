#include "stm32f10x.h"
#include "flash_store.h"
#include "serial_console.h"
#include "dashboard.h"
#include <string.h>
#include <stdbool.h>

#define OLED_SCL (1u << 8)
#define OLED_SDA (1u << 9)
#define LED_PC13 (1u << 13)
#define FLASH_CS (1u << 4)
#define BUZZER (1u << 12)
#define ADC_LIGHT 1u
#define ADC_HEAT 2u
#define LIGHT_DARK_ADC 2200u
#define LIGHT_DESK_ADC 900u
#define LIGHT_HYSTERESIS 5u
#define DEFAULT_LIGHT_LIMIT 25u
#define ENCODER_EDGES_PER_STEP 4
#define ENCODER_INPUTS 0x03u
#define ENCODER_SWITCH (1u << 10)
#define SWITCH_DEBOUNCE_MS 25u

static volatile uint32_t milliseconds;
static volatile uint8_t light_limit = DEFAULT_LIGHT_LIMIT;
static volatile uint8_t high_limit = DEFAULT_HIGH_LIMIT_C;
static volatile bool editing_heat;
static uint8_t encoder_previous;
static int8_t encoder_edges;
static uint8_t switch_ticks;
static bool switch_down;

/* Use the reset clock configuration: HSI at 8 MHz and no PLL. */
uint32_t SystemCoreClock = 8000000u;
void SystemInit(void) {}

static void delay_us(uint32_t us)
{
    uint32_t start = SysTick->VAL;
    while (((start - SysTick->VAL) & SysTick_LOAD_RELOAD_Msk) < us * 8u) {}
}

static void board_init(void)
{
    SysTick->LOAD = SysTick_LOAD_RELOAD_Msk;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;

    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN |
                   RCC_APB2ENR_IOPCEN | RCC_APB2ENR_ADC1EN;
    (void)RCC->APB2ENR;
    GPIOA->BSRR = FLASH_CS;
    GPIOB->BSRR = OLED_SCL | OLED_SDA | BUZZER | ENCODER_SWITCH;
    GPIOC->BSRR = LED_PC13;
    /* PA1/PA2 analog, PA4 output; OLED open drain, buzzer and LED push-pull. */
    GPIOA->CRL = (GPIOA->CRL & ~0x000f0ff0u) | 0x00020000u;
    GPIOB->CRH = (GPIOB->CRH & ~0x000f0fffu) | 0x00020866u;
    GPIOC->CRH = (GPIOC->CRH & ~0x00f00000u) | 0x00200000u;

    /* PB0/PB1 have input pull-ups. Decode in a timer ISR during OLED transfers. */
    GPIOB->BSRR = ENCODER_INPUTS;
    GPIOB->CRL = (GPIOB->CRL & ~0xffu) | 0x88u;
    encoder_previous = (uint8_t)(GPIOB->IDR & ENCODER_INPUTS);
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    (void)RCC->APB1ENR;
    TIM2->PSC = 7u;
    TIM2->ARR = 999u;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->SR = 0;
    TIM2->DIER = TIM_DIER_UIE;
    NVIC_EnableIRQ(TIM2_IRQn);
    TIM2->CR1 = TIM_CR1_CEN;
}

void TIM2_IRQHandler(void)
{
    static const int8_t transition[16] = {
        0, 1, -1, 0, -1, 0, 0, 1, 1, 0, 0, -1, 0, -1, 1, 0
    };
    TIM2->SR = 0;
    ++milliseconds;

    const uint32_t inputs = GPIOB->IDR;
    const uint8_t current = (uint8_t)(inputs & ENCODER_INPUTS);
    const bool pressed = (inputs & ENCODER_SWITCH) == 0u;
    if (pressed == switch_down) {
        switch_ticks = 0;
    } else if (++switch_ticks == SWITCH_DEBOUNCE_MS) {
        switch_ticks = 0;
        switch_down = pressed;
        if (pressed) {
            editing_heat = !editing_heat;
            encoder_previous = current;
            encoder_edges = 0;
        }
    }
    const uint8_t previous = encoder_previous;
    if (current == previous) return;
    encoder_previous = current;
    if ((current ^ previous) == ENCODER_INPUTS) {
        encoder_edges = 0;
        return;
    }
    encoder_edges += transition[(previous << 2) | current];
    volatile uint8_t *setting = editing_heat ? &high_limit : &light_limit;
    const uint8_t minimum = editing_heat ? MIN_HIGH_LIMIT_C : 1u;
    const uint8_t maximum = editing_heat ? MAX_HIGH_LIMIT_C : 95u;
    if (encoder_edges >= ENCODER_EDGES_PER_STEP) {
        if (*setting < maximum) ++*setting;
        encoder_edges = 0;
    } else if (encoder_edges <= -ENCODER_EDGES_PER_STEP) {
        if (*setting > minimum) --*setting;
        encoder_edges = 0;
    }
}

static bool wait_clear(volatile uint32_t *reg, uint32_t mask)
{
    const uint32_t start = SysTick->VAL;
    while ((*reg & mask) != 0u) {
        if (((start - SysTick->VAL) & SysTick_LOAD_RELOAD_Msk) >= 8000u) {
            return false;
        }
    }
    return true;
}

static bool adc_init(void)
{
    ADC1->CR2 = ADC_CR2_ADON;
    delay_us(10);
    ADC1->CR2 |= ADC_CR2_RSTCAL;
    if (!wait_clear(&ADC1->CR2, ADC_CR2_RSTCAL)) return false;
    ADC1->CR2 |= ADC_CR2_CAL;
    if (!wait_clear(&ADC1->CR2, ADC_CR2_CAL)) return false;
    /* Long acquisition time for the resistor-divider outputs. */
    ADC1->SMPR2 = (7u << (3u * ADC_LIGHT)) | (7u << (3u * ADC_HEAT));
    ADC1->CR2 |= ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG;
    return true;
}

static bool adc_average(uint32_t channel, uint16_t *average)
{
    uint32_t total = 0;
    ADC1->SQR3 = channel;
    for (unsigned i = 0; i < 16; ++i) {
        ADC1->CR2 |= ADC_CR2_SWSTART;
        const uint32_t start = SysTick->VAL;
        while ((ADC1->SR & ADC_SR_EOC) == 0u) {
            if (((start - SysTick->VAL) & SysTick_LOAD_RELOAD_Msk) >= 8000u) {
                return false;
            }
        }
        total += ADC1->DR;
    }
    *average = (uint16_t)((total + 8u) / 16u);
    return true;
}

static uint8_t relative_light(uint16_t raw)
{
    if (raw >= LIGHT_DARK_ADC) return 0u;
    if (raw <= LIGHT_DESK_ADC) return 100u;
    const uint32_t span = LIGHT_DARK_ADC - LIGHT_DESK_ADC;
    return (uint8_t)(((LIGHT_DARK_ADC - raw) * 100u + span / 2u) / span);
}

static bool low_light_alarm(bool valid, bool active, uint8_t level, uint8_t limit)
{
    return valid && (level <= limit || (active && level < limit + LIGHT_HYSTERESIS));
}

static void i2c_stop(void)
{
    GPIOB->BRR = OLED_SDA;
    delay_us(5);
    GPIOB->BSRR = OLED_SCL;
    delay_us(5);
    GPIOB->BSRR = OLED_SDA;
    delay_us(5);
}

static bool i2c_write(uint8_t value)
{
    for (unsigned bit = 0; bit < 8; ++bit) {
        if ((value & 0x80u) != 0u) GPIOB->BSRR = OLED_SDA;
        else GPIOB->BRR = OLED_SDA;
        delay_us(5);
        GPIOB->BSRR = OLED_SCL;
        delay_us(5);
        GPIOB->BRR = OLED_SCL;
        value <<= 1;
    }
    GPIOB->BSRR = OLED_SDA;
    delay_us(5);
    GPIOB->BSRR = OLED_SCL;
    delay_us(5);
    const bool acknowledged = (GPIOB->IDR & OLED_SDA) == 0u;
    GPIOB->BRR = OLED_SCL;
    return acknowledged;
}

static bool oled_begin(uint8_t address, uint8_t control)
{
    GPIOB->BSRR = OLED_SCL | OLED_SDA;
    delay_us(5);
    if ((GPIOB->IDR & (OLED_SCL | OLED_SDA)) != (OLED_SCL | OLED_SDA)) return false;
    GPIOB->BRR = OLED_SDA;
    delay_us(5);
    GPIOB->BRR = OLED_SCL;
    if (i2c_write(address << 1) && i2c_write(control)) return true;
    i2c_stop();
    return false;
}

static bool oled_commands(uint8_t address, const uint8_t *commands, unsigned count)
{
    if (!oled_begin(address, 0x00)) return false;
    bool ok = true;
    for (unsigned i = 0; i < count && ok; ++i) ok = i2c_write(commands[i]);
    i2c_stop();
    return ok;
}

static bool oled_page(uint8_t address, unsigned page)
{
    const uint8_t cursor[] = {0xb0u | page, 0x00, 0x10};
    return oled_commands(address, cursor, sizeof(cursor)) && oled_begin(address, 0x40);
}

static uint8_t oled_init(void)
{
    const uint8_t setup[] = {
        0xae, 0xd5, 0x80, 0xa8, 0x3f, 0xd3, 0x00, 0x40, 0x8d, 0x14,
        0x20, 0x02, 0xa1, 0xc8, 0xda, 0x12, 0x81, 0x7f, 0xd9, 0xf1,
        0xdb, 0x40, 0xa4, 0xa6, 0x2e
    };
    for (uint8_t address = 0x3c; address <= 0x3d; ++address) {
        if (!oled_commands(address, setup, sizeof(setup))) continue;
        bool ok = true;
        for (unsigned page = 0; page < 8 && ok; ++page) {
            ok = oled_page(address, page);
            if (!ok) break;
            for (unsigned column = 0; column < 128 && ok; ++column) ok = i2c_write(0);
            i2c_stop();
        }
        const uint8_t on = 0xaf;
        if (ok && oled_commands(address, &on, 1)) return address;
    }
    return 0;
}

static uint8_t frame[OLED_FRAME_BYTES];
static uint8_t sent_frame[OLED_FRAME_BYTES];
static uint8_t sent_pages;
static unsigned next_page;

static bool oled_flush_one_page(uint8_t address)
{
    for (unsigned i = 0; i < OLED_PAGES; ++i) {
        const unsigned page = (next_page + i) % OLED_PAGES;
        const unsigned offset = page * OLED_WIDTH;
        const uint8_t mask = (uint8_t)(1u << page);
        if ((sent_pages & mask) &&
            memcmp(&frame[offset], &sent_frame[offset], OLED_WIDTH) == 0) continue;
        if (!oled_page(address, page)) return false;
        bool ok = true;
        for (unsigned column = 0; column < OLED_WIDTH && ok; ++column) {
            ok = i2c_write(frame[offset + column]);
        }
        i2c_stop();
        if (!ok) return false;
        memcpy(&sent_frame[offset], &frame[offset], OLED_WIDTH);
        sent_pages |= mask;
        next_page = (page + 1u) % OLED_PAGES;
        return true;
    }
    return true;
}

int main(void)
{
    board_init();
    console_init();
    const bool adc_ready = adc_init();
    delay_us(100000);
    uint8_t oled = oled_init();
    store_init();
    light_limit = store_saved_limit(DEFAULT_LIGHT_LIMIT);
    high_limit = store_saved_high_limit();
    bool led_on = false;
    bool light_alarm = false;
    bool high_alarm = false;
    bool heat_ok = false;
    bool light_ok = false;
    uint16_t heat = 0;
    uint16_t light = 0;
    uint8_t brightness = 0;
    uint8_t shown_limit = 0;
    uint8_t shown_high = 0;
    bool shown_mode = false;
    Temperature temperature = {TEMP_ADC_ERROR, 0};
    uint8_t observed_limit = light_limit;
    uint8_t observed_high = high_limit;
    uint32_t last_sample = milliseconds - 250u;
    uint32_t last_led = milliseconds;
    uint32_t last_oled_probe = milliseconds;
    uint32_t last_edit = milliseconds;
    uint32_t last_log = milliseconds - 60000u;
    uint32_t last_second = 0;
    uint32_t uptime_seconds = 0;
    uint32_t alarm_start = 0;

    for (;;) {
        const uint32_t now = milliseconds;
        const uint8_t limit = light_limit;
        const uint8_t high = high_limit;
        const bool heat_mode = editing_heat;
        const uint32_t elapsed_seconds = (now - last_second) / 1000u;
        uptime_seconds += elapsed_seconds;
        last_second += elapsed_seconds * 1000u;
        if (limit != observed_limit || high != observed_high) {
            observed_limit = limit;
            observed_high = high;
            last_edit = now;
        }
        const bool sampled = now - last_sample >= 250u;
        if (sampled) {
            last_sample = now;
            heat_ok = adc_ready && adc_average(ADC_HEAT, &heat);
            light_ok = adc_ready && adc_average(ADC_LIGHT, &light);
            if (light_ok) brightness = relative_light(light);
            temperature = temperature_estimate(heat, heat_ok, TEMP_CAL_ID);
        }

        const bool was_alarming = light_alarm || high_alarm;
        light_alarm = low_light_alarm(light_ok, light_alarm, brightness, limit);
        high_alarm = temperature_alarm(temperature, heat, high, high_alarm);
        const bool alarming = light_alarm || high_alarm;
        if (alarming && !was_alarming) alarm_start = now;
        if (alarming && (now - alarm_start) % 500u < 150u) GPIOB->BRR = BUZZER;
        else GPIOB->BSRR = BUZZER;

        store_poll(now);
        const ConsoleStatus console_status = {
            .heat = heat, .light = light, .brightness = brightness, .limit = limit,
            .heat_ok = heat_ok, .light_ok = light_ok, .alarm = light_alarm,
            .temperature = temperature, .oled_ack = oled != 0u && sent_pages == 0xffu
        };
        console_poll(&console_status);
        const bool pending_limits = limit != store_saved_limit(DEFAULT_LIGHT_LIMIT) ||
                                    high != store_saved_high_limit();
        if (store_idle() && !console_exporting()) {
            if (pending_limits && now - last_edit >= 2000u) {
                store_limits(limit, high, now);
            } else if (now - last_log >= 60000u) {
                const uint8_t flags = (heat_ok ? STORE_HEAT_VALID : 0u) |
                                      (light_ok ? STORE_LIGHT_VALID : 0u);
                if (store_log(heat, light, brightness, flags, TEMP_CAL_ID, uptime_seconds, now)) last_log = now;
            }
        }

        if (now - last_led >= 500u) {
            last_led = now;
            led_on = !led_on;
            if (led_on) GPIOC->BRR = LED_PC13;
            else GPIOC->BSRR = LED_PC13;
        }
        if (sampled || shown_limit != limit || shown_high != high || shown_mode != heat_mode) {
            shown_limit = limit;
            shown_high = high;
            shown_mode = heat_mode;
            StorageState storage = STORAGE_READY;
            if (!store_healthy()) storage = STORAGE_ERROR;
            else if (!store_idle()) storage = STORAGE_WRITING;
            else if (pending_limits) storage = STORAGE_PENDING;
            const Dashboard view = {
                .temperature = temperature, .records = store_log_count(),
                .brightness = brightness, .limit = limit, .high_limit = high,
                .light_valid = light_ok, .light_alarm = light_alarm, .high_alarm = high_alarm,
                .editing_heat = heat_mode, .storage = storage
            };
            dashboard_draw(frame, &view);
        }
        if (oled == 0u && now - last_oled_probe >= 1000u) {
            last_oled_probe = now;
            oled = oled_init();
            sent_pages = 0;
        }
        if (oled != 0u && !oled_flush_one_page(oled)) {
            oled = 0;
            sent_pages = 0;
        }
        delay_us(1000);
    }
}
