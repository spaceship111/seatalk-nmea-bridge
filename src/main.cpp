#include "bridge.h"
#include "config.h"
#include "log.h"
#include "seatalk_port.h"

#include <Arduino.h>

void setup() {
    Serial.begin(USB_LOG_BAUD);
    delay(50);
    // GPIO4 and GPIO5 stay at their reset state. They are reserved for a
    // later CAN transceiver on the TWAI peripheral and must not be driven here.
    logf("[sys] seatalk bridge WROOM-32E");
    logf("[sys] nmea uart2 rx %d tx %d baud %d invert rx %d tx %d", PIN_NMEA_RX, PIN_NMEA_TX,
         NMEA0183_BAUD, NMEA_RX_INVERT, NMEA_TX_INVERT);
    logf("[sys] seatalk rx %d tx %d invert %d tx_active_high %d pullup %d", PIN_SEATALK_RX,
         PIN_SEATALK_TX, SEATALK_RX_INVERT, SEATALK_TX_ACTIVE_HIGH, SEATALK_RX_PULLUP);
    logf("[sys] gpio %d/%d reserved for later NMEA 2000, left unconfigured", PIN_N2K_TWAI_TX,
         PIN_N2K_TWAI_RX);
    logf("[sys] wind MWV %d VWR %d talker %s depth DBT %d DPT %d speed VHW %d VLW %d", NMEA_TX_MWV,
         NMEA_TX_VWR, NMEA_TALKER, NMEA_TX_DBT, NMEA_TX_DPT, NMEA_TX_VHW, NMEA_TX_VLW);
    logf("[sys] wifi %d udp/tcp %d", NMEA_WIFI_ENABLE, NMEA_UDP_PORT);
    seatalk_port_start();
    bridge_start();
}

void loop() {
    vTaskDelay(portMAX_DELAY);
}
