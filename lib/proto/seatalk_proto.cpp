#include "seatalk_proto.h"

#include <cmath>
#include <cstring>

namespace {

constexpr double kKnot = 1852.0 / 3600.0;

int push_byte(SeatalkDatagram* out, uint8_t value) {
    if (out->len >= SEATALK_DATAGRAM_MAX) {
        return -1;
    }
    out->bytes[out->len++] = value;
    return 0;
}

void finish_length(SeatalkDatagram* out, uint8_t command, uint8_t attr) {
    out->len = 0;
    out->bytes[out->len++] = command;
    out->bytes[out->len++] = attr;
}

bool length_ok(const SeatalkDatagram* datagram, uint8_t command) {
    return datagram != nullptr && datagram->len >= 3 && datagram->bytes[0] == command &&
           seatalk_datagram_well_formed(datagram);
}

int16_t code_minutes(int scaled, bool negative_hemisphere, int pos_code) {
    if (scaled < 0) {
        scaled = 0;
    }
    if (scaled > 5999) {
        scaled = 5999;
    }
    if (!negative_hemisphere) {
        return (int16_t)scaled;
    }
    if (pos_code == SEATALK_POS_SIGNBIT) {
        return (int16_t)(0x8000 | scaled);
    }
    // Two's complement cannot store negative zero. Exact degrees in the
    // signed hemisphere are the sign bit alone (0 minutes).
    if (scaled == 0) {
        return (int16_t)0x8000;
    }
    return (int16_t)(-scaled);
}

void decode_minutes(int16_t coded, int pos_code, int* scaled, bool* negative) {
    if (pos_code == SEATALK_POS_SIGNBIT) {
        *negative = (coded & 0x8000) != 0;
        *scaled = coded & 0x7FFF;
        return;
    }
    if (coded == (int16_t)0x8000) {
        *negative = true;
        *scaled = 0;
        return;
    }
    if (coded < 0) {
        *negative = true;
        *scaled = -coded;
        return;
    }
    *negative = false;
    *scaled = coded;
}

bool split_angle(double signed_deg, int max_deg, int scale, int* degrees, int* scaled_min,
                 bool* negative) {
    if (!std::isfinite(signed_deg)) {
        return false;
    }
    double absolute = std::fabs(signed_deg);
    if (absolute > (double)max_deg + 1e-6) {
        return false;
    }
    int deg = (int)std::floor(absolute);
    double minutes = (absolute - (double)deg) * 60.0;
    int scaled = (int)std::lround(minutes * (double)scale);
    int limit = 60 * scale;
    if (scaled >= limit) {
        scaled -= limit;
        deg += 1;
    }
    if (scaled < 0) {
        scaled = 0;
    }
    if (deg > max_deg || (deg == max_deg && scaled != 0)) {
        return false;
    }
    *degrees = deg;
    *scaled_min = scaled;
    *negative = signed_deg < 0.0;
    return true;
}

bool encode_time(SeatalkDatagram* out, int hour, int minute, int second) {
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) {
        return false;
    }
    uint8_t tenth = (uint8_t)(second & 0x0F);
    uint8_t rs = (uint8_t)(((minute & 0x3F) << 2) | ((second >> 4) & 0x03));
    finish_length(out, 0x54, (uint8_t)((tenth << 4) | 0x01));
    push_byte(out, rs);
    push_byte(out, (uint8_t)hour);
    return seatalk_datagram_well_formed(out);
}

bool encode_date(SeatalkDatagram* out, int day, int month, int year) {
    if (day < 1 || day > 31 || month < 1 || month > 12) {
        return false;
    }
    int yy = year % 100;
    if (yy < 0) {
        return false;
    }
    finish_length(out, 0x56, (uint8_t)((month << 4) | 0x01));
    push_byte(out, (uint8_t)day);
    push_byte(out, (uint8_t)yy);
    return seatalk_datagram_well_formed(out);
}

