#include "config.h"
#include "line_level.h"
#include "nmea_proto.h"
#include "seatalk_proto.h"

#include <cmath>
#include <cstdio>
#include <cstring>

static int g_failed = 0;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            g_failed++;                                                             \
        }                                                                           \
    } while (0)

static void print_dg(const char* name, const SeatalkDatagram& datagram) {
    std::printf("  %s len %u:", name, datagram.len);
    for (uint8_t i = 0; i < datagram.len; i++) {
        std::printf(" %02X", datagram.bytes[i]);
    }
    std::printf("\n");
}

static void expect_bytes(const SeatalkDatagram& datagram, const uint8_t* bytes, int len) {
    bool same = datagram.len == (uint8_t)len && std::memcmp(datagram.bytes, bytes, (size_t)len) == 0;
    CHECK(same);
    CHECK(seatalk_datagram_well_formed(&datagram));
    if (!same) {
        print_dg("got", datagram);
        std::printf("  want len %d:", len);
        for (int i = 0; i < len; i++) {
            std::printf(" %02X", bytes[i]);
        }
        std::printf("\n");
    }
}

static SeatalkDatagram find_cmd(const SeatalkDatagram* list, int count, uint8_t command) {
    for (int i = 0; i < count; i++) {
        if (list[i].bytes[0] == command) {
            return list[i];
        }
    }
    SeatalkDatagram missing{};
    return missing;
}

static void test_pins_and_defaults() {
    CHECK(PIN_NMEA_RX == 16);
    CHECK(PIN_NMEA_TX == 17);
    CHECK(PIN_SEATALK_RX == 26);
    CHECK(PIN_SEATALK_TX == 27);
    CHECK(PIN_N2K_TWAI_TX == 4);
    CHECK(PIN_N2K_TWAI_RX == 5);
    CHECK(NMEA0183_BAUD == 4800);
    CHECK(NMEA_RX_INVERT == 1);
    CHECK(NMEA_TX_INVERT == 1);
    CHECK(SEATALK_RX_INVERT == 0);
    CHECK(SEATALK_TX_ACTIVE_HIGH == 1);
    CHECK(SEATALK_POS_CODE == SEATALK_POS_TWOS);
    CHECK(NMEA_UDP_PORT == 10110);
    CHECK(NMEA_TCP_PORT == 10110);
}

static void test_polarity() {
    CHECK(seatalk_rx_gpio_is_high(true, false) == true);
    CHECK(seatalk_rx_gpio_is_high(false, false) == false);
    CHECK(seatalk_rx_is_mark(true, false) == true);
    CHECK(seatalk_rx_is_mark(false, false) == false);
    CHECK(seatalk_rx_gpio_is_high(true, true) == false);
    CHECK(seatalk_rx_is_mark(false, true) == true);

    for (int invert = 0; invert < 2; invert++) {
        for (int bus = 0; bus < 2; bus++) {
            bool pin = seatalk_rx_gpio_is_high(bus != 0, invert != 0);
            CHECK(seatalk_rx_is_mark(pin, invert != 0) == (bus != 0));
        }
    }

    CHECK(seatalk_tx_gpio_is_high(false, true) == true);
    CHECK(seatalk_tx_bus_is_mark(true, true) == false);
    CHECK(seatalk_tx_gpio_is_high(true, true) == false);
    CHECK(seatalk_tx_bus_is_mark(false, true) == true);
    for (int active = 0; active < 2; active++) {
        for (int mark = 0; mark < 2; mark++) {
            bool pin = seatalk_tx_gpio_is_high(mark != 0, active != 0);
            CHECK(seatalk_tx_bus_is_mark(pin, active != 0) == (mark != 0));
        }
    }

    bool idle_pin = nmea_ttl_pin_is_high(true, true);
    CHECK(idle_pin == false);
    CHECK(nmea_wire_is_mark(nmea_t_plus_positive(idle_pin)) == true);
    bool start_pin = nmea_ttl_pin_is_high(false, true);
    CHECK(nmea_wire_is_mark(nmea_t_plus_positive(start_pin)) == false);
    bool straight_idle = nmea_ttl_pin_is_high(true, false);
    CHECK(nmea_wire_is_mark(nmea_t_plus_positive(straight_idle)) == false);
}

