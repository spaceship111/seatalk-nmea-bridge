#include "nmea_proto.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

bool talker_ok(const char* talker) {
    return talker != nullptr && std::strlen(talker) == 2 && std::isalnum((unsigned char)talker[0]) &&
           std::isalnum((unsigned char)talker[1]);
}

int append_tenths(char* dst, size_t cap, double value) {
    int scaled = (int)std::lround(value * 10.0);
    if (scaled < 0) {
        scaled = -scaled;
        return std::snprintf(dst, cap, "-%d.%d", scaled / 10, scaled % 10);
    }
    return std::snprintf(dst, cap, "%d.%d", scaled / 10, scaled % 10);
}

int append_hundredths(char* dst, size_t cap, double value) {
    long scaled = std::lround(value * 100.0);
    if (scaled < 0) {
        scaled = -scaled;
        return std::snprintf(dst, cap, "-%ld.%02ld", scaled / 100, scaled % 100);
    }
    return std::snprintf(dst, cap, "%ld.%02ld", scaled / 100, scaled % 100);
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

bool parse_hhmmss(const char* field, int* hour, int* minute, int* second) {
    if (field == nullptr || std::strlen(field) < 6) {
        return false;
    }
    for (int i = 0; i < 6; i++) {
        if (!std::isdigit((unsigned char)field[i])) {
            return false;
        }
    }
    *hour = (field[0] - '0') * 10 + (field[1] - '0');
    *minute = (field[2] - '0') * 10 + (field[3] - '0');
    *second = (field[4] - '0') * 10 + (field[5] - '0');
    return *hour <= 23 && *minute <= 59 && *second <= 59;
}

bool parse_date(const char* field, int* day, int* month, int* year) {
    if (field == nullptr || std::strlen(field) != 6) {
        return false;
    }
    for (int i = 0; i < 6; i++) {
        if (!std::isdigit((unsigned char)field[i])) {
            return false;
        }
    }
    *day = (field[0] - '0') * 10 + (field[1] - '0');
    *month = (field[2] - '0') * 10 + (field[3] - '0');
    *year = (field[4] - '0') * 10 + (field[5] - '0');
    return *day >= 1 && *day <= 31 && *month >= 1 && *month <= 12;
}

bool parse_coord(const char* field, int degree_digits, char hemisphere, char positive, char negative,
                 double* out) {
    if (field == nullptr || hemisphere == 0) {
        return false;
    }
    char hemi = (char)std::toupper((unsigned char)hemisphere);
    if (hemi != positive && hemi != negative) {
        return false;
    }
    if ((int)std::strlen(field) < degree_digits + 1) {
        return false;
    }
    for (int i = 0; i < degree_digits; i++) {
        if (!std::isdigit((unsigned char)field[i])) {
            return false;
        }
    }
    int degrees = 0;
    for (int i = 0; i < degree_digits; i++) {
        degrees = degrees * 10 + (field[i] - '0');
    }
    double minutes = std::atof(field + degree_digits);
    if (!std::isfinite(minutes) || minutes < 0.0 || minutes >= 60.0) {
        return false;
    }
    double value = (double)degrees + minutes / 60.0;
    if (hemi == negative) {
        value = -value;
    }
    *out = value;
    return true;
}

bool field_number(const char* field, double* out) {
    if (field == nullptr || field[0] == '\0') {
        return false;
    }
    char* end = nullptr;
    double value = std::strtod(field, &end);
    if (end == field || !std::isfinite(value)) {
        return false;
    }
    *out = value;
    return true;
}

const char* kind_name(const char* address) {
    size_t n = std::strlen(address);
    if (n < 3) {
        return address;
    }
    return address + (n - 3);
}

void apply_position(NmeaSentence* out, const char* lat, const char* ns, const char* lon, const char* ew) {
    double lat_deg = 0.0;
    double lon_deg = 0.0;
    if (lat == nullptr || ns == nullptr || lon == nullptr || ew == nullptr) {
        return;
    }
    if (!parse_coord(lat, 2, ns[0], 'N', 'S', &lat_deg)) {
        return;
    }
    if (!parse_coord(lon, 3, ew[0], 'E', 'W', &lon_deg)) {
        return;
    }
    out->pos_set = true;
    out->lat_deg = lat_deg;
    out->lon_deg = lon_deg;
}

void apply_time(NmeaSentence* out, const char* field) {
    int hour = 0;
    int minute = 0;
    int second = 0;
    if (parse_hhmmss(field, &hour, &minute, &second)) {
        out->time_set = true;
        out->hour = hour;
        out->minute = minute;
        out->second = second;
    }
}

void parse_rmc(NmeaSentence* out, const char** fields, int count) {
    out->kind = NMEA_KIND_RMC;
    if (count > 1) {
        apply_time(out, fields[1]);
    }
    bool valid = count > 2 && fields[2][0] == 'A';
    if (valid && count > 6) {
        apply_position(out, fields[3], fields[4], fields[5], fields[6]);
    }
    double sog = 0.0;
    if (valid && count > 7 && field_number(fields[7], &sog) && sog >= 0.0) {
        out->sog_set = true;
        out->sog_knots = sog;
    }
    double cog = 0.0;
    if (valid && count > 8 && field_number(fields[8], &cog)) {
        out->cog_true_set = true;
        out->cog_true_deg = cog;
    }
    if (count > 9) {
        int day = 0;
        int month = 0;
        int year = 0;
        if (parse_date(fields[9], &day, &month, &year)) {
            out->date_set = true;
            out->day = day;
            out->month = month;
            out->year = year;
        }
    }
    double variation = 0.0;
    if (valid && count > 11 && field_number(fields[10], &variation) && variation >= 0.0) {
        char ew = (char)std::toupper((unsigned char)fields[11][0]);
        if (ew == 'E' || ew == 'W') {
            out->variation_set = true;
            out->variation_deg = variation;
            out->variation_ew = ew;
        }
    }
}

void parse_gga(NmeaSentence* out, const char** fields, int count) {
    out->kind = NMEA_KIND_GGA;
    if (count > 1) {
        apply_time(out, fields[1]);
    }
    int quality = 0;
    if (count > 6 && fields[6][0] != '\0') {
        quality = std::atoi(fields[6]);
    }
    if (quality >= 1 && count > 5) {
        apply_position(out, fields[2], fields[3], fields[4], fields[5]);
    }
}

void parse_gll(NmeaSentence* out, const char** fields, int count) {
    out->kind = NMEA_KIND_GLL;
    bool valid = count > 6 && fields[6][0] == 'A';
    if (valid && count > 4) {
        apply_position(out, fields[1], fields[2], fields[3], fields[4]);
    }
    if (count > 5) {
        apply_time(out, fields[5]);
    }
}

void parse_vtg(NmeaSentence* out, const char** fields, int count) {
    out->kind = NMEA_KIND_VTG;
    double cog_true = 0.0;
    if (count > 2 && field_number(fields[1], &cog_true)) {
        char unit = (char)std::toupper((unsigned char)fields[2][0]);
        if (unit == 'T' || unit == '\0') {
            out->cog_true_set = true;
            out->cog_true_deg = cog_true;
        }
    }
    double cog_mag = 0.0;
    if (count > 4 && field_number(fields[3], &cog_mag)) {
        char unit = (char)std::toupper((unsigned char)fields[4][0]);
        if (unit == 'M' || unit == '\0') {
            out->cog_mag_set = true;
            out->cog_mag_deg = cog_mag;
        }
    }
    double sog = 0.0;
    if (count > 6 && field_number(fields[5], &sog) && sog >= 0.0) {
        char unit = (char)std::toupper((unsigned char)fields[6][0]);
        if (unit == 'N' || unit == '\0') {
            out->sog_set = true;
            out->sog_knots = sog;
        }
    }
}

}  // namespace