bool encode_sog(SeatalkDatagram* out, double knots) {
    if (!std::isfinite(knots) || knots < 0.0) {
        return false;
    }
    int tenths = (int)std::lround(knots * 10.0);
    if (tenths < 0) {
        tenths = 0;
    }
    if (tenths > 65535) {
        tenths = 65535;
    }
    finish_length(out, 0x52, 0x01);
    push_byte(out, (uint8_t)(tenths & 0xFF));
    push_byte(out, (uint8_t)((tenths >> 8) & 0xFF));
    return seatalk_datagram_well_formed(out);
}

bool encode_variation(SeatalkDatagram* out, double variation_deg, char ew) {
    if (!std::isfinite(variation_deg) || variation_deg < 0.0) {
        return false;
    }
    int degrees = (int)std::lround(variation_deg);
    if (degrees > 127) {
        degrees = 127;
    }
    int signed_west = (ew == 'W' || ew == 'w') ? degrees : -degrees;
    finish_length(out, 0x99, 0x00);
    push_byte(out, (uint8_t)(int8_t)signed_west);
    return seatalk_datagram_well_formed(out);
}

bool encode_filtered_position(SeatalkDatagram* out, uint8_t command, int degrees, int hundredths,
                              bool negative_hemisphere, uint8_t latlon_z, int pos_code) {
    int16_t coded = code_minutes(hundredths, negative_hemisphere, pos_code);
    uint16_t bits = (uint16_t)coded;
    finish_length(out, command, (uint8_t)(((latlon_z & 0x0F) << 4) | 0x02));
    push_byte(out, (uint8_t)degrees);
    push_byte(out, (uint8_t)(bits & 0xFF));
    push_byte(out, (uint8_t)((bits >> 8) & 0xFF));
    return seatalk_datagram_well_formed(out);
}

bool encode_raw_latlon(SeatalkDatagram* out, int lat_deg, int lat_thou, bool south, int lon_deg,
                       int lon_thou, bool east) {
    if (lat_thou < 0 || lat_thou > 59999 || lon_thou < 0 || lon_thou > 59999) {
        return false;
    }
    uint8_t attr = 0x05;
    if (south) {
        attr = (uint8_t)(attr | 0x10);
    }
    if (east) {
        attr = (uint8_t)(attr | 0x20);
    }
    finish_length(out, 0x58, attr);
    push_byte(out, (uint8_t)lat_deg);
    push_byte(out, (uint8_t)((lat_thou >> 8) & 0xFF));
    push_byte(out, (uint8_t)(lat_thou & 0xFF));
    push_byte(out, (uint8_t)lon_deg);
    push_byte(out, (uint8_t)((lon_thou >> 8) & 0xFF));
    push_byte(out, (uint8_t)(lon_thou & 0xFF));
    return seatalk_datagram_well_formed(out);
}

}  // namespace

void seatalk_parser_reset(SeatalkParser* parser) {
    parser->got = 0;
    parser->expected = 0;
    parser->restarts = 0;
}

bool seatalk_parser_feed(SeatalkParser* parser, uint8_t data, bool command, SeatalkDatagram* out) {
    if (command) {
        if (parser->got != 0) {
            parser->restarts++;
        }
        parser->bytes[0] = data;
        parser->got = 1;
        parser->expected = 0;
        return false;
    }
    if (parser->got == 0) {
        return false;
    }
    if (parser->got == 1) {
        parser->bytes[1] = data;
        parser->expected = (uint8_t)(3 + (data & 0x0F));
        parser->got = 2;
        if (parser->expected < 3 || parser->expected > SEATALK_DATAGRAM_MAX) {
            parser->got = 0;
            parser->expected = 0;
            return false;
        }
        return false;
    }
    if (parser->expected < 3 || parser->got >= SEATALK_DATAGRAM_MAX) {
        parser->got = 0;
        parser->expected = 0;
        return false;
    }
    parser->bytes[parser->got++] = data;
    if (parser->got != parser->expected) {
        return false;
    }
    out->len = parser->got;
    std::memcpy(out->bytes, parser->bytes, parser->got);
    parser->got = 0;
    parser->expected = 0;
    return true;
}