static void test_frames_and_parser() {
    bool bits[SEATALK_FRAME_BITS];
    seatalk_frame_logical_bits(SeatalkFrame{0x01, false}, bits);
    CHECK(bits[0] == false);
    CHECK(bits[1] == true);
    for (int i = 2; i <= 9; i++) {
        CHECK(bits[i] == false);
    }
    CHECK(bits[10] == true);

    seatalk_frame_logical_bits(SeatalkFrame{0x10, true}, bits);
    CHECK(bits[5] == true);
    CHECK(bits[9] == true);
    CHECK(bits[10] == true);

    bits[10] = false;
    SeatalkFrame decoded{};
    CHECK(seatalk_frame_from_logical_bits(bits, &decoded) == false);

    uint8_t raw[] = {0x10, 0x01, 0x00, 0xB4};
    SeatalkParser parser;
    seatalk_parser_reset(&parser);
    SeatalkDatagram out{};
    bool got = false;
    for (int i = 0; i < 4; i++) {
        bool logical[SEATALK_FRAME_BITS];
        seatalk_frame_logical_bits(SeatalkFrame{raw[i], i == 0}, logical);
        bool pins[SEATALK_FRAME_BITS];
        bool back[SEATALK_FRAME_BITS];
        for (int b = 0; b < SEATALK_FRAME_BITS; b++) {
            pins[b] = seatalk_rx_gpio_is_high(logical[b], false);
            bool tx_pin = seatalk_tx_gpio_is_high(logical[b], true);
            CHECK(seatalk_tx_bus_is_mark(tx_pin, true) == logical[b]);
        }
        for (int b = 0; b < SEATALK_FRAME_BITS; b++) {
            back[b] = seatalk_rx_is_mark(pins[b], false);
        }
        SeatalkFrame frame{};
        CHECK(seatalk_frame_from_logical_bits(back, &frame));
        CHECK(frame.command == (i == 0));
        CHECK(frame.data == raw[i]);
        got = seatalk_parser_feed(&parser, frame.data, frame.command, &out);
    }
    CHECK(got);
    expect_bytes(out, raw, 4);

    seatalk_parser_reset(&parser);
    CHECK(seatalk_parser_feed(&parser, 0x10, true, &out) == false);
    CHECK(seatalk_parser_feed(&parser, 0x01, false, &out) == false);
    CHECK(seatalk_parser_feed(&parser, 0x11, true, &out) == false);
    CHECK(parser.restarts == 1);
    CHECK(seatalk_parser_feed(&parser, 0x01, false, &out) == false);
    CHECK(seatalk_parser_feed(&parser, 0x0A, false, &out) == false);
    CHECK(seatalk_parser_feed(&parser, 0x03, false, &out) == true);
    const uint8_t speed[] = {0x11, 0x01, 0x0A, 0x03};
    expect_bytes(out, speed, 4);
}

