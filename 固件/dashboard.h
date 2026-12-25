#ifndef DASHBOARD_H
#define DASHBOARD_H

#include "temperature.h"

enum { OLED_WIDTH = 128, OLED_PAGES = 8, OLED_FRAME_BYTES = OLED_WIDTH * OLED_PAGES };

typedef enum { STORAGE_READY, STORAGE_WRITING, STORAGE_PENDING, STORAGE_ERROR } StorageState;

typedef struct {
    Temperature temperature;
    uint16_t records;
    uint8_t brightness, limit, high_limit;
    bool light_valid, light_alarm, high_alarm, editing_heat;
    StorageState storage;
} Dashboard;

void dashboard_draw(uint8_t frame[OLED_FRAME_BYTES], const Dashboard *view);

#endif
