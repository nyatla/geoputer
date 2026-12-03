#pragma once
#include "WifiMessages.h"
#include "../common/PanelModel.h"
namespace geoputer {
class WifiUiModel:public PanelModel<WifiUiData,WifiAction> {
public:
 void update(const WifiUiData& next,uint32_t processed,ActionResult result=ActionResult::Applied){
  const bool rejected=processed && processed==action_.id && result==ActionResult::Rejected;
  updateClock(clock_,next,rejected);
  if(!next.clock.required && rejected)
   showResultError("Wi-Fiの操作に失敗しました","Wi-Fi operation failed",next.settings.language);
  if(next.storage.wifi.restart_error_revision!=data_.storage.wifi.restart_error_revision)
   showResultError("再起動の設定を保存できません","Could not save restart settings",next.settings.language);
  if(page_==WifiPage::ConnectionQr&&!data_.storage.wifi.clients&&next.storage.wifi.clients)page_=WifiPage::WebQr;
  updateData(next,processed);
  if(next.storage.wifi.phase==WifiPhase::Stopping)dialog_.close();
 }
 WifiPage wifiPage()const{return page_;}
 const ClockEntryModel& clockEntry()const{return clock_;}
 void tick(uint32_t now){PanelModel::tick(now);if(clock_.tick(now))changed();}
 bool accepting()const{return !pending() && data_.storage.wifi.phase!=WifiPhase::Stopping;}
 UiShortcutGuide shortcutGuide()const {if(resultError())return {};if(data_.clock.required)return clock_.guide(accepting());const auto active=accepting();if(confirming())return dialog_.shortcutGuide(active);UiShortcutGuide row;row.key(UiKey::Escape,active);row.group();row.key(UiKey::Recalculate,active&&data_.storage.wifi.url[0]);row.key(UiKey::Left,active);row.key(UiKey::Right,active);return row;}
 void key(UiKey k){if(dismissResultError())return;if(k==UiKey::Back)k=UiKey::Escape;if(!accepting())return;
  if(data_.clock.required){
   const auto command=clockKey(clock_,k);
   if(command!=ModeClockCommand::None){beginAction();action_.kind=WifiActionKind::Clock;action_.clock=clock_.action(command);}
   changed();return;
  }
  if(dialog_.active()){const auto kind=dialog_.kind();const auto v=dialog_.keyPressed(k);if(v!=DialogInput::Ignored)changed();if(v==DialogInput::Accepted){beginAction();action_.kind=kind==DialogKind::RegenerateWifi?WifiActionKind::Regenerate:WifiActionKind::Exit;}return;}
  if(k==UiKey::Escape){dialog_.open(DialogKind::ExitWifiMode);changed();}
  else if(k==UiKey::Recalculate && data_.storage.wifi.url[0]){dialog_.open(DialogKind::RegenerateWifi);changed();}
  else if(k==UiKey::Left||k==UiKey::Right){page_=static_cast<WifiPage>((unsigned(page_)+(k==UiKey::Right?1:2))%3);changed();}
 }
private:WifiPage page_=WifiPage::ConnectionQr;ClockEntryModel clock_{};
};
}
