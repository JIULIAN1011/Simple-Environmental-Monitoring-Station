#include "flash_store.h"
#include "stm32f10x.h"
#include "temperature.h"
#include <string.h>

enum {
    SECTOR_SIZE = 4096, PAGE_SIZE = 256, RECORD_SIZE = LOG_RECORD_BYTES,
    RECORDS_PER_SECTOR = SECTOR_SIZE / RECORD_SIZE,
    SECTOR_COUNT = 10, FIRST_LOG_SECTOR = 2,
    LOG_BITMAP_BYTES = (RECORDS_PER_SECTOR + 7) / 8,
    SETTING_TYPE = 0x51, LOG_TYPE = 0x4c
};

typedef struct {
    uint16_t next;
    uint16_t valid;
    bool foreign;
} Sector;

typedef struct {
    uint8_t first, end, type, newest_sector;
    bool has_record;
    uint32_t newest_sequence;
} Journal;

static Sector sectors[SECTOR_COUNT];
static Journal settings = { .first = 0, .end = 2, .type = SETTING_TYPE };
static Journal logs = { .first = FIRST_LOG_SECTOR, .end = SECTOR_COUNT, .type = LOG_TYPE };
static uint8_t log_bitmap[SECTOR_COUNT - FIRST_LOG_SECTOR][LOG_BITMAP_BYTES];
static uint32_t base;
static uint8_t saved_limit;
static uint8_t saved_high_limit;
static uint16_t log_count;
static bool healthy;

typedef enum { IDLE, ERASING, WRITING, COMMITTING } Phase;
static struct {
    Journal *journal;
    Phase phase;
    uint8_t sector;
    uint8_t data[RECORD_SIZE];
    uint32_t address, sequence, started;
} operation;

static bool spi_wait(uint16_t mask, bool set)
{
    for (unsigned i = 0; i < 512; ++i) {
        if (((SPI1->SR & mask) != 0u) == set) return true;
    }
    return false;
}

static bool spi_byte(uint8_t tx, uint8_t *rx)
{
    if (!spi_wait(SPI_SR_TXE, true)) return false;
    SPI1->DR = tx;
    if (!spi_wait(SPI_SR_RXNE, true)) return false;
    *rx = (uint8_t)SPI1->DR;
    return true;
}

static bool send(uint8_t value)
{
    uint8_t unused;
    return spi_byte(value, &unused);
}

static bool finish(bool ok)
{
    const bool idle = spi_wait(SPI_SR_BSY, false);
    GPIOA->BSRR = 1u << 4;
    return ok && idle;
}

static bool flash_address(uint8_t command, uint32_t address)
{
    GPIOA->BRR = 1u << 4;
    return send(command) && send((uint8_t)(address >> 16)) &&
           send((uint8_t)(address >> 8)) && send((uint8_t)address);
}

static bool flash_status(uint8_t *status)
{
    GPIOA->BRR = 1u << 4;
    const bool ok = send(0x05) && spi_byte(0xff, status);
    return finish(ok);
}

static bool write_enable(void)
{
    GPIOA->BRR = 1u << 4;
    if (!finish(send(0x06))) return false;
    uint8_t status;
    return flash_status(&status) && (status & 3u) == 2u;
}

static bool flash_read(uint32_t address, uint8_t *data, unsigned size)
{
    bool ok = flash_address(0x03, address);
    for (unsigned i = 0; i < size && ok; ++i) ok = spi_byte(0xff, &data[i]);
    return finish(ok);
}

static bool flash_program(uint32_t address, const uint8_t *data, unsigned size)
{
    if ((address % PAGE_SIZE) + size > PAGE_SIZE || !write_enable()) return false;
    bool ok = flash_address(0x02, address);
    for (unsigned i = 0; i < size && ok; ++i) ok = send(data[i]);
    return finish(ok);
}

static bool erased(const uint8_t *record)
{
    for (unsigned i = 0; i < RECORD_SIZE; ++i) {
        if (record[i] != 0xffu) return false;
    }
    return true;
}

static uint16_t record_crc(const uint8_t *record)
{
    uint16_t crc = 0xffff;
    for (unsigned i = 1; i < 14; ++i) {
        crc ^= (uint16_t)record[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000u) != 0u ? 0x1021u : 0u));
        }
    }
    return crc;
}

static void write_le(uint8_t *out, uint32_t value, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) out[i] = (uint8_t)(value >> (8u * i));
}

static uint32_t read_le(const uint8_t *in, unsigned count)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < count; ++i) value |= (uint32_t)in[i] << (8u * i);
    return value;
}

static uint32_t sector_address(uint8_t sector)
{
    return base + (uint32_t)sector * SECTOR_SIZE;
}

static bool log_slot_valid(uint8_t sector, unsigned slot)
{
    return (log_bitmap[sector - FIRST_LOG_SECTOR][slot / 8u] & (1u << (slot % 8u))) != 0u;
}

static void mark_log_slot(uint8_t sector, unsigned slot)
{
    log_bitmap[sector - FIRST_LOG_SECTOR][slot / 8u] |= (uint8_t)(1u << (slot % 8u));
}

