#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdarg.h>
#include <stdio.h>

// USB console only. NMEA 0183 and Seatalk never share this port.
inline void logf(const char* fmt, ...) {
    static SemaphoreHandle_t mutex = nullptr;
    if (mutex == nullptr) {
        mutex = xSemaphoreCreateMutex();
    }
    char buf[192];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (mutex != nullptr && xSemaphoreTake(mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        Serial.println(buf);
        xSemaphoreGive(mutex);
    }
}
