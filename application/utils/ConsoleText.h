#pragma once

#include <cstdint>
#include <string_view>
#include <type_traits>

namespace geoputer {

struct LogHex { uint32_t value; };
struct LogCoordinate { double value; };

// Sends each fragment to the output while the caller holds the CDC lease.
class ConsoleText {
public:
    using Write = bool (*)(void*, std::string_view);

    ConsoleText(Write write, void* context) : write_(write), context_(context) {}

    bool append(std::string_view text);
    bool append(LogHex value);
    bool append(LogCoordinate coordinate);

    template<class Integer, std::enable_if_t<std::is_integral_v<Integer>, int> = 0>
    bool append(Integer value) {
        if constexpr (std::is_signed_v<Integer>) return appendSigned(value);
        else return appendUnsigned(value);
    }

private:
    bool appendSigned(int64_t value);
    bool appendUnsigned(uint64_t value);

    Write write_;
    void* context_;
};

} // namespace geoputer