bool seatalk_datagram_well_formed(const SeatalkDatagram* datagram) {
    if (datagram == nullptr || datagram->len < 3 || datagram->len > SEATALK_DATAGRAM_MAX) {
        return false;
    }
    return datagram->len == (uint8_t)(3 + (datagram->bytes[1] & 0x0F));
}

void seatalk_frame_logical_bits(SeatalkFrame frame, bool logical_mark[SEATALK_FRAME_BITS]) {
    logical_mark[0] = false;
    for (int bit = 0; bit < 8; bit++) {
        logical_mark[1 + bit] = ((frame.data >> bit) & 0x01) != 0;
    }
    logical_mark[9] = frame.command;
    logical_mark[10] = true;
}

bool seatalk_frame_from_logical_bits(const bool logical_mark[SEATALK_FRAME_BITS], SeatalkFrame* out) {
    if (logical_mark[0] || !logical_mark[10]) {
        return false;
    }
    uint8_t data = 0;
    for (int bit = 0; bit < 8; bit++) {
        if (logical_mark[1 + bit]) {
            data = (uint8_t)(data | (1u << bit));
        }
    }
    out->data = data;
    out->command = logical_mark[9];
    return true;
}

void apparent_wind_clear(ApparentWind* wind) {
    wind->angle_valid = false;
    wind->speed_valid = false;
    wind->angle_deg = 0.0;
    wind->speed_knots = 0.0;
}

bool apparent_wind_ready(const ApparentWind* wind) {
    return wind != nullptr && wind->angle_valid && wind->speed_valid;
}

bool seatalk_wind_apply(const SeatalkDatagram* datagram, ApparentWind* wind) {
    if (!seatalk_datagram_well_formed(datagram) || datagram->len < 4) {
        return false;
    }
    if (datagram->bytes[0] == 0x10) {
        int raw = ((int)datagram->bytes[2] << 8) | datagram->bytes[3];
        wind->angle_deg = seatalk_wrap360(raw / 2.0);
        wind->angle_valid = true;
        return true;
    }
    if (datagram->bytes[0] == 0x11) {
        double magnitude = (double)(datagram->bytes[2] & 0x7F) + (double)(datagram->bytes[3] & 0x0F) / 10.0;
        bool metres_per_second = (datagram->bytes[2] & 0x80) != 0;
        wind->speed_knots = metres_per_second ? magnitude / kKnot : magnitude;
        wind->speed_valid = true;
        return true;
    }
    return false;
}

bool seatalk_depth_decode(const SeatalkDatagram* datagram, SeatalkDepth* depth) {
    if (depth == nullptr || !seatalk_datagram_well_formed(datagram) || datagram->bytes[0] != 0x00 ||
        datagram->len < 5) {
        return false;
    }
    uint8_t flags = datagram->bytes[2];
    int tenths = (int)datagram->bytes[3] | ((int)datagram->bytes[4] << 8);
    depth->feet = (double)tenths / 10.0;
    depth->display_metric_or_fathom = (flags & 0x40) != 0;
    depth->transducer_fault = (flags & 0x04) != 0;
    depth->valid = !depth->transducer_fault && std::isfinite(depth->feet) && depth->feet >= 0.0;
    return true;
}

void seatalk_water_clear(SeatalkWater* water) {
    std::memset(water, 0, sizeof(*water));
}

