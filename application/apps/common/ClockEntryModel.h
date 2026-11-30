#pragma once

#include "ModeClockTypes.h"
#include "../../task/ui/ClockEditor.h"
#include "../../task/ui/UiShortcutGuide.h"

namespace geoputer {

class ClockEntryModel {
public:
    void update(const ModeClockView& view, bool rejected = false) {
        if (!view.required) { active_ = false; return; }
        if (!active_) {
            active_ = true;
            waiting_ = view.waiting_gps;
            editor_ = {view.hint_valid ? view.hint : ClockEditor::buildDate(),view.offset_hours,0};
            row_ = 0;
            invalid_ = false;
        }
        if (rejected) invalid_ = true;
        acquisition_ = view.acquisition;
        gps_choice_ = view.gps_choice;
        gps_mode_ = view.waiting_gps;
    }

    bool waiting() const { return waiting_; }
    bool invalid() const { return invalid_; }
    bool gpsChoice() const { return gps_choice_; }
    bool gpsFallback() const { return gps_mode_; }
    ClockAcquireState acquisition() const { return acquisition_; }
    uint8_t row() const { return row_; }
    const ClockEditor& editor() const { return editor_; }
    ModeClockAction action(ModeClockCommand command) const { return {editor_.time,editor_.offset_hours,command}; }

    UiShortcutGuide guide(bool accepting) const {
        UiShortcutGuide guide;
        const bool acquiring = acquisition_ == ClockAcquireState::Waiting;
        guide.key(UiKey::Escape,accepting && (gps_mode_ || acquiring));
        if (waiting_ || acquiring) return guide;
        guide.group();
        guide.key(UiKey::Enter,accepting);
        if (ClockEditor::editable(row_)) {
            guide.key(UiKey::Left,accepting);
            guide.key(UiKey::Right,accepting);
        }
        guide.key(UiKey::Up,accepting && row_>0);
        guide.key(UiKey::Down,accepting && row_<ClockEditor::setRow(gps_choice_));
        return guide;
    }

    ModeClockCommand key(UiKey key) {
        if (!active_) return ModeClockCommand::None;
        if (acquisition_ == ClockAcquireState::Waiting)
            return key==UiKey::Escape ? ModeClockCommand::CancelGps : ModeClockCommand::None;
        if (key==UiKey::Escape && gps_mode_) {
            waiting_=!waiting_;
            invalid_=false;
            return ModeClockCommand::None;
        }
        if (waiting_) return ModeClockCommand::None;
        const auto result=editor_.key(key,row_,gps_choice_);
        if (result==ClockEditResult::Changed) invalid_=false;
        if (result==ClockEditResult::GetGpsTime) {
            invalid_=false;
            if (!gps_mode_) return ModeClockCommand::AcquireGps;
            waiting_=true;
        }
        if (result!=ClockEditResult::Submit) return ModeClockCommand::None;
        const auto& t=editor_.time;
        uint64_t utc=0;
        invalid_=!localMinuteUtc({t.year,t.month,t.day,t.hour,t.minute,0},editor_.offset_hours,utc);
        return invalid_ ? ModeClockCommand::None : ModeClockCommand::SetLocal;
    }

private:
    ClockEditor editor_;
    bool active_=false,waiting_=false,gps_mode_=false,invalid_=false;
    uint8_t row_=0;
    bool gps_choice_=true;
    ClockAcquireState acquisition_=ClockAcquireState::Idle;
};

}  // namespace geoputer