static void test_wind_sentences() {
    ApparentWind wind;
    apparent_wind_clear(&wind);
    const uint8_t angle_bytes[] = {0x10, 0x01, 0x00, 0xB4};
    SeatalkDatagram angle{4, {0x10, 0x01, 0x00, 0xB4}};
    CHECK(seatalk_wind_apply(&angle, &wind));
    CHECK(wind.angle_valid);
    CHECK(std::fabs(wind.angle_deg - 90.0) < 1e-9);
    CHECK(apparent_wind_ready(&wind) == false);

    SeatalkDatagram speed{4, {0x11, 0x01, 0x0A, 0x13}};
    CHECK(seatalk_wind_apply(&speed, &wind));
    CHECK(std::fabs(wind.speed_knots - 10.3) < 1e-9);
    CHECK(apparent_wind_ready(&wind));

    char sentence[96];
    CHECK(nmea_format_mwv(sentence, sizeof(sentence), "WI", wind.angle_deg, wind.speed_knots));
    CHECK(std::strcmp(sentence, "$WIMWV,90.0,R,10.3,N,A*28\r\n") == 0);
    CHECK(nmea_format_vwr(sentence, sizeof(sentence), "WI", wind.angle_deg, wind.speed_knots));
    CHECK(std::strcmp(sentence, "$WIVWR,90.0,R,10.3,N,5.3,M,19.1,K*63\r\n") == 0);

    SeatalkDatagram port{4, {0x10, 0x01, 0x02, 0xBC}};
    CHECK(seatalk_wind_apply(&port, &wind));
    CHECK(std::fabs(wind.angle_deg - 350.0) < 1e-9);
    CHECK(nmea_format_vwr(sentence, sizeof(sentence), "WI", 350.0, 10.3));
    CHECK(std::strcmp(sentence, "$WIVWR,10.0,L,10.3,N,5.3,M,19.1,K*75\r\n") == 0);
    CHECK(nmea_format_vwr(sentence, sizeof(sentence), "WI", 180.0, 10.3));
    CHECK(std::strstr(sentence, "$WIVWR,180.0,R,") == sentence);

    SeatalkDatagram mps{4, {0x11, 0x01, 0x8A, 0x03}};
    CHECK(seatalk_wind_apply(&mps, &wind));
    double expect_kn = 10.3 / (1852.0 / 3600.0);
    CHECK(std::fabs(wind.speed_knots - expect_kn) < 1e-6);
    (void)angle_bytes;
}

static void test_checksum_vectors() {
    const char* gga = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47";
    const char* gll = "$GPGLL,4916.45,N,12311.12,W,225444,A*31";
    NmeaSentence parsed{};
    CHECK(nmea_parse(gga, &parsed));
    CHECK(parsed.checksum_ok);
    CHECK(parsed.kind == NMEA_KIND_GGA);
    CHECK(parsed.pos_set);
    CHECK(std::fabs(parsed.lat_deg - (48.0 + 7.038 / 60.0)) < 1e-9);
    CHECK(std::fabs(parsed.lon_deg - (11.0 + 31.0 / 60.0)) < 1e-9);
    CHECK(parsed.time_set && parsed.hour == 12 && parsed.minute == 35 && parsed.second == 19);

    CHECK(nmea_parse(gll, &parsed));
    CHECK(parsed.checksum_ok);
    CHECK(parsed.kind == NMEA_KIND_GLL);
    CHECK(parsed.lat_deg > 0.0);
    CHECK(parsed.lon_deg < 0.0);

    char bad[] = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*46";
    CHECK(nmea_parse(bad, &parsed));
    CHECK(parsed.checksum_ok == false);
    CHECK(parsed.pos_set == false);
    CHECK(nmea_parse("$GPRMC,123519.00,A,4807.038,N*00", &parsed));
    CHECK(parsed.checksum_ok == false);
    CHECK(nmea_parse("not a sentence", &parsed) == false);
}

static int count_cmd(const SeatalkDatagram* list, int count, uint8_t command) {
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (list[i].len > 0 && list[i].bytes[0] == command) {
            n++;
        }
    }
    return n;
}