bool seatalk_water_apply(const SeatalkDatagram* datagram, SeatalkWater* water) {
    if (water == nullptr || !seatalk_datagram_well_formed(datagram)) {
        return false;
    }
    const uint8_t* b = datagram->bytes;
    if (b[0] == 0x20 && datagram->len >= 4) {
        int tenths = (int)b[2] | ((int)b[3] << 8);
        water->speed20_knots = (double)tenths / 10.0;
        water->speed20_valid = true;
        return true;
    }
    if (b[0] == 0x26 && datagram->len >= 7) {
        // Last byte is DE: D is the high nibble. Current speed is valid when D&4.
        uint8_t d_nibble = (uint8_t)(b[6] >> 4);
        uint8_t e_nibble = (uint8_t)(b[6] & 0x0F);
        int hundredths = (int)b[2] | ((int)b[3] << 8);
        water->speed26_display_mph = (e_nibble & 0x02) != 0;
        water->speed26_valid = (d_nibble & 0x04) != 0;
        water->speed26_knots = (double)hundredths / 100.0;
        return true;
    }
    if (b[0] == 0x21 && datagram->len >= 5) {
        int raw = (int)b[2] | ((int)b[3] << 8) | ((int)(b[4] & 0x0F) << 16);
        water->trip21_nm = (double)raw / 100.0;
        water->trip21_valid = true;
        return true;
    }
    if (b[0] == 0x22 && datagram->len >= 4) {
        int raw = (int)b[2] | ((int)b[3] << 8);
        water->total22_nm = (double)raw / 10.0;
        water->total22_valid = true;
        return true;
    }
    if (b[0] == 0x25 && datagram->len >= 7) {
        int z = b[1] >> 4;
        int total_tenths = (int)b[2] | ((int)b[3] << 8) | (z << 16);
        int w = b[6] & 0x0F;
        int trip_hund = (int)b[4] | ((int)b[5] << 8) | (w << 16);
        water->total25_nm = (double)total_tenths / 10.0;
        water->trip25_nm = (double)trip_hund / 100.0;
        water->log25_valid = true;
        return true;
    }
    return false;
}

bool seatalk_select_stw(const SeatalkWater* water, bool fresh20, bool fresh26, double* knots) {
    if (water == nullptr || knots == nullptr) {
        return false;
    }
    if (fresh26 && water->speed26_valid) {
        *knots = water->speed26_knots;
        return true;
    }
    if (fresh20 && water->speed20_valid) {
        *knots = water->speed20_knots;
        return true;
    }
    return false;
}

bool seatalk_select_log(const SeatalkWater* water, bool fresh21, bool fresh22, bool fresh25,
                        bool* total_ok, double* total_nm, bool* trip_ok, double* trip_nm) {
    if (water == nullptr || total_ok == nullptr || total_nm == nullptr || trip_ok == nullptr ||
        trip_nm == nullptr) {
        return false;
    }
    *total_ok = false;
    *trip_ok = false;
    if (fresh25 && water->log25_valid) {
        *total_ok = true;
        *total_nm = water->total25_nm;
        *trip_ok = true;
        *trip_nm = water->trip25_nm;
        return true;
    }
    if (fresh22 && water->total22_valid) {
        *total_ok = true;
        *total_nm = water->total22_nm;
    }
    if (fresh21 && water->trip21_valid) {
        *trip_ok = true;
        *trip_nm = water->trip21_nm;
    }
    return *total_ok || *trip_ok;
}

void seatalk_gps_clear(SeatalkGps* gps) {
    std::memset(gps, 0, sizeof(*gps));
}

double seatalk_wrap360(double deg) {
    if (!std::isfinite(deg)) {
        return 0.0;
    }
    deg = std::fmod(deg, 360.0);
    if (deg < 0.0) {
        deg += 360.0;
    }
    if (deg >= 360.0) {
        deg = 0.0;
    }
    return deg;
}

double seatalk_magnetic_course(double true_deg, double variation_deg, char ew) {
    double magnetic = true_deg;
    if (ew == 'W' || ew == 'w') {
        magnetic += variation_deg;
    } else {
        magnetic -= variation_deg;
    }
    return seatalk_wrap360(magnetic);
}

