#pragma once

#include <stddef.h>
#include <stdint.h>

// Seatalk 1 datagrams. Layouts follow Thomas Knauf's SeaTalk Technical
// Reference rev 3.23, with the Tehani/OpenCPN corrections called out in
// the encoder. This is an original codec, not a copy of another project.

enum { SEATALK_DATAGRAM_MAX = 18 };
enum { SEATALK_FRAME_BITS = 11 };

enum SeatalkPosCode {
    SEATALK_POS_TWOS = 0,
    SEATALK_POS_SIGNBIT = 1
};

struct SeatalkDatagram {
    uint8_t len;
    uint8_t bytes[SEATALK_DATAGRAM_MAX];
};

struct SeatalkParser {
    uint8_t bytes[SEATALK_DATAGRAM_MAX];
    uint8_t got;
    uint8_t expected;
    uint16_t restarts;
};

struct SeatalkFrame {
    uint8_t data;
    bool command;
};

struct ApparentWind {
    bool angle_valid;
    bool speed_valid;
    double angle_deg;
    double speed_knots;
};

struct SeatalkGps {
    bool pos_valid;
    double lat_deg; // degrees, north positive
    double lon_deg; // degrees, east positive
    bool time_valid;
    int hour;
    int minute;
    int second;
    bool date_valid;
    int day;
    int month;
    int year;
    bool sog_valid;
    double sog_knots;
    bool cog_mag_valid;
    double cog_mag_deg;
    bool variation_valid;
    double variation_deg; // absolute degrees
    char variation_ew;    // 'E' or 'W'
};

void seatalk_parser_reset(SeatalkParser* parser);
// command is the 9th data bit. A set bit always starts a new datagram.
// Returns true when out holds one complete datagram.
bool seatalk_parser_feed(SeatalkParser* parser, uint8_t data, bool command, SeatalkDatagram* out);
bool seatalk_datagram_well_formed(const SeatalkDatagram* datagram);

// logical_mark[0] start (space), [1..8] data LSB first, [9] command bit, [10] stop (mark).
void seatalk_frame_logical_bits(SeatalkFrame frame, bool logical_mark[SEATALK_FRAME_BITS]);
bool seatalk_frame_from_logical_bits(const bool logical_mark[SEATALK_FRAME_BITS], SeatalkFrame* out);

void apparent_wind_clear(ApparentWind* wind);
bool apparent_wind_ready(const ApparentWind* wind);
// 0x10 updates angle, 0x11 updates speed. Both are apparent wind.
// Knauf rev 3.23 has no true-wind angle or speed datagram; other commands return false.
bool seatalk_wind_apply(const SeatalkDatagram* datagram, ApparentWind* wind);

// 0x00: depth below transducer, little-endian tenths of a foot.
// Y&4 (bit 6 of byte 2) is a display-unit hint, not a change of the stored unit.
// Z&4 (bit 2 of byte 2) means the transducer is defective; valid is then false.
struct SeatalkDepth {
    bool valid;
    bool transducer_fault;
    bool display_metric_or_fathom;
    double feet;
};

bool seatalk_depth_decode(const SeatalkDatagram* datagram, SeatalkDepth* depth);

// Speed through water and the water log. 0x26's second speed field is an
// average or a second sensor; it is not copied into the STW used for VHW.
struct SeatalkWater {
    bool speed20_valid;
    double speed20_knots;
    bool speed26_valid;
    double speed26_knots;
    bool speed26_display_mph;
    bool trip21_valid;
    double trip21_nm;
    bool total22_valid;
    double total22_nm;
    bool log25_valid;
    double total25_nm;
    double trip25_nm;
};

void seatalk_water_clear(SeatalkWater* water);
// True when the datagram is 0x20, 0x21, 0x22, 0x25, or 0x26.
bool seatalk_water_apply(const SeatalkDatagram* datagram, SeatalkWater* water);
// Prefer fresh valid 0x26 (0.01 kn) over fresh 0x20 (0.1 kn).
bool seatalk_select_stw(const SeatalkWater* water, bool fresh20, bool fresh26, double* knots);
// Prefer fresh 0x25 over 0x22 (total) and 0x21 (trip).
bool seatalk_select_log(const SeatalkWater* water, bool fresh21, bool fresh22, bool fresh25,
                        bool* total_ok, double* total_nm, bool* trip_ok, double* trip_nm);

void seatalk_gps_clear(SeatalkGps* gps);
double seatalk_wrap360(double deg);
// East is least, west is best: magnetic = true - east variation, + west variation.
double seatalk_magnetic_course(double true_deg, double variation_deg, char ew);

// Unsigned millisecond difference, so a wrapped millis() clock still works.
inline bool seatalk_timestamp_fresh(uint32_t now_ms, uint32_t stamp_ms, uint32_t stale_ms) {
    return (uint32_t)(now_ms - stamp_ms) <= stale_ms;
}

bool seatalk_encode_cog(SeatalkDatagram* out, double magnetic_deg);
bool seatalk_decode_cog(const SeatalkDatagram* datagram, double* magnetic_deg);

// latlon_z is placed in the high nibble of 0x50 and 0x51 (meaning unknown).
// pos_code selects two's complement or sign-bit minutes. Returns how many
// datagrams were written: time, date, raw lat/lon, lat, lon, SOG, magnetic
// COG, variation. Missing fields are skipped, not zero-filled.
int seatalk_encode_gps(const SeatalkGps* gps, SeatalkDatagram* out, int max_out, uint8_t latlon_z,
                       int pos_code);

bool seatalk_decode_sog(const SeatalkDatagram* datagram, double* knots);
bool seatalk_decode_time(const SeatalkDatagram* datagram, int* hour, int* minute, int* second);
bool seatalk_decode_date(const SeatalkDatagram* datagram, int* day, int* month, int* year);
// Signed degrees, west positive, matching Knauf's 0x99 examples.
bool seatalk_decode_variation(const SeatalkDatagram* datagram, int* west_positive_deg);
bool seatalk_decode_lat50(const SeatalkDatagram* datagram, int pos_code, double* lat_deg);
bool seatalk_decode_lon51(const SeatalkDatagram* datagram, int pos_code, double* lon_deg);
bool seatalk_decode_latlon58(const SeatalkDatagram* datagram, double* lat_deg, double* lon_deg);