static void test_rmc_to_seatalk() {
    const char* rmc =
        "$GPRMC,123519.00,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*44";
    NmeaSentence parsed{};
    CHECK(nmea_parse(rmc, &parsed));
    CHECK(parsed.checksum_ok);
    CHECK(parsed.kind == NMEA_KIND_RMC);
    SeatalkGps gps;
    seatalk_gps_clear(&gps);
    nmea_apply_to_gps(&parsed, &gps);
    CHECK(gps.pos_valid);
    CHECK(gps.cog_mag_valid);
    CHECK(std::fabs(gps.cog_mag_deg - 87.5) < 1e-6);
    CHECK(gps.variation_valid && gps.variation_ew == 'W');

    SeatalkDatagram out[8];
    int n = seatalk_encode_gps(&gps, out, 8, 0x00, SEATALK_POS_TWOS);
    CHECK(n == 8);
    const uint8_t time_bytes[] = {0x54, 0x31, 0x8D, 0x0C};
    const uint8_t date_bytes[] = {0x56, 0x31, 0x17, 0x5E};
    const uint8_t raw_bytes[] = {0x58, 0x25, 0x30, 0x1B, 0x7E, 0x0B, 0x79, 0x18};
    const uint8_t lat_bytes[] = {0x50, 0x02, 0x30, 0xC0, 0x02};
    const uint8_t lon_bytes[] = {0x51, 0x02, 0x0B, 0xE4, 0xF3};
    const uint8_t sog_bytes[] = {0x52, 0x01, 0xE0, 0x00};
    const uint8_t cog_bytes[] = {0x53, 0xC0, 0x2B};
    const uint8_t var_bytes[] = {0x99, 0x00, 0x03};
    expect_bytes(find_cmd(out, n, 0x54), time_bytes, 4);
    expect_bytes(find_cmd(out, n, 0x56), date_bytes, 4);
    expect_bytes(find_cmd(out, n, 0x58), raw_bytes, 8);
    expect_bytes(find_cmd(out, n, 0x50), lat_bytes, 5);
    expect_bytes(find_cmd(out, n, 0x51), lon_bytes, 5);
    expect_bytes(find_cmd(out, n, 0x52), sog_bytes, 4);
    expect_bytes(find_cmd(out, n, 0x53), cog_bytes, 3);
    expect_bytes(find_cmd(out, n, 0x99), var_bytes, 3);

    int hour = 0, minute = 0, second = 0;
    SeatalkDatagram time = find_cmd(out, n, 0x54);
    CHECK(seatalk_decode_time(&time, &hour, &minute, &second));
    CHECK(hour == 12 && minute == 35 && second == 19);
    double cog = 0.0;
    SeatalkDatagram cog_dg = find_cmd(out, n, 0x53);
    CHECK(seatalk_decode_cog(&cog_dg, &cog));
    CHECK(std::fabs(cog - 87.5) < 1e-9);
    double lat = 0.0, lon = 0.0;
    SeatalkDatagram lat_dg = find_cmd(out, n, 0x50);
    SeatalkDatagram lon_dg = find_cmd(out, n, 0x51);
    SeatalkDatagram raw_dg = find_cmd(out, n, 0x58);
    CHECK(seatalk_decode_lat50(&lat_dg, SEATALK_POS_TWOS, &lat));
    CHECK(seatalk_decode_lon51(&lon_dg, SEATALK_POS_TWOS, &lon));
    CHECK(std::fabs(lat - gps.lat_deg) < 0.01 / 60.0);
    CHECK(std::fabs(lon - gps.lon_deg) < 0.01 / 60.0);
    CHECK(seatalk_decode_latlon58(&raw_dg, &lat, &lon));
    CHECK(std::fabs(lat - gps.lat_deg) < 0.001 / 60.0);
    CHECK(std::fabs(lon - gps.lon_deg) < 0.001 / 60.0);

    const uint8_t published[] = {0x53, 0xE0, 0x27};
    SeatalkDatagram published_dg{};
    CHECK(seatalk_encode_cog(&published_dg, 259.5));
    expect_bytes(published_dg, published, 3);
    double published_cog = 0.0;
    CHECK(seatalk_decode_cog(&published_dg, &published_cog));
    CHECK(std::fabs(published_cog - 259.5) < 1e-9);
    CHECK(std::fabs(seatalk_magnetic_course(257.5, 2.0, 'W') - 259.5) < 1e-9);

    int west = 0;
    SeatalkDatagram var_dg = find_cmd(out, n, 0x99);
    CHECK(seatalk_decode_variation(&var_dg, &west));
    CHECK(west == 3);
}