uint8_t nmea_body_checksum(const char* bytes_after_dollar, size_t length) {
    uint8_t sum = 0;
    for (size_t i = 0; i < length; i++) {
        sum = (uint8_t)(sum ^ (uint8_t)bytes_after_dollar[i]);
    }
    return sum;
}

bool nmea_append_checksum_crlf(char* sentence, size_t cap) {
    if (sentence == nullptr || sentence[0] != '$') {
        return false;
    }
    size_t length = std::strlen(sentence);
    if (length + 6 > cap) {
        return false;
    }
    uint8_t sum = nmea_body_checksum(sentence + 1, length - 1);
    std::snprintf(sentence + length, cap - length, "*%02X\r\n", sum);
    return true;
}

bool nmea_parse(const char* line, NmeaSentence* out) {
    if (out == nullptr) {
        return false;
    }
    *out = NmeaSentence{};
    if (line == nullptr) {
        return false;
    }
    const char* dollar = std::strchr(line, '$');
    if (dollar == nullptr) {
        return false;
    }
    char buf[100];
    size_t n = 0;
    for (const char* p = dollar + 1; *p != '\0' && *p != '\r' && *p != '\n' && *p != '*'; ++p) {
        if (n + 1 >= sizeof(buf)) {
            return true;
        }
        buf[n++] = *p;
    }
    buf[n] = '\0';
    const char* star = std::strchr(dollar, '*');
    if (star == nullptr || hex_value(star[1]) < 0 || hex_value(star[2]) < 0) {
        return true;
    }
    if (star[3] != '\0' && star[3] != '\r' && star[3] != '\n' && star[3] != ' ') {
        return true;
    }
    uint8_t expect = nmea_body_checksum(buf, n);
    uint8_t got = (uint8_t)((hex_value(star[1]) << 4) | hex_value(star[2]));
    if (expect != got) {
        return true;
    }
    out->checksum_ok = true;

    const char* fields[20];
    int count = 0;
    fields[count++] = buf;
    for (size_t i = 0; i < n; i++) {
        if (buf[i] == ',') {
            buf[i] = '\0';
            if (count < 20) {
                fields[count++] = buf + i + 1;
            }
        }
    }
    const char* type = kind_name(fields[0]);
    if (std::strcmp(type, "RMC") == 0) {
        parse_rmc(out, fields, count);
    } else if (std::strcmp(type, "GGA") == 0) {
        parse_gga(out, fields, count);
    } else if (std::strcmp(type, "GLL") == 0) {
        parse_gll(out, fields, count);
    } else if (std::strcmp(type, "VTG") == 0) {
        parse_vtg(out, fields, count);
    } else {
        out->kind = NMEA_KIND_OTHER;
    }
    return true;
}

