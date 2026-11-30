#pragma once
#include "WifiMessages.h"
#include "../common/PanelModel.h"
#include "../common/ClockEntryModel.h"
namespace geoputer {
class WifiUiModel:public PanelModel<WifiUiData,WifiAction> {
public:
 void update(const WifiUiData& next,uint32_t processed,ActionResult result=ActionResult::Applied){clock_.update(next.clock,processed==action_.id&&result==ActionResult::Rejected);if(page_==WifiPage::ConnectionQr&&!data_.storage.wifi.clients&&next.storage.wifi.clients)page_=WifiPage::WebQr;updateData(next,processed);if(next.storage.wifi.phase==WifiPhase::Stopping)dialog_.close();}
 WifiPage wifiPage()const{return page_;}
 const ClockEntryModel& clockEntry()const{return clock_;}
 bool accepting()const{return !pending() && data_.storage.wifi.phase!=WifiPhase::Stopping;}
 UiShortcutGuide shortcutGuide()const {if(data_.clock.required)return clock_.guide(accepting());const auto active=accepting();if(confirming())return dialogGuide(active);UiShortcutGuide row;row.key(UiKey::Escape,active);row.group();row.key(UiKey::Recalculate,active&&data_.storage.wifi.url[0]);row.key(UiKey::Left,active);row.key(UiKey::Right,active);return row;}
 void key(UiKey k){if(k==UiKey::Back)k=UiKey::Escape;if(!accepting())return;
  if(data_.clock.required){
   const auto command=clock_.key(k);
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
