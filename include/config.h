#pragma once

// Compile-time configuration for the Seatalk 1 <-> NMEA 0183 bridge.
// Pins below are locked to the yacht wiring plan. Do not reassign them
// to "free up" a GPIO: NMEA 2000 is added later on GPIO4/GPIO5, and the
// USB console owns GPIO1/GPIO3.

// NMEA 0183 TTL toward an isolated TTL to RS-422 converter. UART2 default pins.
static constexpr int PIN_NMEA_RX = 16;
static constexpr int PIN_NMEA_TX = 17;

// Seatalk 1 bit-bang. GPIO26/27 are full I/O, not strapping pins, not the
// USB UART, and not the reserved TWAI pair. GPIO32/33 would also meet the
// pin plan; 26/27 are the pair this build uses.
static constexpr int PIN_SEATALK_RX = 26;
static constexpr int PIN_SEATALK_TX = 27;

// Reserved for a later CAN transceiver on TWAI. Nothing in this firmware may
// call pinMode, gpio_config, or digitalWrite on these.
static constexpr int PIN_N2K_TWAI_TX = 4;
static constexpr int PIN_N2K_TWAI_RX = 5;

static_assert(PIN_NMEA_RX == 16 && PIN_NMEA_TX == 17, "NMEA pins are locked");
static_assert(PIN_SEATALK_RX == 26 && PIN_SEATALK_TX == 27, "Seatalk pins are locked");
static_assert(PIN_N2K_TWAI_TX == 4 && PIN_N2K_TWAI_RX == 5, "TWAI pins are reserved");
static_assert(PIN_NMEA_RX != PIN_N2K_TWAI_TX && PIN_NMEA_TX != PIN_N2K_TWAI_RX,
              "NMEA must not use the TWAI pins");
static_assert(PIN_SEATALK_RX != 0 && PIN_SEATALK_RX != 1 && PIN_SEATALK_RX != 2 &&
                  PIN_SEATALK_RX != 3 && PIN_SEATALK_TX != 0 && PIN_SEATALK_TX != 1 &&
                  PIN_SEATALK_TX != 2 && PIN_SEATALK_TX != 3,
              "Seatalk must not use the strapping pins or the USB UART");
static_assert(PIN_SEATALK_RX != PIN_N2K_TWAI_TX && PIN_SEATALK_TX != PIN_N2K_TWAI_RX &&
                  PIN_SEATALK_RX != PIN_N2K_TWAI_RX && PIN_SEATALK_TX != PIN_N2K_TWAI_TX,
              "Seatalk must not use the TWAI pins");

// Standard NMEA 0183 is 4800 8N1. Many chart plotters
// can be switched to 38400. Override with -DNMEA0183_BAUD=38400.
#ifndef NMEA0183_BAUD
#define NMEA0183_BAUD 4800
#endif

// UART pin invert. See README for the electrical reason the default is 1.
// Set both to 0 if the plotter only decodes with the pairs swapped.
#ifndef NMEA_RX_INVERT
#define NMEA_RX_INVERT 1
#endif
#ifndef NMEA_TX_INVERT
#define NMEA_TX_INVERT 1
#endif

// Seatalk RX. 0 matches the recommended PC817-class optocoupler wiring (idle/mark = GPIO high).
// Set to 1 if the phototransistor sources the pin against a pull-down.
#ifndef SEATALK_RX_INVERT
#define SEATALK_RX_INVERT 0
#endif

// Internal pull-up is a backstop for the recommended wiring. Turn it off
// when SEATALK_RX_INVERT is 1 and an external pull-down defines idle.
#ifndef SEATALK_RX_PULLUP
#define SEATALK_RX_PULLUP 1
#endif

// Seatalk TX. 1: GPIO high lights the opto LED and pulls Seatalk DATA low.
// Set to 0 if the LED is wired from 3V3 and the GPIO sinks it.
#ifndef SEATALK_TX_ACTIVE_HIGH
#define SEATALK_TX_ACTIVE_HIGH 1
#endif

// Listen-while-talk: abort a datagram if the bus stays low while we release it.
#ifndef SEATALK_COLLISION_CHECK
#define SEATALK_COLLISION_CHECK 1
#endif