bool nmea_format_mwv(char* out, size_t cap, const char* talker, double angle_deg, double speed_knots) {
    if (out == nullptr || cap < 16 || !talker_ok(talker) || !std::isfinite(angle_deg) ||
        !std::isfinite(speed_knots)) {
        return false;
    }
    char angle[16];
    char speed[16];
    if (append_tenths(angle, sizeof(angle), seatalk_wrap360(angle_deg)) < 0) {
        return false;
    }
    if (append_tenths(speed, sizeof(speed), speed_knots < 0.0 ? 0.0 : speed_knots) < 0) {
        return false;
    }
    if (std::snprintf(out, cap, "$%sMWV,%s,R,%s,N,A", talker, angle, speed) < 0) {
        return false;
    }
    return nmea_append_checksum_crlf(out, cap);
}

bool nmea_format_dbt(char* out, size_t cap, double feet) {
    if (out == nullptr || cap < 24 || !std::isfinite(feet) || feet < 0.0) {
        return false;
    }
    char feet_text[16];
    char metres_text[16];
    char fathoms_text[16];
    if (append_hundredths(feet_text, sizeof(feet_text), feet) < 0 ||
        append_hundredths(metres_text, sizeof(metres_text), feet * 0.3048) < 0 ||
        append_hundredths(fathoms_text, sizeof(fathoms_text), feet / 6.0) < 0) {
        return false;
    }
    if (std::snprintf(out, cap, "$SDDBT,%s,f,%s,M,%s,F", feet_text, metres_text, fathoms_text) < 0) {
        return false;
    }
    return nmea_append_checksum_crlf(out, cap);
}

bool nmea_format_dpt(char* out, size_t cap, double feet) {
    if (out == nullptr || cap < 16 || !std::isfinite(feet) || feet < 0.0) {
        return false;
    }
    char metres_text[16];
    if (append_hundredths(metres_text, sizeof(metres_text), feet * 0.3048) < 0) {
        return false;
    }
    if (std::snprintf(out, cap, "$SDDPT,%s,", metres_text) < 0) {
        return false;
    }
    return nmea_append_checksum_crlf(out, cap);
}

bool nmea_format_vhw(char* out, size_t cap, double knots) {
    if (out == nullptr || cap < 24 || !std::isfinite(knots) || knots < 0.0) {
        return false;
    }
    char knots_text[16];
    char kmh_text[16];
    if (append_hundredths(knots_text, sizeof(knots_text), knots) < 0 ||
        append_hundredths(kmh_text, sizeof(kmh_text), knots * 1.852) < 0) {
        return false;
    }
    if (std::snprintf(out, cap, "$VWVHW,,,,%s,N,%s,K", knots_text, kmh_text) < 0) {
        return false;
    }
    return nmea_append_checksum_crlf(out, cap);
}

