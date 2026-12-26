#include "ConsoleText.h"

#include <charconv>
#include <cmath>

namespace geoputer {

bool ConsoleText::append(std::string_view text) {
    return text.empty() || write_(context_, text);
}

bool ConsoleText::appendSigned(int64_t value) {
    if (value >= 0) return appendUnsigned(static_cast<uint64_t>(value));
    return append("-") && appendUnsigned(uint64_t(-(value + 1)) + 1);
}

bool ConsoleText::appendUnsigned(uint64_t value) {
    char digits[24];
    const auto result = std::to_chars(digits, digits + sizeof(digits), value);
    return append({digits, size_t(result.ptr - digits)});
}

bool ConsoleText::append(LogHex value) {
    constexpr char hex[] = "0123456789ABCDEF";
    const char digits[]{hex[(value.value >> 4) & 15], hex[value.value & 15]};
    return append({digits, sizeof(digits)});
}

bool ConsoleText::append(LogCoordinate coordinate) {
    const auto value = coordinate.value;
    if (!std::isfinite(value) || std::abs(value) > 180) return append("nan");
    const auto scaled = static_cast<uint32_t>(std::nearbyint(std::abs(value) * 1000000));
    if (std::signbit(value) && !append("-")) return false;
    if (!appendUnsigned(scaled / 1000000) || !append(".")) return false;
    char fraction[6];
    auto remainder = scaled % 1000000;
    for (auto i = sizeof(fraction); i > 0; --i) {
        fraction[i - 1] = char('0' + remainder % 10);
        remainder /= 10;
    }
    return append({fraction, sizeof(fraction)});
}

} // namespace geoputer
