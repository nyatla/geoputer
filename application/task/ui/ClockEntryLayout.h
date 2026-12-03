#pragma once

#include "ClockEditor.h"
#include "ScreenPainter.h"
#include "SettingsLayout.h"

namespace geoputer {

inline void drawClockWait(ScreenPainter& painter, bool japanese) {
    const auto role=japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    painter.drawText(4,29,japanese?"GPS時刻を待機中":"Waiting for GPS time",role,TFT_YELLOW);
    painter.drawText(4,57,japanese?"受信後に自動で開始":"Starts after reception",role);
}

inline const char* clockGpsLabel(bool japanese) {
    return japanese ? "GPS時刻を設定" : "Set from GPS";
}

inline const char* clockAcquisitionHint(ClockAcquireState state) {
    switch (state) {
        case ClockAcquireState::Waiting: return "WAIT GPS TIME (10S)";
        default: return nullptr;
    }
}

// A null GPS label removes that row. The caller owns mode-specific actions.
inline void drawClockEntry(ScreenPainter& painter, const ClockEditor& editor, unsigned selection,
                           bool japanese, const char* gps_label, const char* hint, bool submit) {
    const auto role=japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    const char* labels[]={japanese?"タイムゾーン":"Time zone",japanese?"年月日":"Date",japanese?"時刻":"Time"};
    const unsigned count=ClockEditor::rowCount(gps_label!=nullptr,submit);
    const unsigned first=SettingsLayout::firstVisible(selection,count);
    const auto& t=editor.time;
    for (unsigned visible=0; visible<SettingsLayout::VisibleRows && first+visible<count; ++visible) {
        const unsigned row=first+visible;
        const int y=SettingsLayout::FirstRowY+visible*SettingsLayout::RowStep;
        const bool selected=row==selection;
        const auto ink=selected?TFT_CYAN:TFT_WHITE;
        const auto* label=row<ClockEditor::GpsRow ? labels[row] :
            row==ClockEditor::GpsRow && gps_label ? gps_label : japanese?"現在時刻を設定":"Set current time";
        if (selected) painter.drawText(4,y,">",role,TFT_CYAN);
        painter.drawText(SettingsLayout::LabelX,y,label,role,ink);
        if (!ClockEditor::editable(row)) continue;

        char line[24];
        if (row==ClockEditor::TimeZoneRow) {
            const int offset=editor.offset_hours;
            std::snprintf(line,sizeof(line),"UTC%c%02d:00",offset<0?'-':'+',offset<0?-offset:offset);
        } else if (row==ClockEditor::DateRow) {
            std::snprintf(line,sizeof(line),"%04u-%02u-%02u",t.year,t.month,t.day);
        } else {
            std::snprintf(line,sizeof(line),"%02u:%02u",t.hour,t.minute);
        }
        const int x=SettingsLayout::ValueRight-PixelFont::width(line,TextRole::Ascii8x16);
        painter.drawText(x,y,line,TextRole::Ascii8x16,ink);
        if (selected && row!=ClockEditor::TimeZoneRow) {
            constexpr unsigned date_offsets[]={0,5,8};
            const unsigned offset=row==ClockEditor::DateRow ? date_offsets[editor.field] : editor.field*3;
            const unsigned length=row==ClockEditor::DateRow && editor.field==0 ? 4 : 2;
            char field[5]{};
            std::memcpy(field,line+offset,length);
            painter.drawText(x+static_cast<int>(offset)*8,y,field,TextRole::Ascii8x16,TFT_YELLOW);
        }
    }
    painter.text(4,110,hint,TFT_LIGHTGREY);
}

}  // namespace geoputer
