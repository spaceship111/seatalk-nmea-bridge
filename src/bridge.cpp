#include "bridge.h"

#include "config.h"
#include "log.h"
#include "nmea_proto.h"
#include "seatalk_port.h"
#include "wifi_out.h"

#include <Arduino.h>
#include <driver/uart.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

HardwareSerial NmeaSerial(2);
SeatalkGps g_gps;
ApparentWind g_wind;
SeatalkDepth g_depth;
SeatalkWater g_water;
uint32_t g_angle_ms = 0;
uint32_t g_speed_ms = 0;
uint32_t g_depth_ms = 0;
uint32_t g_stw20_ms = 0;
uint32_t g_stw26_ms = 0;
uint32_t g_trip21_ms = 0;
uint32_t g_total22_ms = 0;
uint32_t g_log25_ms = 0;
uint32_t g_gps_ms = 0;
uint32_t g_nmea_ok = 0;
uint32_t g_nmea_bad = 0;
uint32_t g_cmd_count[256];
bool g_logged_angle = false;
bool g_logged_speed = false;

void fmt_tenths(char* buf, size_t cap, bool valid, double value) {
    if (!valid) {
        snprintf(buf, cap, "-");
        return;
    }
    int scaled = (int)lround(value * 10.0);
    if (scaled < 0) {
        scaled = -scaled;
        snprintf(buf, cap, "-%d.%d", scaled / 10, scaled % 10);
        return;
    }
    snprintf(buf, cap, "%d.%d", scaled / 10, scaled % 10);
}

void emit_sentence(const char* sentence) {
    NmeaSerial.print(sentence);
    if (NMEA_WIFI_ENABLE) {
        wifi_out_send(sentence);
    }
}

void note_command(uint8_t command) {
    if (g_cmd_count[command] == 0) {
        logf("[st] new cmd %02X", command);
    }
    g_cmd_count[command]++;
}

void log_commands() {
    char line[160];
    size_t used = (size_t)snprintf(line, sizeof(line), "[st] cmds");
    int on_line = 0;
    bool any = false;
    for (int command = 0; command < 256; command++) {
        if (g_cmd_count[command] == 0) {
            continue;
        }
        any = true;
        char piece[24];
        int piece_len = snprintf(piece, sizeof(piece), " %02X:%u", command, (unsigned)g_cmd_count[command]);
        if (piece_len < 0) {
            continue;
        }
        if (used + (size_t)piece_len >= sizeof(line) || on_line >= 10) {
            logf("%s", line);
            used = (size_t)snprintf(line, sizeof(line), "[st] cmds");
            on_line = 0;
        }
        std::memcpy(line + used, piece, (size_t)piece_len);
        used += (size_t)piece_len;
        line[used] = '\0';
        on_line++;
    }
    if (any && on_line > 0) {
        logf("%s", line);
    }
}

void handle_seatalk(const SeatalkDatagram& datagram) {
    if (datagram.len == 0) {
        return;
    }
    note_command(datagram.bytes[0]);
    uint32_t now = millis();
    if (seatalk_wind_apply(&datagram, &g_wind)) {
        if (datagram.bytes[0] == 0x10) {
            g_angle_ms = now;
            if (!g_logged_angle) {
                g_logged_angle = true;
                logf("[st] wind angle %02X %02X %02X %02X", datagram.bytes[0], datagram.bytes[1],
                     datagram.len > 2 ? datagram.bytes[2] : 0, datagram.len > 3 ? datagram.bytes[3] : 0);
            }
        } else if (datagram.bytes[0] == 0x11) {
            g_speed_ms = now;
            if (!g_logged_speed) {
                g_logged_speed = true;
                logf("[st] wind speed %02X %02X %02X %02X", datagram.bytes[0], datagram.bytes[1],
                     datagram.len > 2 ? datagram.bytes[2] : 0, datagram.len > 3 ? datagram.bytes[3] : 0);
            }
        }
        return;
    }
    SeatalkDepth depth;
    if (seatalk_depth_decode(&datagram, &depth)) {
        g_depth = depth;
        g_depth_ms = now;
        return;
    }
    if (seatalk_water_apply(&datagram, &g_water)) {
        switch (datagram.bytes[0]) {
        case 0x20:
            g_stw20_ms = now;
            break;
        case 0x21:
            g_trip21_ms = now;
            break;
        case 0x22:
            g_total22_ms = now;
            break;
        case 0x25:
            g_log25_ms = now;
            break;
        case 0x26:
            g_stw26_ms = now;
            break;
        default:
            break;
        }
    }
}

