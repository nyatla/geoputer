#pragma once

#include <cstdint>
#include <string_view>

namespace geoputer::reference {

inline void skipSpace(std::string_view& text) {
    const auto next = text.find_first_not_of(" \t\r");
    text.remove_prefix(next == text.npos ? text.size() : next);
}

inline bool coordinate(std::string_view token, uint32_t limit, int32_t& output) {
    const bool negative = !token.empty() && token.front() == '-';
    if (negative) token.remove_prefix(1);
    uint32_t magnitude = 0;
    if (token.empty()) return false;
    for (const char ch : token) {
        if (ch < '0' || ch > '9' || magnitude > (limit - (ch-'0'))/10) return false;
        magnitude = magnitude*10 + (ch-'0');
    }
    output = negative ? -static_cast<int32_t>(magnitude) : static_cast<int32_t>(magnitude);
    return true;
}

// The outer parser has already validated JSON grammar and duplicate keys.
inline bool nextPoint(std::string_view& points,int32_t& lat,int32_t& lon) {
    const auto end = points.find('}');
    if (end == points.npos) return false;
    auto point = points.substr(0,end);
    skipSpace(point);
    if (point.empty() || point.front() != '{') return false;
    point.remove_prefix(1);
    bool have_lat = false, have_lon = false;
    for (unsigned i=0; i<2; ++i) {
        skipSpace(point);
        const auto colon = point.find(':');
        if (colon == point.npos) return false;
        const auto key = point.substr(0,colon);
        const auto key_end = key.find_last_not_of(" \t\r");
        point.remove_prefix(colon+1);
        skipSpace(point);
        const auto comma = point.find(',');
        if ((i == 0) != (comma != point.npos)) return false;
        auto value = point.substr(0,comma);
        const auto value_end = value.find_last_not_of(" \t\r");
        value = value.substr(0,value_end == value.npos ? 0 : value_end+1);
        if (key.substr(0,key_end+1) == "\"lat\"" && !have_lat)
            have_lat = coordinate(value,900000000,lat);
        else if (key.substr(0,key_end+1) == "\"lon\"" && !have_lon)
            have_lon = coordinate(value,1800000000,lon);
        else return false;
        if (i == 0) point.remove_prefix(comma+1);
    }
    points.remove_prefix(end+1);
    skipSpace(points);
    if (!points.empty()) {
        if (points.front() != ',') return false;
        points.remove_prefix(1);
    }
    return have_lat && have_lon;
}

inline bool readUint32(std::string_view token, uint32_t& output) {
    if (token.empty()) return false;
    uint32_t value = 0;
    for (const auto ch : token) {
        if (ch < '0' || ch > '9' || value > (UINT32_MAX - (ch - '0')) / 10) return false;
        value = value * 10 + (ch - '0');
    }
    output = value;
    return true;
}

inline bool nextRegion(std::string_view& regions,uint32_t& code) {
    skipSpace(regions);
    const auto comma = regions.find(',');
    auto token = regions.substr(0,comma);
    const auto end = token.find_last_not_of(" \t\r");
    if (end == token.npos || !readUint32(token.substr(0,end+1),code)) return false;
    regions.remove_prefix(comma == regions.npos ? regions.size() : comma+1);
    return true;
}

inline bool readFileVersion(std::string_view token, uint64_t& version) {
    if (token.size() != 18 || token.front() != '"' || token.back() != '"') return false;
    for (const auto ch : token.substr(1,16)) {
        if (ch >= '0' && ch <= '9') version = (version << 4) | unsigned(ch - '0');
        else if (ch >= 'a' && ch <= 'f') version = (version << 4) | unsigned(ch - 'a' + 10);
        else return false;
    }
    return true;
}

inline void formatFileVersion(uint64_t value, char (&out)[17]) {
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned digit = 0; digit < 16; ++digit)
        out[digit] = hex[(value >> (60 - digit*4)) & 15];
    out[16] = '\0';
}

} // namespace geoputer::reference