bool nmea_format_vlw(char* out, size_t cap, bool total_ok, double total_nm, bool trip_ok,
                     double trip_nm) {
    if (out == nullptr || cap < 24) {
        return false;
    }
    if (total_ok && (!std::isfinite(total_nm) || total_nm < 0.0)) {
        return false;
    }
    if (trip_ok && (!std::isfinite(trip_nm) || trip_nm < 0.0)) {
        return false;
    }
    if (!total_ok && !trip_ok) {
        return false;
    }
    char total_text[16] = "";
    char trip_text[16] = "";
    if (total_ok && append_hundredths(total_text, sizeof(total_text), total_nm) < 0) {
        return false;
    }
    if (trip_ok && append_hundredths(trip_text, sizeof(trip_text), trip_nm) < 0) {
        return false;
    }
    int wrote = 0;
    if (total_ok && trip_ok) {
        wrote = std::snprintf(out, cap, "$VWVLW,%s,N,%s,N", total_text, trip_text);
    } else if (total_ok) {
        wrote = std::snprintf(out, cap, "$VWVLW,%s,N,,", total_text);
    } else {
        wrote = std::snprintf(out, cap, "$VWVLW,,,%s,N", trip_text);
    }
    if (wrote < 0) {
        return false;
    }
    return nmea_append_checksum_crlf(out, cap);
}

bool nmea_format_vwr(char* out, size_t cap, const char* talker, double angle_right_deg,
                     double speed_knots) {
    if (out == nullptr || cap < 24 || !talker_ok(talker) || !std::isfinite(angle_right_deg) ||
        !std::isfinite(speed_knots)) {
        return false;
    }
    double angle = seatalk_wrap360(angle_right_deg);
    char side = 'R';
    if (angle > 180.0) {
        side = 'L';
        angle = 360.0 - angle;
    }
    double knots = speed_knots < 0.0 ? 0.0 : speed_knots;
    char angle_text[16];
    char knots_text[16];
    char ms_text[16];
    char kmh_text[16];
    if (append_tenths(angle_text, sizeof(angle_text), angle) < 0 ||
        append_tenths(knots_text, sizeof(knots_text), knots) < 0 ||
        append_tenths(ms_text, sizeof(ms_text), knots * (1852.0 / 3600.0)) < 0 ||
        append_tenths(kmh_text, sizeof(kmh_text), knots * 1.852) < 0) {
        return false;
    }
    if (std::snprintf(out, cap, "$%sVWR,%s,%c,%s,N,%s,M,%s,K", talker, angle_text, side, knots_text,
                      ms_text, kmh_text) < 0) {
        return false;
    }
    return nmea_append_checksum_crlf(out, cap);
}

void nmea_apply_to_gps(const NmeaSentence* sentence, SeatalkGps* gps) {
    if (sentence == nullptr || gps == nullptr || !sentence->checksum_ok) {
        return;
    }
    if (sentence->pos_set) {
        gps->pos_valid = true;
        gps->lat_deg = sentence->lat_deg;
        gps->lon_deg = sentence->lon_deg;
    }
    if (sentence->time_set) {
        gps->time_valid = true;
        gps->hour = sentence->hour;
        gps->minute = sentence->minute;
        gps->second = sentence->second;
    }
    if (sentence->date_set) {
        gps->date_valid = true;
        gps->day = sentence->day;
        gps->month = sentence->month;
        gps->year = sentence->year;
    }
    if (sentence->sog_set) {
        gps->sog_valid = true;
        gps->sog_knots = sentence->sog_knots;
    }
    if (sentence->variation_set) {
        gps->variation_valid = true;
        gps->variation_deg = sentence->variation_deg;
        gps->variation_ew = sentence->variation_ew;
    }
    if (sentence->cog_mag_set) {
        gps->cog_mag_valid = true;
        gps->cog_mag_deg = seatalk_wrap360(sentence->cog_mag_deg);
    } else if (sentence->cog_true_set && (sentence->variation_set || gps->variation_valid)) {
        double variation = sentence->variation_set ? sentence->variation_deg : gps->variation_deg;
        char ew = sentence->variation_set ? sentence->variation_ew : gps->variation_ew;
        gps->cog_mag_valid = true;
        gps->cog_mag_deg = seatalk_magnetic_course(sentence->cog_true_deg, variation, ew);
    }
}