void maybe_wind() {
    if (!apparent_wind_ready(&g_wind)) {
        return;
    }
    uint32_t now = millis();
    if (!seatalk_timestamp_fresh(now, g_angle_ms, SEATALK_WIND_STALE_MS) ||
        !seatalk_timestamp_fresh(now, g_speed_ms, SEATALK_WIND_STALE_MS)) {
        return;
    }
    char sentence[96];
    if (NMEA_TX_MWV && nmea_format_mwv(sentence, sizeof(sentence), NMEA_TALKER, g_wind.angle_deg,
                                       g_wind.speed_knots)) {
        emit_sentence(sentence);
    }
    if (NMEA_TX_VWR && nmea_format_vwr(sentence, sizeof(sentence), NMEA_TALKER, g_wind.angle_deg,
                                       g_wind.speed_knots)) {
        emit_sentence(sentence);
    }
}

void maybe_depth() {
    uint32_t now = millis();
    if (!g_depth.valid || !seatalk_timestamp_fresh(now, g_depth_ms, SEATALK_WIND_STALE_MS)) {
        return;
    }
    char sentence[96];
    if (NMEA_TX_DBT && nmea_format_dbt(sentence, sizeof(sentence), g_depth.feet)) {
        emit_sentence(sentence);
    }
    if (NMEA_TX_DPT && nmea_format_dpt(sentence, sizeof(sentence), g_depth.feet)) {
        emit_sentence(sentence);
    }
}

void maybe_water() {
    uint32_t now = millis();
    bool fresh20 = seatalk_timestamp_fresh(now, g_stw20_ms, SEATALK_WIND_STALE_MS);
    bool fresh26 = seatalk_timestamp_fresh(now, g_stw26_ms, SEATALK_WIND_STALE_MS);
    bool fresh21 = seatalk_timestamp_fresh(now, g_trip21_ms, SEATALK_WIND_STALE_MS);
    bool fresh22 = seatalk_timestamp_fresh(now, g_total22_ms, SEATALK_WIND_STALE_MS);
    bool fresh25 = seatalk_timestamp_fresh(now, g_log25_ms, SEATALK_WIND_STALE_MS);
    char sentence[96];
    double knots = 0.0;
    if (NMEA_TX_VHW && seatalk_select_stw(&g_water, fresh20, fresh26, &knots) &&
        nmea_format_vhw(sentence, sizeof(sentence), knots)) {
        emit_sentence(sentence);
    }
    bool total_ok = false;
    bool trip_ok = false;
    double total_nm = 0.0;
    double trip_nm = 0.0;
    if (NMEA_TX_VLW &&
        seatalk_select_log(&g_water, fresh21, fresh22, fresh25, &total_ok, &total_nm, &trip_ok, &trip_nm) &&
        nmea_format_vlw(sentence, sizeof(sentence), total_ok, total_nm, trip_ok, trip_nm)) {
        emit_sentence(sentence);
    }
}

void maybe_gps() {
    if (!seatalk_timestamp_fresh(millis(), g_gps_ms, GPS_STALE_MS)) {
        return;
    }
    SeatalkDatagram datagrams[8];
    int count = seatalk_encode_gps(&g_gps, datagrams, 8, (uint8_t)SEATALK_LATLON_Z, SEATALK_POS_CODE);
    for (int i = 0; i < count; i++) {
        seatalk_port_send(&datagrams[i]);
    }
}