bool seatalk_encode_cog(SeatalkDatagram* out, double magnetic_deg) {
    if (!std::isfinite(magnetic_deg)) {
        return false;
    }
    double wrapped = seatalk_wrap360(magnetic_deg);
    int half = (int)std::lround(wrapped * 2.0);
    if (half >= 720) {
        half = 0;
    }
    if (half < 0) {
        half = 0;
    }
    int quadrant = half / 180;
    int remainder = half % 180;
    int vw = remainder / 4;
    int frac = remainder % 4;
    uint8_t u = (uint8_t)((quadrant & 0x03) | (frac << 2));
    finish_length(out, 0x53, (uint8_t)(u << 4));
    push_byte(out, (uint8_t)vw);
    return seatalk_datagram_well_formed(out);
}

bool seatalk_decode_cog(const SeatalkDatagram* datagram, double* magnetic_deg) {
    if (!length_ok(datagram, 0x53) || datagram->len < 3) {
        return false;
    }
    uint8_t u = (uint8_t)(datagram->bytes[1] >> 4);
    uint8_t vw = datagram->bytes[2];
    double degrees = (double)(u & 0x03) * 90.0 + (double)(vw & 0x3F) * 2.0 + (double)(u & 0x0C) / 8.0;
    *magnetic_deg = degrees;
    return true;
}

bool seatalk_decode_sog(const SeatalkDatagram* datagram, double* knots) {
    if (!length_ok(datagram, 0x52) || datagram->len < 4) {
        return false;
    }
    int tenths = (int)datagram->bytes[2] | ((int)datagram->bytes[3] << 8);
    *knots = (double)tenths / 10.0;
    return true;
}

bool seatalk_decode_time(const SeatalkDatagram* datagram, int* hour, int* minute, int* second) {
    if (!length_ok(datagram, 0x54) || datagram->len < 4) {
        return false;
    }
    uint8_t attr = datagram->bytes[1];
    uint8_t rs = datagram->bytes[2];
    int tenth = (attr >> 4) & 0x0F;
    *hour = datagram->bytes[3];
    *minute = (rs & 0xFC) / 4;
    *second = ((rs & 0x03) << 4) | tenth;
    return *hour <= 23 && *minute <= 59 && *second <= 59;
}

bool seatalk_decode_date(const SeatalkDatagram* datagram, int* day, int* month, int* year) {
    if (!length_ok(datagram, 0x56) || datagram->len < 4) {
        return false;
    }
    *month = (datagram->bytes[1] >> 4) & 0x0F;
    *day = datagram->bytes[2];
    *year = datagram->bytes[3];
    return *month >= 1 && *month <= 12 && *day >= 1 && *day <= 31;
}

bool seatalk_decode_variation(const SeatalkDatagram* datagram, int* west_positive_deg) {
    if (!length_ok(datagram, 0x99) || datagram->len < 3) {
        return false;
    }
    *west_positive_deg = (int)(int8_t)datagram->bytes[2];
    return true;
}

bool seatalk_decode_lat50(const SeatalkDatagram* datagram, int pos_code, double* lat_deg) {
    if (!length_ok(datagram, 0x50) || datagram->len < 5) {
        return false;
    }
    int degrees = datagram->bytes[2];
    int16_t coded = (int16_t)((uint16_t)datagram->bytes[3] | ((uint16_t)datagram->bytes[4] << 8));
    int scaled = 0;
    bool south = false;
    decode_minutes(coded, pos_code, &scaled, &south);
    double value = (double)degrees + ((double)scaled / 100.0) / 60.0;
    *lat_deg = south ? -value : value;
    return true;
}

bool seatalk_decode_lon51(const SeatalkDatagram* datagram, int pos_code, double* lon_deg) {
    if (!length_ok(datagram, 0x51) || datagram->len < 5) {
        return false;
    }
    int degrees = datagram->bytes[2];
    int16_t coded = (int16_t)((uint16_t)datagram->bytes[3] | ((uint16_t)datagram->bytes[4] << 8));
    int scaled = 0;
    bool east = false;
    decode_minutes(coded, pos_code, &scaled, &east);
    double value = (double)degrees + ((double)scaled / 100.0) / 60.0;
    *lon_deg = east ? value : -value;
    return true;
}

