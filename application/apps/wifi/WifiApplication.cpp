#include "WifiApplication.h"
#include <Arduino.h>
#include <tusb.h>
#include "../../BootStatus.h"
#include "../../task/storage/ScreenshotFile.h"
namespace geoputer {
bool WifiApplication::beginClock(){
 if(!clock_.begin())return false;
 data_.settings=panelSettings(clock_.settings());
 if(!events_.initialize()||!results_.initialize()||!ui_.initialize()||!ui_.start("WifiUI",8192,1))return false;
 storage_started_=storage_.initialize()&&storage_.start("WifiStorage",12288,1);
 clock_.startReception(); // A failed receiver leaves manual clock entry available.
 data_.clock=clock_.view();
 data_.clock.tasks_ready=storage_started_;
 data_.clock.phase=StartupPhase::Hardware;
 Channels::UiRequest ui{};ui.kind=MessageKind::SetUiScreen;ui.data=data_;Channels::Result result{};
 return call(TaskId::UI,ui_.inbox(),ui,result)&&result.status==OperationStatus::Ok;
}
bool WifiApplication::beginMode(){
 data_.clock.required=false;
 data_.clock.phase=StartupPhase::Checks;
 if(!publish())return false;
 if(!storage_started_){if(!storage_.initialize()||!storage_.start("WifiStorage",12288,1))return false;storage_started_=true;data_.clock.tasks_ready=true;}
 Channels::StorageRequest request{};request.kind=MessageKind::InitializeStorage;Channels::Result result{};
 request.command.startup_settings=&clock_.settings();
 request.command.selected_dataset=&clock_.dataset();
 if(!call(TaskId::Storage,storage_.inbox(),request,result))return false;
 if(result.status!=OperationStatus::Ok)return false;
 apply(result.storage);
 data_.clock.phase=StartupPhase::Complete;
 if(!publish())return false;
 vTaskDelay(pdMS_TO_TICKS(data_.storage.card_state==CardState::Mounted ?
                         BootStatus::NormalHoldMs : BootStatus::IssueHoldMs));
 request.kind=MessageKind::ActivateStorage;
 if(!call(TaskId::Storage,storage_.inbox(),request,result))return false;
 // The result includes the service error screen if Wi-Fi could not start.
 apply(result.storage);
 data_.clock.phase=StartupPhase::Running;
 cdc_.listen();
 dirty_=true;
 return true;
}
bool WifiApplication::publish(uint32_t processed,ActionResult status){Channels::UiRequest request{};request.kind=MessageKind::UpdateUiContent;request.data=data_;const auto sent_revision=data_.storage.revision;const auto sent_sd=data_.storage.sd.revision;request.processed=processed;request.result=status;Channels::Result result{};const bool ok=call(TaskId::UI,ui_.inbox(),request,result)&&result.status==OperationStatus::Ok;if(ok)dirty_=data_.storage.revision!=sent_revision||data_.storage.sd.revision!=sent_sd;return ok;}
void WifiApplication::drain(){Channels::Event event{};while(events_.receive(event))handleEvent(event);}
void WifiApplication::handleEvent(const Channels::Event& event){
 if(cdc_.handleEvent(event))return;
 if(event.source==TaskId::UI)ui_changed_=true;
 else if(event.source==TaskId::Storage)apply(event.storage);
}
void WifiApplication::apply(const WifiState& state){if(!data_.storage.revision||newerRevision(state.revision,data_.storage.revision)){data_.storage=state;dirty_=true;}else if(newerRevision(state.sd.revision,data_.storage.sd.revision)){data_.storage.sd=state.sd;dirty_=true;}}
void WifiApplication::serviceUi(bool clock_only, TickType_t idle_wait){
 const bool handled=action_receipt_.process<Channels::Result>(ui_changed_,
  [this](Channels::Result& reply) {
   Channels::UiRequest get{};
   get.kind=MessageKind::GetUiContent;
   return call(TaskId::UI,ui_.inbox(),get,reply)&&reply.status==OperationStatus::Ok;
  },
  [this,clock_only](Channels::Result& reply) { return executeAction(reply.action,clock_only); },
  [this](uint32_t id,ActionResult result) { return publish(id,result); });
 if(handled)return;
 if(dirty_){
  publish();
 }else{
  Channels::Event event{};
  if(events_.receive(event,idle_wait))handleEvent(event);
 }
}
ActionResult WifiApplication::executeAction(const WifiAction& action,bool clock_only){
 if(action.kind==WifiActionKind::Clock){
  if(!clock_only)return ActionResult::Rejected;
  const bool applied=clock_.execute(action.clock);
  data_.clock=clock_.view();
  data_.clock.tasks_ready=storage_started_;
  return applied?ActionResult::Applied:ActionResult::Rejected;
 }
 if(clock_only)return ActionResult::Rejected;
 Channels::StorageRequest command{};
 command.source=TaskId::Application;
 command.command.action=action.kind;
 return sendSpeculative(storage_.inbox(),command)==SpeculativeResult::Queued?ActionResult::Applied:ActionResult::Rejected;
}
void WifiApplication::runClockOnce(){
 if(data_.clock.phase==StartupPhase::Hardware){data_.clock.phase=StartupPhase::Clock;dirty_=true;}
 drain();
 serviceUi(true);
 if(!ui_changed_ && clock_.poll()){data_.clock=clock_.view();data_.clock.tasks_ready=storage_started_;dirty_=true;}
}
void WifiApplication::saveScreenshot(){
 auto& frame=ui_.frameBuffer();
 if(!frame.screenshot.pending())return;
 ScreenshotWrite output{frame.data};
 const auto& storage=data_.storage;
 switch(storage.card_state){
  case CardState::NoCard: output.result=ScreenshotResult::NoCard;break;
  case CardState::Mounted: {
   const auto phase=storage.wifi.phase;
   if(storage.sd.active || wifiFileOperationActive(phase) || phase==WifiPhase::Stopping) {
    output.result=ScreenshotResult::Busy;break;
   }
   Channels::StorageRequest request{};
   request.kind=MessageKind::SaveScreenshot;
   request.command.screenshot=&output;
   Channels::Result reply{};
   if(!call(TaskId::Storage,storage_.inbox(),request,reply))output.result=ScreenshotResult::Busy;
   break;
  }
  default:output.result=ScreenshotResult::CardUnavailable;break;
 }
 frame.screenshot.complete(output.result);
}
void WifiApplication::runOnce(){drain();if(data_.storage.wifi.restart_ready){publish();tud_disconnect();vTaskDelay(pdMS_TO_TICKS(150));ESP.restart();return;}
 saveScreenshot();
 serviceUi(false,cdc_.service(ui_.cdcExchange(),ui_.frameBuffer(),data_.storage.wifi.phase != WifiPhase::Stopping));
}
}
