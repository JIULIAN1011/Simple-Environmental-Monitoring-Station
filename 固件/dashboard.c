#include "dashboard.h"
#include <stdio.h>
#include <string.h>
#include "dashboard_glyphs.inc"

enum {
    /* The top 16 physical rows of the yellow/blue OLED are yellow. */
    READOUT_Y = 17,
    READOUT_RULE_Y = 29,
    THRESHOLD_Y = 30,
    ALARM_Y = 41
};

static void pixel(uint8_t *frame, unsigned x, unsigned y)
{
    if (x < OLED_WIDTH && y < 64u) frame[(y / 8u) * OLED_WIDTH + x] |= 1u << (y % 8u);
}

static void chinese(uint8_t *frame, unsigned x, unsigned y, unsigned height,
                    const uint8_t *glyphs, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        for (unsigned col = 0; col < 12; ++col) {
            const uint16_t bits = hanzi[glyphs[i]][col];
            for (unsigned row = 0; row < 12; ++row) {
                if (bits & (1u << row)) pixel(frame, x + i * 12 + col, y + row * height / 12u);
            }
        }
    }
}

#define CN(frame, x, y, ...) chinese(frame, x, y, 12, (const uint8_t[]){__VA_ARGS__}, \
                                     sizeof((const uint8_t[]){__VA_ARGS__}))
#define CN11(frame, x, y, ...) chinese(frame, x, y, 11, (const uint8_t[]){__VA_ARGS__}, \
                                       sizeof((const uint8_t[]){__VA_ARGS__}))
#define CN10(frame, x, y, ...) chinese(frame, x, y, 10, (const uint8_t[]){__VA_ARGS__}, \
                                       sizeof((const uint8_t[]){__VA_ARGS__}))

static const uint8_t *number_glyph(char c)
{
    static const uint8_t digits[][5] = {
        {0x3e,0x51,0x49,0x45,0x3e}, {0x00,0x42,0x7f,0x40,0x00},
        {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4b,0x31},
        {0x18,0x14,0x12,0x7f,0x10}, {0x27,0x45,0x45,0x45,0x39},
        {0x3c,0x4a,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
        {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1e}
    };
    static const uint8_t dot[5] = {0,0x60,0x60,0,0};
    static const uint8_t percent[5] = {0x63,0x13,0x08,0x64,0x63};
    static const uint8_t dash[5] = {0,0x08,0x08,0x08,0};
    static const uint8_t blank[5] = {0};
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c == '.') return dot;
    if (c == '%') return percent;
    if (c == '-') return dash;
    return blank;
}

static void number(uint8_t *frame, unsigned x, unsigned y, const char *value)
{
    for (; *value != '\0'; ++value, x += 6u) {
        const uint8_t *columns = number_glyph(*value);
        for (unsigned col = 0; col < 5; ++col) {
            for (unsigned row = 0; row < 7; ++row) {
                if (columns[col] & (1u << row)) pixel(frame, x + col, y + row);
            }
        }
    }
}

static void readout(uint8_t *frame, unsigned x, const char *value)
{
    static const char supported[] = "0123456789.%-";
    for (; *value != '\0'; ++value, x += 8u) {
        const char *glyph = strchr(supported, *value);
        if (glyph == NULL) continue;
        const uint16_t *columns = readout_digits[glyph - supported];
        for (unsigned col = 0; col < 7; ++col) {
            for (unsigned row = 0; row < 11; ++row) {
                if (columns[col] & (1u << row)) pixel(frame, x + col, READOUT_Y + row);
            }
        }
    }
}

static void draw_temperature(uint8_t *frame, Temperature temperature)
{
    char text[7];
    switch (temperature.state) {
    case TEMP_ESTIMATE:
        snprintf(text, sizeof(text), "%u.%u",
                 (unsigned)temperature.tenths / 10u, (unsigned)temperature.tenths % 10u);
        readout(frame, 2, text);
        CN11(frame, 37, READOUT_Y, G_CELSIUS);
        break;
    case TEMP_OUT_OF_RANGE:
        CN11(frame, 2, READOUT_Y, G_OUTSIDE, G_FAN, G_RANGE);
        break;
    case TEMP_SHORT_LIKE:
        CN11(frame, 2, READOUT_Y, G_SUSPECT, G_SHORT, G_CIRCUIT);
        break;
    case TEMP_OPEN_LIKE:
        CN11(frame, 2, READOUT_Y, G_SUSPECT, G_OPEN, G_CIRCUIT);
        break;
    case TEMP_NO_PROFILE:
        CN11(frame, 2, READOUT_Y, G_WAIT, G_CAL, G_ACCURATE);
        break;
    case TEMP_ADC_ERROR:
        CN11(frame, 2, READOUT_Y, G_FAULT, G_FAIL);
        break;
    }
}

