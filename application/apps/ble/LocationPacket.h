#pragma once

#include <cmath>
#include <cstddef>
#include "../../task/gps/GpsTypes.h"

namespace geoputer::ble {

struct LocationPacket {
    uint8_t bytes[10]{};
    size_t size = 2;
    bool hasFix() const { return size == sizeof(bytes); }
};

inline LocationPacket encodeLocation(const GpsSnapshot& gps) {
    LocationPacket packet{};
    // The receiver can retain an older fix after a timeout.
    if (gps.reception != GpsReception::Fix || !gps.fix.valid ||
        !(std::abs(gps.fix.latitude) <= 90 && std::abs(gps.fix.longitude) <= 180)) return packet;

    const auto writeCoordinate = [](uint8_t* bytes, double degrees) {
        const auto value = static_cast<uint32_t>(static_cast<int32_t>(std::lround(degrees * 10'000'000.0)));
        for (unsigned i = 0; i < 4; ++i) bytes[i] = static_cast<uint8_t>(value >> (8 * i));
    };
    packet.bytes[0] = (1u << 7) | (1u << 2); // Position OK and Location Present
    writeCoordinate(packet.bytes + 2, gps.fix.latitude);
    writeCoordinate(packet.bytes + 6, gps.fix.longitude);
    packet.size = sizeof(packet.bytes);
    return packet;
}

} // namespace geoputer::ble