bool seatalk_decode_latlon58(const SeatalkDatagram* datagram, double* lat_deg, double* lon_deg) {
    if (!length_ok(datagram, 0x58) || datagram->len < 8) {
        return false;
    }
    uint8_t z = (uint8_t)(datagram->bytes[1] >> 4);
    bool south = (z & 0x01) != 0;
    bool east = (z & 0x02) != 0;
    int lat_min = ((int)datagram->bytes[3] << 8) | datagram->bytes[4];
    int lon_min = ((int)datagram->bytes[6] << 8) | datagram->bytes[7];
    double lat = (double)datagram->bytes[2] + ((double)lat_min / 1000.0) / 60.0;
    double lon = (double)datagram->bytes[5] + ((double)lon_min / 1000.0) / 60.0;
    *lat_deg = south ? -lat : lat;
    *lon_deg = east ? lon : -lon;
    return true;
}

int seatalk_encode_gps(const SeatalkGps* gps, SeatalkDatagram* out, int max_out, uint8_t latlon_z,
                       int pos_code) {
    if (gps == nullptr || out == nullptr || max_out <= 0) {
        return 0;
    }
    int count = 0;
    auto push = [&](bool ok, const SeatalkDatagram& datagram) {
        if (ok && count < max_out && seatalk_datagram_well_formed(&datagram)) {
            out[count++] = datagram;
        }
    };

    if (gps->time_valid) {
        SeatalkDatagram datagram{};
        push(encode_time(&datagram, gps->hour, gps->minute, gps->second), datagram);
    }
    if (gps->date_valid) {
        SeatalkDatagram datagram{};
        push(encode_date(&datagram, gps->day, gps->month, gps->year), datagram);
    }
    if (gps->pos_valid) {
        int lat_deg = 0;
        int lat_thou = 0;
        bool south = false;
        int lon_deg = 0;
        int lon_thou = 0;
        bool west = false;
        bool lat_ok = split_angle(gps->lat_deg, 90, 1000, &lat_deg, &lat_thou, &south);
        bool lon_ok = split_angle(gps->lon_deg, 180, 1000, &lon_deg, &lon_thou, &west);
        if (lat_ok && lon_ok) {
            SeatalkDatagram raw{};
            push(encode_raw_latlon(&raw, lat_deg, lat_thou, south, lon_deg, lon_thou, !west), raw);
            int lat_h = 0;
            int lon_h = 0;
            bool south_h = false;
            bool west_h = false;
            int lat_deg_h = 0;
            int lon_deg_h = 0;
            if (split_angle(gps->lat_deg, 90, 100, &lat_deg_h, &lat_h, &south_h) &&
                split_angle(gps->lon_deg, 180, 100, &lon_deg_h, &lon_h, &west_h)) {
                SeatalkDatagram lat{};
                SeatalkDatagram lon{};
                push(encode_filtered_position(&lat, 0x50, lat_deg_h, lat_h, south_h, latlon_z, pos_code),
                     lat);
                // East is the signed hemisphere on 0x51 (Knauf: MSB set = east).
                push(encode_filtered_position(&lon, 0x51, lon_deg_h, lon_h, !west_h, latlon_z, pos_code),
                     lon);
            }
        }
    }
    if (gps->sog_valid) {
        SeatalkDatagram datagram{};
        push(encode_sog(&datagram, gps->sog_knots), datagram);
    }
    if (gps->cog_mag_valid) {
        SeatalkDatagram datagram{};
        push(seatalk_encode_cog(&datagram, gps->cog_mag_deg), datagram);
    }
    if (gps->variation_valid) {
        SeatalkDatagram datagram{};
        push(encode_variation(&datagram, gps->variation_deg, gps->variation_ew), datagram);
    }
    return count;
}