void dashboard_draw(uint8_t frame[OLED_FRAME_BYTES], const Dashboard *view)
{
    char text[8];
    memset(frame, 0, OLED_FRAME_BYTES);
    CN(frame, 1, 0, G_TEMP, G_DEGREE, G_EST, G_CALC);
    CN(frame, 68, 0, G_LIGHT, G_SHINE);
    draw_temperature(frame, view->temperature);
    if (view->light_valid) {
        snprintf(text, sizeof(text), "%u%%", (unsigned)view->brightness);
        readout(frame, 68, text);
    } else {
        CN11(frame, 68, READOUT_Y, G_FAULT, G_FAIL);
    }
    for (unsigned x = 0; x < OLED_WIDTH; ++x) pixel(frame, x, READOUT_RULE_Y);

    CN10(frame, 0, THRESHOLD_Y, G_HIGH, G_TEMP, G_LIMIT);
    snprintf(text, sizeof(text), "%u", (unsigned)view->high_limit);
    number(frame, 39, THRESHOLD_Y + 2, text);
    CN10(frame, 51, THRESHOLD_Y, G_CELSIUS);
    CN10(frame, 66, THRESHOLD_Y, G_LOW, G_LIGHT, G_LIMIT);
    snprintf(text, sizeof(text), "%u%%", (unsigned)view->limit);
    number(frame, 104, THRESHOLD_Y + 2, text);

    CN11(frame, 0, ALARM_Y, G_REPORT, G_ALARM);
    if (view->high_alarm && view->light_alarm) {
        CN11(frame, 28, ALARM_Y, G_DUAL, G_REPORT);
    } else if (view->high_alarm) {
        CN11(frame, 28, ALARM_Y, G_HIGH, G_TEMP);
    } else if (view->light_alarm) {
        CN11(frame, 28, ALARM_Y, G_LOW, G_LIGHT);
    } else if (!view->light_valid || view->temperature.state == TEMP_ADC_ERROR ||
               view->temperature.state == TEMP_SHORT_LIKE || view->temperature.state == TEMP_OPEN_LIKE) {
        CN11(frame, 28, ALARM_Y, G_FAULT, G_FAIL);
    } else {
        CN11(frame, 28, ALARM_Y, G_NORMAL, G_USUAL);
    }
    if (view->editing_heat) CN11(frame, 56, ALARM_Y, G_HIGH, G_TEMP, G_LIMIT, G_ADJUST, G_SECTION, G_MID);
    else CN11(frame, 56, ALARM_Y, G_LOW, G_LIGHT, G_LIMIT, G_ADJUST, G_SECTION, G_MID);
    for (unsigned x = 0; x < OLED_WIDTH; ++x) pixel(frame, x, 52);

    CN11(frame, 0, 53, G_RECORD, G_ENTRY);
    if (view->storage == STORAGE_ERROR) {
        number(frame, 28, 55, "--");
    } else {
        snprintf(text, sizeof(text), "%u", (unsigned)view->records);
        number(frame, 28, 55, text);
    }
    CN11(frame, 66, 53, G_STORE, G_SAVE);
    switch (view->storage) {
    case STORAGE_READY: CN11(frame, 93, 53, G_NORMAL, G_USUAL); break;
    case STORAGE_WRITING: CN11(frame, 93, 53, G_WRITE, G_IN); break;
    case STORAGE_PENDING: CN11(frame, 93, 53, G_WAIT, G_STORE); break;
    case STORAGE_ERROR: CN11(frame, 93, 53, G_FAULT, G_FAIL); break;
    }
}
