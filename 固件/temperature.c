#include "temperature.h"

static const uint16_t curve[] = {
#include "temperature_curve.inc"
};

Temperature temperature_estimate(uint16_t adc, bool valid, uint8_t profile)
{
    if (profile != TEMP_CAL_ID) return (Temperature){TEMP_NO_PROFILE, 0};
    if (!valid || adc > 4095u) return (Temperature){TEMP_ADC_ERROR, 0};
    if (adc <= 16u) return (Temperature){TEMP_SHORT_LIKE, 0};
    if (adc >= 4079u) return (Temperature){TEMP_OPEN_LIKE, 0};

    unsigned a = 0;
    unsigned b = sizeof(curve) / sizeof(curve[0]) - 1;
    if (adc > curve[a] || adc < curve[b]) return (Temperature){TEMP_OUT_OF_RANGE, 0};
    while (b - a > 1u) {
        const unsigned mid = (a + b) / 2u;
        if (adc > curve[mid]) b = mid;
        else a = mid;
    }
    const unsigned nearest = curve[a] - adc <= adc - curve[b] ? a : b;
    return (Temperature){TEMP_ESTIMATE, TEMP_MIN_TENTHS + (int16_t)nearest};
}

bool temperature_alarm(Temperature temperature, uint16_t adc, uint8_t limit_c, bool active)
{
    /* Above the model's display range, a valid hot-side reading still alarms. */
    if (temperature.state == TEMP_OUT_OF_RANGE) return adc < TEMP_ANCHOR_ADC;
    if (temperature.state != TEMP_ESTIMATE) return false;
    const int threshold = (int)limit_c * 10;
    return temperature.tenths >= threshold ||
           (active && temperature.tenths > threshold - HIGH_LIMIT_HYSTERESIS_TENTHS);
}

const char *temperature_state_name(TempState state)
{
    switch (state) {
    case TEMP_ESTIMATE: return "ESTIMATE";
    case TEMP_NO_PROFILE: return "NO_PROFILE";
    case TEMP_ADC_ERROR: return "ADC_ERROR";
    case TEMP_SHORT_LIKE: return "SHORT_LIKE";
    case TEMP_OPEN_LIKE: return "OPEN_LIKE";
    case TEMP_OUT_OF_RANGE: return "OUT_OF_RANGE";
    }
    return "ADC_ERROR";
}
