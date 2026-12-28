#ifndef FLASH_STORE_H
#define FLASH_STORE_H

#include <stdbool.h>
#include <stdint.h>

enum { STORE_HEAT_VALID = 1, STORE_LIGHT_VALID = 2, STORE_VALID_MASK = 3,
       STORE_PROFILE_SHIFT = 2, STORE_PROFILE_MASK = 63 };

void store_init(void);
void store_poll(uint32_t now);
bool store_healthy(void);
bool store_idle(void);
uint8_t store_saved_limit(uint8_t fallback);
uint8_t store_saved_high_limit(void);
uint16_t store_log_count(void);
bool store_limits(uint8_t light_limit, uint8_t high_limit, uint32_t now);
bool store_log(uint16_t heat, uint16_t light, uint8_t brightness,
               uint8_t flags, uint8_t profile, uint32_t seconds, uint32_t now);

typedef struct {
    uint32_t sequence, seconds;
    uint16_t heat, light;
    uint8_t brightness, flags;
} LogReading;

enum { LOG_READ_BATCH_SLOTS = 4, LOG_RECORD_BYTES = 16 };

typedef struct {
    uint16_t slot, remaining;
    uint8_t sector, sectors_left, buffered_slots;
    uint8_t batch[LOG_READ_BATCH_SLOTS * LOG_RECORD_BYTES];
} LogReader;

typedef enum { LOG_READ_WAIT, LOG_READ_ITEM, LOG_READ_END, LOG_READ_ERROR } LogReadResult;

/* Call only with the flash idle and defer new writes until the export ends. */
bool store_read_begin(LogReader *reader, uint16_t count);
LogReadResult store_read_next(LogReader *reader, LogReading *reading);

#endif