void handle_line(const char* line) {
    NmeaSentence sentence;
    if (!nmea_parse(line, &sentence) || !sentence.checksum_ok) {
        g_nmea_bad++;
        return;
    }
    g_nmea_ok++;
    if (NMEA_WIFI_FORWARD_RX && NMEA_WIFI_ENABLE) {
        char forwarded[100];
        snprintf(forwarded, sizeof(forwarded), "%s\r\n", line);
        wifi_out_send(forwarded);
    }
    bool useful = sentence.pos_set || sentence.time_set || sentence.date_set || sentence.sog_set ||
                  sentence.cog_true_set || sentence.cog_mag_set || sentence.variation_set;
    if (!useful) {
        return;
    }
    nmea_apply_to_gps(&sentence, &g_gps);
    g_gps_ms = millis();
    static uint32_t logged = 0;
    if (logged < 4) {
        logged++;
        logf("[nmea] %s fix", sentence.kind == NMEA_KIND_RMC   ? "RMC"
                              : sentence.kind == NMEA_KIND_GGA ? "GGA"
                              : sentence.kind == NMEA_KIND_GLL ? "GLL"
                              : sentence.kind == NMEA_KIND_VTG ? "VTG"
                                                               : "other");
    }
}

void poll_nmea() {
    static char line[96];
    static size_t len = 0;
    while (NmeaSerial.available() > 0) {
        char c = (char)NmeaSerial.read();
        if (c == '\r' || c == '\n') {
            if (len > 0) {
                line[len] = '\0';
                handle_line(line);
                len = 0;
            }
            continue;
        }
        if (len + 1 >= sizeof(line)) {
            len = 0;
            g_nmea_bad++;
            continue;
        }
        line[len++] = c;
    }
}

void log_stats() {
    char angle[16];
    char speed[16];
    char wifi[48];
    fmt_tenths(angle, sizeof(angle), g_wind.angle_valid, g_wind.angle_deg);
    fmt_tenths(speed, sizeof(speed), g_wind.speed_valid, g_wind.speed_knots);
    wifi_out_status(wifi, sizeof(wifi));
    logf("[sys] st_rx %u st_tx %u frm %u coll %u txdrop %u nmea %u bad %u wdrop %u ang %s kn %s %s",
         (unsigned)seatalk_port_rx_count(), (unsigned)seatalk_port_tx_count(),
         (unsigned)seatalk_port_framing_errors(), (unsigned)seatalk_port_collisions(),
         (unsigned)seatalk_port_tx_drops(), (unsigned)g_nmea_ok, (unsigned)g_nmea_bad,
         (unsigned)wifi_out_drops(), angle, speed, wifi);
    log_commands();
}

void nmea_uart_start() {
    NmeaSerial.begin(NMEA0183_BAUD, SERIAL_8N1, PIN_NMEA_RX, PIN_NMEA_TX);
    uint32_t mask = 0;
    if (NMEA_RX_INVERT) {
        mask |= UART_SIGNAL_RXD_INV;
    }
    if (NMEA_TX_INVERT) {
        mask |= UART_SIGNAL_TXD_INV;
    }
    if (mask != 0) {
        uart_set_line_inverse(UART_NUM_2, mask);
    }
}

void app_task(void* arg) {
    (void)arg;
    uint32_t last_wind = millis();
    uint32_t last_gps = last_wind;
    uint32_t last_stats = last_wind;
    for (;;) {
        poll_nmea();
        SeatalkDatagram datagram;
        while (seatalk_port_receive(&datagram)) {
            handle_seatalk(datagram);
        }
        uint32_t now = millis();
        if ((uint32_t)(now - last_wind) >= NMEA_WIND_PERIOD_MS) {
            last_wind = now;
            maybe_wind();
            maybe_depth();
            maybe_water();
        }
        if ((uint32_t)(now - last_gps) >= GPS_PERIOD_MS) {
            last_gps = now;
            maybe_gps();
        }
        if ((uint32_t)(now - last_stats) >= 10000) {
            last_stats = now;
            log_stats();
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

}  // namespace

void bridge_start() {
    seatalk_gps_clear(&g_gps);
    apparent_wind_clear(&g_wind);
    std::memset(&g_depth, 0, sizeof(g_depth));
    seatalk_water_clear(&g_water);
    std::memset(g_cmd_count, 0, sizeof(g_cmd_count));
    nmea_uart_start();
    wifi_out_start();
    xTaskCreatePinnedToCore(app_task, "bridge", 8192, nullptr, 2, nullptr, 0);
}