static bool scan(Journal *journal)
{
    uint8_t page[PAGE_SIZE];
    journal->newest_sector = journal->first;
    for (uint8_t sector = journal->first; sector < journal->end; ++sector) {
        for (unsigned offset = 0; offset < SECTOR_SIZE; offset += PAGE_SIZE) {
            if (!flash_read(sector_address(sector) + offset, page, PAGE_SIZE)) return false;
            for (unsigned col = 0; col < PAGE_SIZE; col += RECORD_SIZE) {
                const uint8_t *record = &page[col];
                if (erased(record)) continue;
                sectors[sector].next = (uint16_t)((offset + col) / RECORD_SIZE + 1u);
                if (record[1] != journal->type) {
                    sectors[sector].foreign = true;
                    continue;
                }
                if (record[0] != 0u || record_crc(record) != read_le(record + 14, 2)) continue;
                if (journal->type == SETTING_TYPE && (record[3] < 1u || record[3] > 95u)) continue;

                if (journal->type == LOG_TYPE) mark_log_slot(sector, sectors[sector].next - 1u);
                ++sectors[sector].valid;
                const uint32_t sequence = read_le(record + 4, 4);
                const uint32_t delta = sequence - journal->newest_sequence;
                if (!journal->has_record || (delta != 0u && delta < 0x80000000u)) {
                    journal->has_record = true;
                    journal->newest_sequence = sequence;
                    journal->newest_sector = sector;
                    if (journal->type == SETTING_TYPE) {
                        saved_limit = record[3];
                        saved_high_limit = record[2];
                    }
                }
            }
        }
        if (sectors[sector].foreign) return false;
        if (journal->type == LOG_TYPE) log_count += sectors[sector].valid;
    }
    return true;
}

void store_init(void)
{
    GPIOA->BSRR = 1u << 4;
    /* PA5 SCK and PA7 MOSI alternate function, PA6 MISO floating input. */
    GPIOA->CRL = (GPIOA->CRL & ~0xfff00000u) | 0xa4a00000u;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->APB2ENR;
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_BR_1 | SPI_CR1_SPE;
    uint8_t manufacturer = 0, family = 0, capacity = 0;
    GPIOA->BRR = 1u << 4;
    bool ok = send(0x9f) && spi_byte(0xff, &manufacturer) &&
              spi_byte(0xff, &family) && spi_byte(0xff, &capacity);
    if (!finish(ok) || manufacturer != 0xefu || family != 0x40u ||
        capacity < 0x15u || capacity > 0x18u) return;
    base = (1u << capacity) - SECTOR_COUNT * SECTOR_SIZE;
    uint8_t status;
    healthy = flash_status(&status) && (status & 1u) == 0u &&
              scan(&settings) && scan(&logs);
}

bool store_healthy(void) { return healthy; }
bool store_idle(void) { return healthy && operation.phase == IDLE; }
uint8_t store_saved_limit(uint8_t fallback) { return settings.has_record ? saved_limit : fallback; }
uint8_t store_saved_high_limit(void)
{
    /* Zero in this byte was reserved by the earlier settings format. */
    return saved_high_limit >= MIN_HIGH_LIMIT_C && saved_high_limit <= MAX_HIGH_LIMIT_C
           ? saved_high_limit : DEFAULT_HIGH_LIMIT_C;
}
uint16_t store_log_count(void) { return log_count; }

static bool write_body(uint32_t now)
{
    operation.address = sector_address(operation.sector) +
                        (uint32_t)sectors[operation.sector].next * RECORD_SIZE;
    if (!flash_program(operation.address + 1u, operation.data + 1, RECORD_SIZE - 1u)) return false;
    operation.phase = WRITING;
    operation.started = now;
    return true;
}

static bool start(Journal *journal, uint8_t flags, uint8_t value,
                  uint32_t seconds, uint32_t readings, uint32_t now)
{
    if (!store_idle()) return false;
    uint8_t sector = journal->newest_sector;
    const bool rotate = sectors[sector].next >= RECORDS_PER_SECTOR;
    if (rotate && ++sector == journal->end) sector = journal->first;
    if (sectors[sector].foreign) {
        healthy = false;
        return false;
    }
    operation.journal = journal;
    operation.sector = sector;
    operation.sequence = journal->has_record ? journal->newest_sequence + 1u : 1u;
    operation.data[0] = 0xff;
    operation.data[1] = journal->type;
    operation.data[2] = flags;
    operation.data[3] = value;
    write_le(operation.data + 4, operation.sequence, 4);
    write_le(operation.data + 8, seconds, 3);
    write_le(operation.data + 11, readings, 3);
    write_le(operation.data + 14, record_crc(operation.data), 2);

    if (rotate && sectors[sector].next != 0u) {
        healthy = write_enable() && finish(flash_address(0x20, sector_address(sector)));
        if (healthy) {
            operation.phase = ERASING;
            operation.started = now;
        }
    } else {
        healthy = write_body(now);
    }
    return healthy;
}

bool store_limits(uint8_t light_limit, uint8_t high_limit, uint32_t now)
{
    return start(&settings, high_limit, light_limit, 0, 0, now);
}

