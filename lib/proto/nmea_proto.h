#pragma once

#include "seatalk_proto.h"

#include <stddef.h>
#include <stdint.h>

enum NmeaKind {
    NMEA_KIND_NONE = 0,
    NMEA_KIND_RMC,
    NMEA_KIND_GGA,
    NMEA_KIND_GLL,
    NMEA_KIND_VTG,
    NMEA_KIND_OTHER
};

struct NmeaSentence {
    bool checksum_ok;
    NmeaKind kind;
    bool pos_set;
    double lat_deg;
    double lon_deg;
    bool time_set;
    int hour;
    int minute;
    int second;
    bool date_set;
    int day;
    int month;
    int year;
    bool sog_set;
    double sog_knots;
    bool cog_true_set;
    double cog_true_deg;
    bool cog_mag_set;
    double cog_mag_deg;
    bool variation_set;
    double variation_deg;
    char variation_ew;
};

// Accepts a line with or without CR/LF. Returns false when there is no '$'.
// A present but wrong checksum returns true with checksum_ok clear and no fields.
bool nmea_parse(const char* line, NmeaSentence* out);

uint8_t nmea_body_checksum(const char* bytes_after_dollar, size_t length);

// sentence is "$....." with no star yet. Appends *HH\r\n.
bool nmea_append_checksum_crlf(char* sentence, size_t cap);

bool nmea_format_mwv(char* out, size_t cap, const char* talker, double angle_deg, double speed_knots);
bool nmea_format_vwr(char* out, size_t cap, const char* talker, double angle_right_deg,
                     double speed_knots);

// Depth talker is SD. DBT carries feet, metres (0.3048 m/ft) and fathoms (6 ft).
// DPT is metres below the transducer; the offset field is left empty.
bool nmea_format_dbt(char* out, size_t cap, double feet);
bool nmea_format_dpt(char* out, size_t cap, double feet);
// Speed talker is VW. Heading fields are empty. Water log is total then trip.
bool nmea_format_vhw(char* out, size_t cap, double knots);
bool nmea_format_vlw(char* out, size_t cap, bool total_ok, double total_nm, bool trip_ok,
                     double trip_nm);

// Merges one valid sentence into a GPS snapshot. Does not clear fields the
// sentence simply omitted. Magnetic COG is taken from an explicit magnetic
// field, otherwise from true COG plus a variation that is already known.
void nmea_apply_to_gps(const NmeaSentence* sentence, SeatalkGps* gps);
