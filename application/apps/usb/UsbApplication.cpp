#include "UsbApplication.h"
#include <Arduino.h>
#include <tusb.h>
#include "../../BootStatus.h"
namespace geoputer {
bool UsbApplication::beginClock(){
 if(!clock_.begin())return false;
 data_.settings=panelSettings(clock_.settings());
 if(!events_.initialize()||!results_.initialize()||!ui_.initialize()||!ui_.start("UsbUI",8192,1))return false;
 storage_started_=storage_.initialize()&&storage_.start("UsbStorage",12288,1);
 clock_.startReception(); // A failed receiver leaves manual clock entry available.
 data_.clock=clock_.view();
 data_.clock.tasks_ready=storage_started_;
 data_.clock.phase=StartupPhase::Hardware;
 Channels::UiRequest ui{};ui.kind=MessageKind::SetUiScreen;ui.data=data_;Channels::Result result{};
 return call(TaskId::UI,ui_.inbox(),ui,result)&&result.status==OperationStatus::Ok;
}
bool UsbApplication::beginMode(){
 data_.clock.required=false;
 data_.clock.phase=StartupPhase::Checks;
 if(!publish())return false;
 if(!storage_started_){if(!storage_.initialize()||!storage_.start("UsbStorage",12288,1))return false;storage_started_=true;data_.clock.tasks_ready=true;}
 Channels::StorageRequest request{};request.kind=MessageKind::InitializeStorage;Channels::Result result{};
 if(data_.storage.revision==0){
  if(!call(TaskId::Storage,storage_.inbox(),request,result)||result.status!=OperationStatus::Ok)return false;
  apply(result.storage);
 }
 data_.clock.phase=StartupPhase::Complete;
 if(!publish())return false;
 vTaskDelay(pdMS_TO_TICKS(data_.storage.usb.ready ?
                         BootStatus::NormalHoldMs : BootStatus::IssueHoldMs));
 data_.clock.phase=StartupPhase::Running;
 dirty_=true; // The mode loop publishes this change and retries on failure.
 cdc_.listen();
 // The host sees media only after the clock and SD initialization are complete.
 vTaskDelay(pdMS_TO_TICKS(150));tud_connect();
 return true;
}
bool UsbApplication::publish(uint32_t processed,ActionResult status){Channels::UiRequest request{};request.kind=MessageKind::UpdateUiContent;request.data=data_;const auto sent_revision=data_.storage.revision;const auto sent_sd=data_.storage.sd.revision;request.processed=processed;request.result=status;Channels::Result result{};const bool ok=call(TaskId::UI,ui_.inbox(),request,result)&&result.status==OperationStatus::Ok;if(ok)dirty_=data_.storage.revision!=sent_revision||data_.storage.sd.revision!=sent_sd;return ok;}
void UsbApplication::drain(){Channels::Event event{};while(events_.receive(event))handleEvent(event);}
void UsbApplication::handleEvent(const Channels::Event& event){
 if(cdc_.handleEvent(event))return;
 if(event.source==TaskId::UI)ui_changed_=true;
 else if(event.source==TaskId::Storage)apply(event.storage);
}
void UsbApplication::apply(const UsbState& state){if(!data_.storage.revision||newerRevision(state.revision,data_.storage.revision)){const auto previous=data_.storage.export_job.phase;data_.storage=state;if(previous!=ExportPhase::Selecting&&state.export_job.phase==ExportPhase::Selecting)need_list_=true;dirty_=true;}else if(newerRevision(state.sd.revision,data_.storage.sd.revision)){data_.storage.sd=state.sd;dirty_=true;}}
void UsbApplication::serviceUi(bool clock_only, TickType_t idle_wait){
 const bool handled=action_receipt_.process<Channels::Result>(ui_changed_,
  [this](Channels::Result& reply) {
   Channels::UiRequest get{};
   get.kind=MessageKind::GetUiContent;
   return call(TaskId::UI,ui_.inbox(),get,reply)&&reply.status==OperationStatus::Ok;
  },
  [this,clock_only](Channels::Result& reply) { return executeAction(reply,clock_only); },
  [this](uint32_t id,ActionResult result) { return publish(id,result); });
 if(handled)return;
 if(dirty_){
  publish();
 }else{
  Channels::Event event{};
  if(events_.receive(event,idle_wait))handleEvent(event);
 }
}
ActionResult UsbApplication::executeAction(Channels::Result& reply,bool clock_only){
 const auto action=reply.action;
 if(action.kind==UsbActionKind::Clock){
  if(!clock_only)return ActionResult::Rejected;
  const bool applied=clock_.execute(action.clock);
  data_.clock=clock_.view();
  data_.clock.tasks_ready=storage_started_;
  return applied?ActionResult::Applied:ActionResult::Rejected;
 }
 if(clock_only)return ActionResult::Rejected;
 Channels::StorageRequest request{};
 request.kind=MessageKind::UsbExportOperation;
 auto& command=request.command;
 command.action=action.kind;
 command.format=action.format;
 command.direction=action.direction;
 const auto& files=data_.storage.files;
 if(action.kind==UsbActionKind::Start){
  if(action.index>=files.count||data_.storage.export_job.phase!=ExportPhase::Selecting)return ActionResult::Rejected;
  std::memcpy(command.name,files.names[action.index],sizeof(command.name));
 }else if(action.kind==UsbActionKind::List){
  if(!files.count)return ActionResult::Rejected;
  const auto anchor=action.direction==LogListDirection::Older?files.count-1:0;
  std::memcpy(command.name,files.names[anchor],sizeof(command.name));
 }
 if(!call(TaskId::Storage,storage_.inbox(),request,reply)||reply.status!=OperationStatus::Ok)return ActionResult::Rejected;
 apply(reply.storage);
 return ActionResult::Applied;
}
void UsbApplication::runClockOnce(){
 if(data_.clock.phase==StartupPhase::Hardware){data_.clock.phase=StartupPhase::Clock;dirty_=true;}
 drain();
 serviceUi(true);
 if(!ui_changed_ && clock_.poll()){data_.clock=clock_.view();data_.clock.tasks_ready=storage_started_;dirty_=true;}
}
void UsbApplication::runOnce(){drain();if(data_.storage.restart_ready){publish();tud_disconnect();vTaskDelay(pdMS_TO_TICKS(150));ESP.restart();return;}
 if(need_list_&&!data_.storage.busy){need_list_=false;Channels::StorageRequest request{};request.kind=MessageKind::ListLogs;request.command.action=UsbActionKind::List;Channels::Result result{};if(call(TaskId::Storage,storage_.inbox(),request,result))apply(result.storage);}
 serviceUi(false,cdc_.service(ui_.cdcExchange(),ui_.frameBuffer(),true));
}
}