bool store_log(uint16_t heat, uint16_t light, uint8_t brightness,
               uint8_t flags, uint8_t profile, uint32_t seconds, uint32_t now)
{
    const uint8_t tagged_flags = (flags & STORE_VALID_MASK) |
                                 ((profile & STORE_PROFILE_MASK) << STORE_PROFILE_SHIFT);
    return start(&logs, tagged_flags, brightness, seconds, ((uint32_t)heat << 12) | light, now);
}

void store_poll(uint32_t now)
{
    if (!healthy || operation.phase == IDLE) return;
    uint8_t status;
    if (!flash_status(&status)) {
        healthy = false;
        return;
    }
    if (status & 1u) {
        const uint32_t timeout = operation.phase == ERASING ? 500u : 20u;
        if (now - operation.started > timeout) healthy = false;
        return;
    }

    Sector *sector = &sectors[operation.sector];
    Journal *journal = operation.journal;
    uint8_t record[RECORD_SIZE];
    const uint8_t committed = 0;
    switch (operation.phase) {
    case ERASING:
        if (!flash_read(sector_address(operation.sector), record, RECORD_SIZE) || !erased(record)) {
            healthy = false;
            break;
        }
        if (journal->type == LOG_TYPE) {
            log_count -= sector->valid;
            memset(log_bitmap[operation.sector - FIRST_LOG_SECTOR], 0, LOG_BITMAP_BYTES);
        }
        *sector = (Sector){0};
        healthy = write_body(now);
        break;
    case WRITING:
        healthy = flash_read(operation.address, record, RECORD_SIZE) &&
                  memcmp(record, operation.data, RECORD_SIZE) == 0 &&
                  flash_program(operation.address, &committed, 1);
        operation.phase = COMMITTING;
        operation.started = now;
        break;
    case COMMITTING:
        operation.data[0] = committed;
        healthy = flash_read(operation.address, record, RECORD_SIZE) &&
                  memcmp(record, operation.data, RECORD_SIZE) == 0;
        if (healthy) {
            if (journal->type == LOG_TYPE) mark_log_slot(operation.sector, sector->next);
            ++sector->next;
            ++sector->valid;
            journal->has_record = true;
            journal->newest_sector = operation.sector;
            journal->newest_sequence = operation.sequence;
            if (journal->type == LOG_TYPE) ++log_count;
            else {
                saved_limit = operation.data[3];
                saved_high_limit = operation.data[2];
            }
        }
        operation.phase = IDLE;
        break;
    default:
        break;
    }
}

bool store_read_begin(LogReader *reader, uint16_t count)
{
    if (!store_idle()) return false;
    reader->sector = logs.newest_sector;
    reader->slot = sectors[reader->sector].next;
    reader->remaining = count < log_count ? count : log_count;
    reader->sectors_left = logs.end - logs.first;
    reader->buffered_slots = 0;
    return true;
}

LogReadResult store_read_next(LogReader *reader, LogReading *reading)
{
    if (!store_idle()) return LOG_READ_ERROR;
    /* Limit scanning time per main-loop pass, including uncommitted slots. */
    for (unsigned budget = 0; budget < 8; ++budget) {
        if (reader->remaining == 0u || reader->sectors_left == 0u) return LOG_READ_END;
        if (reader->slot == 0u) {
            if (--reader->sectors_left == 0u) return LOG_READ_END;
            reader->sector = reader->sector == logs.first ? logs.end - 1u : reader->sector - 1u;
            reader->slot = sectors[reader->sector].next;
            continue;
        }
        if (reader->buffered_slots == 0u) {
            if (!log_slot_valid(reader->sector, reader->slot - 1u)) {
                --reader->slot;
                continue;
            }
            unsigned limit = LOG_READ_BATCH_SLOTS;
            if (limit > reader->remaining) limit = reader->remaining;
            if (limit > reader->slot) limit = reader->slot;
            unsigned slots = 1;
            while (slots < limit && log_slot_valid(reader->sector, reader->slot - 1u - slots)) {
                ++slots;
            }
            const uint32_t address = sector_address(reader->sector) +
                                     (reader->slot - slots) * RECORD_SIZE;
            if (!flash_read(address, reader->batch, slots * RECORD_SIZE)) {
                healthy = false;
                return LOG_READ_ERROR;
            }
            reader->buffered_slots = (uint8_t)slots;
        }
        /* SPI reads in ascending address order; export newest first. */
        --reader->slot;
        const uint8_t *record = &reader->batch[--reader->buffered_slots * RECORD_SIZE];
        if (record[0] != 0u || record[1] != LOG_TYPE ||
            record_crc(record) != read_le(record + 14, 2)) continue;
        const uint32_t counts = read_le(record + 11, 3);
        reading->sequence = read_le(record + 4, 4);
        reading->seconds = read_le(record + 8, 3);
        reading->heat = (uint16_t)(counts >> 12);
        reading->light = (uint16_t)(counts & 0xfffu);
        reading->brightness = record[3];
        reading->flags = record[2];
        --reader->remaining;
        return LOG_READ_ITEM;
    }
    return LOG_READ_WAIT;
}