static void test_partial_gps_and_signbit() {
    NmeaSentence parsed{};
    const char* gga0 = "$GPGGA,123519,4807.038,N,01131.000,E,0,08,0.9,545.4,M,46.9,M,,*46";
    CHECK(nmea_parse(gga0, &parsed));
    CHECK(parsed.checksum_ok);
    CHECK(parsed.pos_set == false);
    CHECK(parsed.time_set);

    const char* gga1 = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47";
    CHECK(nmea_parse(gga1, &parsed));
    CHECK(parsed.pos_set);
    SeatalkGps gps;
    seatalk_gps_clear(&gps);
    nmea_apply_to_gps(&parsed, &gps);
    SeatalkDatagram out[8];
    int n = seatalk_encode_gps(&gps, out, 8, 0x00, SEATALK_POS_TWOS);
    CHECK(count_cmd(out, n, 0x58) == 1);
    CHECK(count_cmd(out, n, 0x52) == 0);
    CHECK(count_cmd(out, n, 0x53) == 0);
    CHECK(count_cmd(out, n, 0x99) == 0);

    const char* no_var = "$GPRMC,123519.00,A,4807.038,N,01131.000,E,022.4,084.4,230394,,*3F";
    CHECK(nmea_parse(no_var, &parsed));
    CHECK(parsed.checksum_ok);
    CHECK(parsed.cog_true_set);
    CHECK(parsed.variation_set == false);
    seatalk_gps_clear(&gps);
    nmea_apply_to_gps(&parsed, &gps);
    CHECK(gps.cog_mag_valid == false);
    n = seatalk_encode_gps(&gps, out, 8, 0x00, SEATALK_POS_TWOS);
    CHECK(count_cmd(out, n, 0x53) == 0);
    CHECK(count_cmd(out, n, 0x99) == 0);
    CHECK(count_cmd(out, n, 0x52) == 1);

    const char* invalid = "$GPRMC,123519.00,V,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*53";
    CHECK(nmea_parse(invalid, &parsed));
    CHECK(parsed.pos_set == false);
    CHECK(parsed.sog_set == false);
    CHECK(parsed.time_set);

    const char* gll_bad = "$GPGLL,4807.038,N,01131.000,E,123519.00,V,A*71";
    CHECK(nmea_parse(gll_bad, &parsed));
    CHECK(parsed.kind == NMEA_KIND_GLL);
    CHECK(parsed.pos_set == false);

    const char* vtg = "$GPVTG,84.4,T,87.5,M,22.4,N,41.5,K,A*25";
    CHECK(nmea_parse(vtg, &parsed));
    CHECK(parsed.cog_mag_set);
    CHECK(std::fabs(parsed.cog_mag_deg - 87.5) < 1e-9);
    CHECK(parsed.sog_set);
    seatalk_gps_clear(&gps);
    nmea_apply_to_gps(&parsed, &gps);
    n = seatalk_encode_gps(&gps, out, 8, 0x00, SEATALK_POS_TWOS);
    const uint8_t cog_bytes[] = {0x53, 0xC0, 0x2B};
    expect_bytes(find_cmd(out, n, 0x53), cog_bytes, 3);
    CHECK(count_cmd(out, n, 0x50) == 0);

    SeatalkGps east;
    seatalk_gps_clear(&east);
    east.pos_valid = true;
    east.lat_deg = -(33.0 + 30.0 / 60.0);
    east.lon_deg = 11.0;
    n = seatalk_encode_gps(&east, out, 8, 0x00, SEATALK_POS_TWOS);
    const uint8_t lon_zero[] = {0x51, 0x02, 0x0B, 0x00, 0x80};
    expect_bytes(find_cmd(out, n, 0x51), lon_zero, 5);
    n = seatalk_encode_gps(&east, out, 8, 0x00, SEATALK_POS_SIGNBIT);
    expect_bytes(find_cmd(out, n, 0x51), lon_zero, 5);

    east.lon_deg = 11.0 + 31.0 / 60.0;
    n = seatalk_encode_gps(&east, out, 8, 0x00, SEATALK_POS_SIGNBIT);
    const uint8_t lon_sign[] = {0x51, 0x02, 0x0B, 0x1C, 0x8C};
    expect_bytes(find_cmd(out, n, 0x51), lon_sign, 5);
    n = seatalk_encode_gps(&east, out, 8, 0x00, SEATALK_POS_TWOS);
    const uint8_t lon_twos[] = {0x51, 0x02, 0x0B, 0xE4, 0xF3};
    expect_bytes(find_cmd(out, n, 0x51), lon_twos, 5);

    double lat = 0.0;
    SeatalkDatagram south = find_cmd(out, n, 0x50);
    CHECK(seatalk_decode_lat50(&south, SEATALK_POS_TWOS, &lat));
    CHECK(lat < 0.0);
}

