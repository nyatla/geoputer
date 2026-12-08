#pragma once

#include "ScreenPainter.h"
#include "SettingsLayout.h"
#include "../../BootStatus.h"
#include "../../StartupTypes.h"
#include "../../utils/CivilTime.h"
#include <cstdio>
#include <string_view>

namespace geoputer {

inline BootCheck startupGpsCheck(StartupGps gps) {
    switch (gps) {
        case StartupGps::Starting: return {BootCheckState::Checking, "STARTING"};
        case StartupGps::UartReady: return {BootCheckState::Passed, "UART READY"};
        case StartupGps::Receiving: return {BootCheckState::Passed, "NMEA RX"};
        case StartupGps::NoData: return {BootCheckState::Warning, "NO DATA"};
        case StartupGps::Error: return {BootCheckState::Failed, "UART ERR"};
        case StartupGps::NotUsed: return {BootCheckState::Pending, "NOT USED"};
    }
    return {};
}

class StartupScreen {
public:
    StartupScreen(ScreenPainter& painter, const char* mode, const StartupDisplay& status, unsigned rows)
        : painter_(painter), skip_(rows > VisibleRows ? rows - VisibleRows : 0) {
        painter_.text(4, SettingsLayout::HeaderTextY, status.board, TFT_CYAN);
        painter_.text(236 - 8 * static_cast<int>(std::char_traits<char>::length(mode)),
                      SettingsLayout::HeaderTextY, mode, TFT_LIGHTGREY);
        painter_.canvas().drawFastHLine(0, SettingsLayout::HeaderBottom, 240, TFT_DARKGREY);
        painter_.canvas().drawFastHLine(0, 118, 240, TFT_DARKGREY);
    }

    void check(const char* name, BootCheck result) {
        const auto state = result.state;
        const char* mark = "[.]";
        uint16_t color = TFT_LIGHTGREY;
        switch (state) {
            case BootCheckState::Checking: mark = "[~]"; color = TFT_CYAN; break;
            case BootCheckState::Passed: mark = "[+]"; color = TFT_GREEN; break;
            case BootCheckState::Warning: mark = "[!]"; color = TFT_YELLOW; break;
            case BootCheckState::Failed: mark = "[X]"; color = TFT_RED; break;
            case BootCheckState::Pending: break;
        }
        const auto y = next();
        if (y < 0) return;
        painter_.text(4, y, mark, color);
        painter_.text(36, y, name, color);
        painter_.text(108, y, result.detail ? result.detail : "WAIT", color);
    }

    void clock(const StartupDisplay& status, bool waiting) {
        LocalDateTime local{};
        const auto offset = status.offset_hours;
        if (waiting || status.source == ClockSource::Unknown || !localDateTime(status.utc, offset, local)) {
            check("CLOCK", {BootCheckState::Checking, waiting ? "WAIT FOR GPS" : "WAIT"});
            return;
        }
        const char* source = "TIME";
        switch (status.source) {
            case ClockSource::Rtc: source = "RTC"; break;
            case ClockSource::Gps: source = "GPS"; break;
            case ClockSource::Manual: source = "MANUAL"; break;
            case ClockSource::Unknown: break;
        }
        char line[30];
        std::snprintf(line, sizeof(line), "%04u-%02u-%02u %02u:%02u", local.year % 10000, local.month % 100,
                      local.day % 100, local.hour % 100, local.minute % 100);
        check("CLOCK", {BootCheckState::Passed, line});
        std::snprintf(line, sizeof(line), "%s / UTC%+03d", source, static_cast<int>(offset));
        value("SOURCE", line);
    }

    void value(const char* name, std::string_view value) {
        const auto y = next();
        if (y < 0) return;
        painter_.text(4, y, name, TFT_LIGHTGREY);
        char line[30];
        const size_t length = value.size() < sizeof(line) - 1 ? value.size() : sizeof(line) - 1;
        if (length) value.copy(line, length);
        line[length] = '\0';
        painter_.text(*name ? 84 : 4, y, line);
    }

    static constexpr unsigned FileColumns = 28;
    static unsigned fileRows(std::string_view file) {
        return file.empty() ? 0 : 1 + (file.size() + FileColumns - 1) / FileColumns;
    }

    void file(std::string_view name) {
        if (name.empty()) return;
        value("GLC", "");
        while (!name.empty()) {
            value("", name.substr(0, FileColumns));
            name.remove_prefix(name.size() < FileColumns ? name.size() : FileColumns);
        }
    }

private:
    static constexpr unsigned VisibleRows = 9;

    int next() {
        if (skip_) {
            --skip_;
            return -1;
        }
        return row_ < VisibleRows ? 20 + 10 * static_cast<int>(row_++) : -1;
    }

    ScreenPainter& painter_;
    unsigned skip_;
    unsigned row_ = 0;
};

} // namespace geoputer
