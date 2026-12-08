#pragma once

#include <stdint.h>

void wifi_out_start();
// sentence may already end in CR/LF. Non-blocking. False when WiFi is off or the queue is full.
bool wifi_out_send(const char* sentence);
uint32_t wifi_out_drops();
void wifi_out_status(char* buf, unsigned cap);