// GPS is a low-priority Seatalk talker. Knauf's minimum idle is 10 bit times
// (~2 ms). This waits longer so wind and autopilot traffic goes first.
#ifndef SEATALK_TX_IDLE_MS
#define SEATALK_TX_IDLE_MS 10
#endif

// Drop Seatalk instrument sentences (wind, depth, water speed, log) when the
// datagram is older than this. One timeout for all of them.
#ifndef SEATALK_WIND_STALE_MS
#define SEATALK_WIND_STALE_MS 2000
#endif

// How often fresh instrument sentences are written to the plotter and to WiFi.
#ifndef NMEA_WIND_PERIOD_MS
#define NMEA_WIND_PERIOD_MS 500
#endif

// Stop repeating a GPS fix that the plotter has not refreshed.
#ifndef GPS_STALE_MS
#define GPS_STALE_MS 5000
#endif

#ifndef GPS_PERIOD_MS
#define GPS_PERIOD_MS 1000
#endif

// High nibble of datagrams 0x50 and 0x51. A Seatalk GPS talker was observed to send
// 0x0 or 0xA. Knauf says the meaning is unknown. Not used as a hemisphere flag.
#ifndef SEATALK_LATLON_Z
#define SEATALK_LATLON_Z 0x0
#endif

// 0: little-endian two's complement minutes (Tehani / OpenCPN correction).
// 1: little-endian sign-bit magnitude (Knauf's original mask wording).
// North and west bytes match. East and south differ.
#ifndef SEATALK_POS_CODE
#define SEATALK_POS_CODE 0
#endif

#ifndef NMEA_TX_MWV
#define NMEA_TX_MWV 1
#endif
#ifndef NMEA_TX_VWR
#define NMEA_TX_VWR 1
#endif
// Depth and water speed are Seatalk to NMEA only. These do not transmit
// 0x00 or 0x20 back onto the bus.
#ifndef NMEA_TX_DBT
#define NMEA_TX_DBT 1
#endif
#ifndef NMEA_TX_DPT
#define NMEA_TX_DPT 1
#endif
#ifndef NMEA_TX_VHW
#define NMEA_TX_VHW 1
#endif
#ifndef NMEA_TX_VLW
#define NMEA_TX_VLW 1
#endif

// Talker id on wind sentences we generate. Two characters.
// Depth sentences use SD and speed/log sentences use VW; those are fixed
// in the formatters because that is the NMEA talker for each instrument.
#ifndef NMEA_TALKER
#define NMEA_TALKER "WI"
#endif

// Copy every checksum-valid sentence received on the wire out to WiFi.
// The wire path does not depend on this.
#ifndef NMEA_WIFI_FORWARD_RX
#define NMEA_WIFI_FORWARD_RX 1
#endif

#ifndef NMEA_WIFI_ENABLE
#define NMEA_WIFI_ENABLE 1
#endif

#ifndef NMEA_UDP_PORT
#define NMEA_UDP_PORT 10110
#endif
#ifndef NMEA_TCP_PORT
#define NMEA_TCP_PORT 10110
#endif

// Network names and passwords stay out of git. Copy include/secrets.h.example
// to include/secrets.h (gitignored), or pass -DWIFI_* build flags locally.
// Do not write real credentials into this file or into platformio.ini.
// Empty strings skip that mode. The access point also stays off unless its
// password is at least 8 characters.
#if defined(__has_include)
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#endif

#ifndef WIFI_STA_SSID
#define WIFI_STA_SSID ""
#endif
#ifndef WIFI_STA_PASS
#define WIFI_STA_PASS ""
#endif
#ifndef WIFI_AP_SSID
#define WIFI_AP_SSID ""
#endif
#ifndef WIFI_AP_PASS
#define WIFI_AP_PASS ""
#endif

#ifndef WIFI_STA_TIMEOUT_MS
#define WIFI_STA_TIMEOUT_MS 15000
#endif
#ifndef WIFI_AP_RETRY_MS
#define WIFI_AP_RETRY_MS 60000
#endif

#ifndef USB_LOG_BAUD
#define USB_LOG_BAUD 115200
#endif
