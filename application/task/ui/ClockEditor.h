#pragma once

#include "UiPrimitives.h"
#include "../../utils/CivilTime.h"
#include "../../utils/SystemClockMode.h"
#include <cstdio>
#include <cstring>

namespace geoputer {

enum class ClockEditResult : uint8_t { Ignored, Changed, GetGpsTime, Submit };

struct ClockEditor {
    static constexpr uint8_t TimeZoneRow = 0, DateRow = 1, TimeRow = 2, GpsRow = 3;
    static constexpr uint8_t setRow(bool gps_choice) { return GpsRow + gps_choice; }
    static constexpr uint8_t rowCount(bool gps_choice, bool submit) { return setRow(gps_choice) + submit; }
    static constexpr bool editable(unsigned row) { return row <= TimeRow; }

    ManualClockInput time{};
    int8_t offset_hours = 9;
    uint8_t field = 0;

    static ManualClockInput buildDate() {
        char month[4]{};
        unsigned day=1, year=2026;
        std::sscanf(__DATE__,"%3s %u %u",month,&day,&year);
        constexpr const char* months[]={"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
        unsigned m=1;
        while(m<12 && std::strcmp(month,months[m-1])) ++m;
        return {static_cast<uint16_t>(year),static_cast<uint8_t>(m),static_cast<uint8_t>(day),0,0};
    }

    ClockEditResult key(UiKey key, uint8_t& row, bool gps_choice, bool submit=true) {
        if ((key==UiKey::Up && row>TimeZoneRow) || (key==UiKey::Down && row+1<rowCount(gps_choice,submit))) {
            row += key==UiKey::Up ? -1 : 1;
            field=0;
            return ClockEditResult::Changed;
        }
        if (key==UiKey::Enter) {
            if (submit && row==setRow(gps_choice)) return ClockEditResult::Submit;
            if (gps_choice && row==GpsRow) return ClockEditResult::GetGpsTime;
            if ((row==DateRow && field<2) || (row==TimeRow && field<1)) ++field;
            else if (row+1<rowCount(gps_choice,submit)) { ++row; field=0; }
            else return ClockEditResult::Ignored;
            return ClockEditResult::Changed;
        }
        if (!editable(row) || (key!=UiKey::Left && key!=UiKey::Right)) return ClockEditResult::Ignored;
        const int step=key==UiKey::Right ? 1 : -1;
        if (row==TimeZoneRow) offset_hours=wrap(offset_hours,step,-12,14);
        else if (row==DateRow) {
            if (field==0) time.year=wrap(time.year,step,1980,2107);
            else if (field==1) time.month=wrap(time.month,step,1,12);
            else time.day=wrap(time.day,step,1,monthDays(time.year,time.month));
            const auto last_day=monthDays(time.year,time.month);
            if (time.day>last_day) time.day=last_day;
        } else if (field==0) time.hour=wrap(time.hour,step,0,23);
        else time.minute=wrap(time.minute,step,0,59);
        return ClockEditResult::Changed;
    }

private:
    static int wrap(int value, int step, int first, int last) {
        const int next=value+step;
        return next<first ? last : next>last ? first : next;
    }
};

}  // namespace geoputer
