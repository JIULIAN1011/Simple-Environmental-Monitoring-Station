#ifndef TEMPERATURE_H
#define TEMPERATURE_H

#include <stdbool.h>
#include <stdint.h>

/* One-point user reference. Beta is assumed, not identified for this NTC. */
#define TEMP_CAL_ID 1u
#define TEMP_ANCHOR_ADC 1864u
#define TEMP_ANCHOR_TENTHS 280
#define TEMP_BETA_ASSUMED_K 3950u
#define TEMP_MIN_TENTHS 200
#define TEMP_MAX_TENTHS 360
#define DEFAULT_HIGH_LIMIT_C 32u
#define MIN_HIGH_LIMIT_C 21u
#define MAX_HIGH_LIMIT_C 36u
#define HIGH_LIMIT_HYSTERESIS_TENTHS 10

typedef enum {
    TEMP_ESTIMATE, TEMP_NO_PROFILE, TEMP_ADC_ERROR, TEMP_SHORT_LIKE,
    TEMP_OPEN_LIKE, TEMP_OUT_OF_RANGE
} TempState;

typedef struct {
    TempState state;
    int16_t tenths;
} Temperature;

Temperature temperature_estimate(uint16_t adc, bool valid, uint8_t profile);
bool temperature_alarm(Temperature temperature, uint16_t adc, uint8_t limit_c, bool active);
const char *temperature_state_name(TempState state);

#endif
