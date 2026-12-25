#ifndef SERIAL_CONSOLE_H
#define SERIAL_CONSOLE_H

#include <stdbool.h>
#include <stdint.h>
#include "temperature.h"

typedef struct {
    uint16_t heat, light;
    uint8_t brightness, limit;
    bool heat_ok, light_ok, alarm, oled_ack;
    Temperature temperature;
} ConsoleStatus;

void console_init(void);
void console_poll(const ConsoleStatus *status);
bool console_exporting(void);

#endif
