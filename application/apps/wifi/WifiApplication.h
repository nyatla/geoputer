#pragma once
#include "WifiUiTask.h"
#include "WifiStorageTask.h"
#include "../common/PanelCdc.h"
#include "../common/ModeClockGate.h"
#include "../common/PanelActionReceipt.h"
namespace geoputer {
class WifiApplication {
public:
 WifiApplication(UiFrameBuffer& frame,HardwareSerial& gps_uart)
  : sync_(results_),ui_(events_,results_,frame),storage_(events_,results_),clock_(gps_uart){}
 bool beginClock();bool clockReady()const{return clock_.ready();}bool beginMode();void runClockOnce();void runOnce();
private:
 using Channels=WifiChannels;
 template<class Request>bool call(TaskId peer,Queue<Request,1>& destination,Request& request,typename Channels::Result& result){
  if(sync_.sendSync(peer,destination,request,pdMS_TO_TICKS(50))!=SyncSendResult::AwaitingResult)return false;
  for(;;){const auto status=sync_.receiveSyncResult(result,pdMS_TO_TICKS(50));if(status==SyncReceiveResult::Returned)return true;drain();vTaskDelay(1);}
 }
 void saveScreenshot();
 void drain();
 void handleEvent(const Channels::Event& event);
 void apply(const WifiState& state);
 bool publish(uint32_t processed=0,ActionResult result=ActionResult::None);
 void serviceUi(bool clock_only, TickType_t idle_wait=pdMS_TO_TICKS(50));
 ActionResult executeAction(const WifiAction& action, bool clock_only);
 Channels::Events events_;Channels::Results results_;Channels::Sync sync_;
 WifiUiTask ui_;WifiStorageTask storage_;WifiUiData data_{};
 PanelCdc<Channels::Event> cdc_{BootMode::WifiManagement,events_};
 ModeClockGate clock_;
 bool storage_started_=false;
 bool ui_changed_=false,dirty_=false;
 PanelActionReceipt action_receipt_{};
};
}