static void test_depth_and_water() {
    SeatalkDepth depth{};
    SeatalkDatagram ten_feet{5, {0x00, 0x02, 0x00, 0x64, 0x00}};
    CHECK(seatalk_depth_decode(&ten_feet, &depth));
    CHECK(depth.valid);
    CHECK(depth.transducer_fault == false);
    CHECK(std::fabs(depth.feet - 10.0) < 1e-9);

    SeatalkDatagram deep{5, {0x00, 0x02, 0x00, 0x34, 0x12}};
    CHECK(seatalk_depth_decode(&deep, &depth));
    CHECK(std::fabs(depth.feet - 466.0) < 1e-9);

    SeatalkDatagram metric{5, {0x00, 0x02, 0x40, 0x64, 0x00}};
    CHECK(seatalk_depth_decode(&metric, &depth));
    CHECK(depth.valid);
    CHECK(depth.display_metric_or_fathom);
    CHECK(std::fabs(depth.feet - 10.0) < 1e-9);

    SeatalkDatagram fault{5, {0x00, 0x02, 0x04, 0x64, 0x00}};
    CHECK(seatalk_depth_decode(&fault, &depth));
    CHECK(depth.transducer_fault);
    CHECK(depth.valid == false);

    char sentence[96];
    CHECK(nmea_format_dbt(sentence, sizeof(sentence), 10.0));
    CHECK(std::strcmp(sentence, "$SDDBT,10.00,f,3.05,M,1.67,F*01\r\n") == 0);
    CHECK(nmea_format_dpt(sentence, sizeof(sentence), 10.0));
    CHECK(std::strcmp(sentence, "$SDDPT,3.05,*4F\r\n") == 0);
    CHECK(std::strstr(sentence, ",T,") == nullptr);

    SeatalkWater water;
    seatalk_water_clear(&water);
    SeatalkDatagram stw{4, {0x20, 0x01, 0x41, 0x00}};
    CHECK(seatalk_water_apply(&stw, &water));
    CHECK(water.speed20_valid);
    CHECK(std::fabs(water.speed20_knots - 6.5) < 1e-9);
    double knots = 0.0;
    CHECK(seatalk_select_stw(&water, true, false, &knots));
    CHECK(std::fabs(knots - 6.5) < 1e-9);
    CHECK(nmea_format_vhw(sentence, sizeof(sentence), knots));
    CHECK(std::strcmp(sentence, "$VWVHW,,,,6.50,N,12.04,K*55\r\n") == 0);

    SeatalkDatagram precise{7, {0x26, 0x04, 0x8F, 0x02, 0x00, 0x00, 0x42}};
    CHECK(seatalk_water_apply(&precise, &water));
    CHECK(water.speed26_valid);
    CHECK(water.speed26_display_mph);
    CHECK(std::fabs(water.speed26_knots - 6.55) < 1e-9);
    CHECK(seatalk_select_stw(&water, true, true, &knots));
    CHECK(std::fabs(knots - 6.55) < 1e-9);

    SeatalkDatagram invalid26{7, {0x26, 0x04, 0x8F, 0x02, 0x00, 0x00, 0x00}};
    CHECK(seatalk_water_apply(&invalid26, &water));
    CHECK(water.speed26_valid == false);
    CHECK(seatalk_select_stw(&water, true, true, &knots));
    CHECK(std::fabs(knots - 6.5) < 1e-9);

    SeatalkDatagram trip{5, {0x21, 0x02, 0xD2, 0x04, 0x00}};
    CHECK(seatalk_water_apply(&trip, &water));
    CHECK(std::fabs(water.trip21_nm - 12.34) < 1e-9);
    SeatalkDatagram trip_hi{5, {0x21, 0x02, 0xA0, 0x86, 0x01}};
    CHECK(seatalk_water_apply(&trip_hi, &water));
    CHECK(std::fabs(water.trip21_nm - 1000.0) < 1e-6);

    SeatalkDatagram total{5, {0x22, 0x02, 0xD2, 0x04, 0x00}};
    CHECK(seatalk_water_apply(&total, &water));
    CHECK(std::fabs(water.total22_nm - 123.4) < 1e-9);

    bool total_ok = false;
    bool trip_ok = false;
    double total_nm = 0.0;
    double trip_nm = 0.0;
    CHECK(seatalk_select_log(&water, true, true, false, &total_ok, &total_nm, &trip_ok, &trip_nm));
    CHECK(total_ok && trip_ok);
    CHECK(std::fabs(total_nm - 123.4) < 1e-9);
    CHECK(std::fabs(trip_nm - 1000.0) < 1e-6);
    CHECK(nmea_format_vlw(sentence, sizeof(sentence), true, 123.4, true, 12.34));
    CHECK(std::strcmp(sentence, "$VWVLW,123.40,N,12.34,N*7C\r\n") == 0);

    SeatalkDatagram log25{7, {0x25, 0x14, 0xD2, 0x04, 0xD2, 0x04, 0x01}};
    CHECK(seatalk_water_apply(&log25, &water));
    CHECK(std::fabs(water.total25_nm - 6677.0) < 1e-6);
    CHECK(std::fabs(water.trip25_nm - 667.70) < 1e-6);
    CHECK(seatalk_select_log(&water, true, true, true, &total_ok, &total_nm, &trip_ok, &trip_nm));
    CHECK(std::fabs(total_nm - 6677.0) < 1e-6);
    CHECK(std::fabs(trip_nm - 667.70) < 1e-6);

    SeatalkDatagram alarm{3, {0x66, 0x00, 0x00}};
    ApparentWind wind;
    apparent_wind_clear(&wind);
    CHECK(seatalk_wind_apply(&alarm, &wind) == false);
    CHECK(wind.angle_valid == false);
    CHECK(wind.speed_valid == false);
    CHECK(nmea_format_mwv(sentence, sizeof(sentence), "WI", 90.0, 10.3));
    CHECK(std::strstr(sentence, ",R,") != nullptr);
    CHECK(std::strstr(sentence, ",T,") == nullptr);
}

static void test_timestamp_wrap() {
    CHECK(seatalk_timestamp_fresh(10, 0xFFFFFFF0u, 1000));
    CHECK(seatalk_timestamp_fresh(5000, 0xFFFFFFF0u, 1000) == false);
}

int main() {
    test_pins_and_defaults();
    test_polarity();
    test_frames_and_parser();
    test_wind_sentences();
    test_checksum_vectors();
    test_rmc_to_seatalk();
    test_partial_gps_and_signbit();
    test_depth_and_water();
    test_timestamp_wrap();
    if (g_failed != 0) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("host tests passed\n");
    return 0;
}
