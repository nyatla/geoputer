#pragma once
#include "../../task/ui/ChoiceDialog.h"
#include "ClockEntryModel.h"
#include "../../task/ui/UiShortcutGuide.h"
#include "../../task/storage/StorageActivity.h"
namespace geoputer {
template<class View,class Action> class PanelModel {
public:
 const View& data()const{return data_;}const ChoiceDialog& dialog()const{return dialog_;}
 bool confirming()const{return dialog_.active();}const Action& action()const{return action_;}
 const char* resultError()const{return result_error_;}
 ResultTone resultTone()const{return result_tone_;}
 void showScreenshotError(const char* error){showResult(error,error,data_.settings.language,ResultTone::Error);}
 uint32_t revision()const{return revision_;}bool takeRedraw(){const bool v=redraw_;redraw_=false;return v;}
 BatteryStatus battery()const{return battery_;}
 bool needsBatteryWhileScreenOff() const { return false; }
 void setBattery(int percent,bool charging,bool known){BatteryStatus next{static_cast<int8_t>(percent),charging,known};if(next.percent!=battery_.percent||next.charging!=battery_.charging||next.charge_known!=battery_.charge_known){battery_=next;redraw_=true;}}
 bool sdAccessLit()const{return data_.storage.sd.active || (sd_seen_ && now_-sd_at_<150);}
 void tick(uint32_t now){const bool lit=sdAccessLit();now_=now;if(lit!=sdAccessLit())redraw_=true;}
 bool pending()const{return action_.id!=0;}
 bool screenOffAvailable() const {
  return data_.clock.phase==StartupPhase::Running && !data_.clock.required &&
         data_.clock.acquisition!=ClockAcquireState::Waiting && !pending() && !confirming() && !resultError();
 }
 bool screenOff() const {
  return display_==DisplayState::BeforeWake || display_==DisplayState::Off;
 }
 bool screenDimmed() const { return display_==DisplayState::Dimmed; }
 uint8_t backlight(uint8_t normal) const { return screenOff() ? 0 : screenDimmed() ? 10 : normal; }
 void updateAutoDim(uint32_t now, bool key_held, bool eligible) {
  const uint32_t timeout=uint32_t(data_.settings.idle_seconds)*1000;
  if(display_!=DisplayState::On || !timeout || key_held || !eligible || !screenOffAvailable()) {
   dim_timing_=false;
   return;
  }
  if(!dim_timing_) {
   dim_timing_=true;
   dim_started_=now;
  } else if(now-dim_started_>=timeout) {
   display_=DisplayState::Dimmed;
  }
 }
 bool handleScreenPower(bool any_key, bool screen_off_pressed) {
  if((display_==DisplayState::On || display_==DisplayState::Dimmed) && screen_off_pressed && screenOffAvailable()) {
   display_=DisplayState::BeforeWake;
   return true;
  }
  switch(display_) {
   case DisplayState::On:
    return false;
   case DisplayState::Dimmed:
    if(!any_key)return false;
    display_=DisplayState::AfterWake;
    break;
   case DisplayState::BeforeWake:
    if(!any_key)display_=DisplayState::Off;
    break;
   case DisplayState::Off:
    if(any_key) {
     display_=DisplayState::AfterWake;
     requestRedraw();
    }
    break;
   case DisplayState::AfterWake:
    // Swallow the entire wake press, including repeats or a modifier chord.
    if(!any_key)display_=DisplayState::On;
    break;
  }
  return true;
 }
protected:
 void showResultError(const char* ja,const char* en,UiLanguage language) {
  showResult(ja,en,language,ResultTone::Error);
 }
 void showResult(const char* ja,const char* en,UiLanguage language,ResultTone tone) {
  result_error_=language==UiLanguage::Japanese?ja:en;
  result_tone_=tone;
  redraw_=true;
 }
 bool dismissResultError() {
  if(!result_error_)return false;
  result_error_=nullptr;redraw_=true;return true;
 }
 void updateClock(ClockEntryModel& clock,const View& next,bool rejected) {
  const auto state=next.clock.acquisition;
  const auto language=next.settings.language;
  clock.update(next.clock,rejected);
  if(!next.clock.required)return;
  if(rejected)showResultError("時刻設定に失敗しました","Could not set the clock",language);
  if(state==data_.clock.acquisition)return;
  switch(state) {
   case ClockAcquireState::TimedOut:showResultError("GPS時刻を取得できません","GPS time not received",language);break;
   case ClockAcquireState::Unavailable:showResultError("GPSを利用できません","GPS unavailable",language);break;
   case ClockAcquireState::TimeZoneError:showResultError("タイムゾーンを保存できません","Could not save time zone",language);break;
   default:break;
  }
 }
 ModeClockCommand clockKey(ClockEntryModel& clock,UiKey key) {
  const auto command=clock.key(key);
  if(key==UiKey::Enter && command==ModeClockCommand::None && clock.invalid())
   showResultError("日時を確認してください","Invalid date/time",data_.settings.language);
  return command;
 }
 void updateData(const View& next,uint32_t processed){if(next.storage.sd.access_id!=data_.storage.sd.access_id){sd_seen_=true;sd_at_=now_;}data_=next;if(action_.id && action_.id==processed)action_={};redraw_=true;}
 void requestRedraw(){redraw_=true;}
 void changed(){++revision_;requestRedraw();}
 void beginAction(){action_={};if(!++id_)++id_;action_.id=id_;changed();}
 View data_{};Action action_{};ChoiceDialog dialog_;
private:
 enum class DisplayState : uint8_t { On, Dimmed, BeforeWake, Off, AfterWake };
 const char* result_error_=nullptr;
 BatteryStatus battery_{};uint32_t revision_=1,id_=0,now_=0,sd_at_=0;bool redraw_=true,sd_seen_=false;ResultTone result_tone_=ResultTone::Error;
 DisplayState display_=DisplayState::On;
 uint32_t dim_started_=0;
 bool dim_timing_=false;
};
}
