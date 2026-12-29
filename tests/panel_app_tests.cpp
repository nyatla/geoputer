#include "support/ConsoleStub.h"
#include "support/CdcTransportStub.h"
#include <HardwareSerial.h>
#include "apps/usb/UsbApplication.h"
#include "apps/wifi/WifiApplication.h"
#include "task/storage/ScreenshotFile.h"
#include <cstring>
#include <stdexcept>
#include <cstdio>
#include <string>
using namespace geoputer;
namespace {
UiFrameBuffer frame;
UsbApplication* usb=nullptr;WifiApplication* wifi_app=nullptr;bool clock_known=true,clock_reception_available=true;
UsbCommand last_usb{};WifiActionKind last_wifi=WifiActionKind::None;
Settings wifi_startup_settings{};
bool fail_next_ui_update=false,fail_next_ui_get=false;
unsigned usb_storage_commands=0,wifi_storage_commands=0,clock_set_calls=0;
unsigned startup_phases=0;
CommandTransport::Session cdc_session = 0;
std::string cdc_input, cdc_output;
void (*cdc_wake)(void*) = nullptr;
void* cdc_wake_context = nullptr;
void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
template<class App,class Channels>void uiPeer(App& app,QueueHandle_t queue){
 if(queue!=app.ui_.inbox().handle_)return;
 typename Channels::UiRequest request{};app.ui_.inbox().receive(request);
 typename Channels::Returned reply{};Channels::reply(reply,TaskId::UI,request,OperationStatus::Ok);
 if(request.kind==MessageKind::UpdateUiContent&&fail_next_ui_update){fail_next_ui_update=false;reply.payload.result.status=OperationStatus::Unavailable;}
 else if(request.kind==MessageKind::GetUiContent&&fail_next_ui_get){fail_next_ui_get=false;reply.payload.result.status=OperationStatus::Unavailable;}
 else if(request.kind==MessageKind::GetUiContent)reply.payload.result.action=app.ui_.model_.action();
 else {
  startup_phases|=1u<<static_cast<unsigned>(request.data.clock.phase);
  app.ui_.model_.update(request.data,request.processed,request.result);
 }
 check(app.results_.send(reply),"one result slot available for the pending call");
}
void route(QueueHandle_t queue){
 if(usb){uiPeer<UsbApplication,UsbChannels>(*usb,queue);
  if(queue==usb->storage_.inbox().handle_){UsbChannels::StorageRequest request{};usb->storage_.inbox().receive(request);last_usb=request.command;++usb_storage_commands;
   UsbChannels::Returned reply{};UsbChannels::reply(reply,TaskId::Storage,request,OperationStatus::Ok);reply.payload.result.storage=usb->data_.storage;
   if(last_usb.action==UsbActionKind::List)reply.payload.result.storage.files.loading=true;
   if(last_usb.action==UsbActionKind::Start)reply.payload.result.storage.export_job.phase=ExportPhase::Running;
   ++reply.payload.result.storage.revision;check(usb->results_.send(reply),"USB command has one synchronous result");
  }
 }
 if(wifi_app){uiPeer<WifiApplication,WifiChannels>(*wifi_app,queue);
  if(queue==wifi_app->storage_.inbox().handle_){WifiChannels::StorageRequest request{};wifi_app->storage_.inbox().receive(request);last_wifi=request.command.action;++wifi_storage_commands;
   if(request.kind==MessageKind::InitializeStorage){
    check(request.command.startup_settings,"Wi-Fi Web startup receives the settings loaded for clock preparation");
    wifi_startup_settings=*request.command.startup_settings;
   } else if (request.kind==MessageKind::SaveScreenshot) {
    check(frame.screenshot.pending() && request.command.screenshot->pixels==frame.data,
          "Wi-Fi Storage receives the pinned frame directly");
    request.command.screenshot->result=ScreenshotResult::Saved;
   } else if (request.kind==MessageKind::ActivateStorage) {
    check(wifi_app->ui_.model_.data().clock.phase==StartupPhase::Complete,
          "Wi-Fi service activation follows the completed startup panel");
   }
   if(request.request_id){WifiChannels::Returned reply{};WifiChannels::reply(reply,TaskId::Storage,request,OperationStatus::Ok);reply.payload.result.storage=wifi_app->data_.storage;
    ++reply.payload.result.storage.revision;check(wifi_app->results_.send(reply),"Wi-Fi initialization has one synchronous result");}
  }
 }
}
template<class App>void initialize(App& app){check(app.events_.initialize()&&app.results_.initialize()&&app.ui_.initialize()&&app.storage_.initialize(),"mode-local queues");}
template<class App>void checkPanelCdc(App& app, const char* mode, const char* name, UiKey expected) {
  cdc_session = 1;
  cdc_input = "/sys.info\n";
  app.runOnce();
  check(cdc_output.empty() && !cdc_input.empty(),"App waits for the UI to render before reading CDC commands");
  auto& exchange = app.ui_.cdcExchange();
  exchange.markReady();
  check(cdc_wake != nullptr && cdc_wake_context == &app.cdc_,"App registers the shared transport wake handler");
  cdc_wake(cdc_wake_context);
  app.runOnce();
  check(cdc_output.find(mode) != std::string::npos && !app.cdc_.wake_pending_,
        "App serves shared sys.info through its normal App loop");
  cdc_output.clear();
  cdc_input = std::string("/key ") + name + "\n";
  app.runOnce();
  const auto key = exchange.takeKey();
  check(key.id && key.key == expected && cdc_output.empty(),"App routes CDC keys to UI and waits for its acknowledgement");
  app.ui_.model_.key(key.key);
  check(exchange.completeKey(key.id),"UI acknowledges the shared CDC request");
  app.runOnce();
  check(cdc_output == R"({"jsonrpc":"2.0","id":null,"result":{"ok":true}})" "\n",
        "App returns the shared JSON key response");
  cdc_output.clear();
  cdc_input = "/ss\n";
  app.runOnce();
  check(exchange.frame() == UiCdcExchange::Frame::Requested && cdc_output.empty(),"App requests its existing UI frame");
  check(exchange.grantFrame(true),"UI gives the current frame to the App");
  app.runOnce();
  check(exchange.frame() == UiCdcExchange::Frame::Idle && cdc_output.find("chunk_u16le;frame") != std::string::npos,
        "App sends its binary frame and returns the loan");
  cdc_output.clear();
  cdc_session = 0;
  cdc_wake = nullptr;
  cdc_wake_context = nullptr;
}
template<class App>void checkGpsClockActions(App& app){
 initialize(app);
 app.clock_.view_.required=true;
 app.data_.clock=app.clock_.view();
 check(app.publish(),"manual clock entry before mode start");
 auto& model=app.ui_.model_;
 model.key(UiKey::Right);
 const auto draft=model.clockEntry().editor().offset_hours;
 for(unsigned i=0;i<ClockEditor::GpsRow;++i)model.key(UiKey::Down);
 model.key(UiKey::Enter);
 app.ui_changed_=true;app.runClockOnce();
 check(model.clockEntry().acquisition()==ClockAcquireState::Waiting && !model.pending(),
       "one-shot acquisition starts through the mode's action channel");
 model.key(UiKey::Down);
 check(model.clockEntry().row()==ClockEditor::GpsRow,"only cancel is active while acquiring");
 model.key(UiKey::Back);
 app.ui_changed_=true;app.runClockOnce();
 check(model.clockEntry().acquisition()==ClockAcquireState::Idle && model.clockEntry().row()==ClockEditor::GpsRow &&
       model.clockEntry().editor().offset_hours==draft && !app.storage_started_,
       "cancel returns to the retained draft without starting normal mode");
}
}
namespace geoputer {
void CdcCommandTransport::setActivityHandler(void (*handler)(void*), void* context) {
 cdc_wake = handler;
 cdc_wake_context = context;
}
void CdcCommandTransport::startCommands() {}
bool CdcCommandTransport::inputPending() const { return !cdc_input.empty(); }
CommandTransport::Session CdcCommandTransport::session() { return cdc_session; }
CommandTransport::Session CdcCommandTransport::currentSession() const { return cdc_session; }
size_t CdcCommandTransport::read(Session id, uint8_t* bytes, size_t capacity) {
 if (!id || id != cdc_session) return 0;
 const auto count = std::min(capacity,cdc_input.size());
 std::memcpy(bytes,cdc_input.data(),count);
 cdc_input.erase(0,count);
 return count;
}
uint16_t CdcCommandTransport::maxWriteSize(Session id) { return id && id == cdc_session ? 64 : 0; }
size_t CdcCommandTransport::write(Session id, const uint8_t* bytes, size_t size) {
 if (!id || id != cdc_session) return 0;
 cdc_output.append(reinterpret_cast<const char*>(bytes),size);
 return size;
}
size_t CdcCommandTransport::writeBuffered(Session id, const uint8_t* bytes, size_t size) {
 return write(id,bytes,size);
}
void CdcCommandTransport::flush(Session) {}
void CdcCommandTransport::close(Session id) { if (id == cdc_session) cdc_session = 0; }

// This suite exercises App routing with already initialized peers. Clock/GPS
// acquisition is tested separately from these queue contracts.
void GpsTask::run(){}
bool ModeClockGate::begin(){
 settings_.language=UiLanguage::English;settings_.brightness=3;settings_.utc_offset_hours=-5;
 view_.required=!clock_known;view_.waiting_gps=true;view_.phase=StartupPhase::Clock;return true;
}
bool ModeClockGate::startReception(){if(!clock_reception_available)view_.waiting_gps=false;return clock_reception_available;}
bool ModeClockGate::ready() const{return clock_known;}
bool ModeClockGate::execute(const ModeClockAction& action){
 if(action.command==ModeClockCommand::AcquireGps){view_.acquisition=ClockAcquireState::Waiting;return true;}
 if(action.command==ModeClockCommand::CancelGps){view_.acquisition=ClockAcquireState::Idle;return true;}
 if(action.command!=ModeClockCommand::SetLocal)return false;
 ++clock_set_calls;return true;
}
bool ModeClockGate::poll(){return false;}
void UsbUiTask::run(){}void UsbStorageTask::run(){}void UsbStorageTask::sdBegin(){}void UsbStorageTask::sdEnd(){}
void WifiUiTask::run(){}void WifiStorageTask::run(){}void WifiStorageTask::sdBegin(){}void WifiStorageTask::sdEnd(){}
}
int main(){hostQueueHook=route;
 {
  UsbApplication app(frame,Serial1);usb=&app;checkGpsClockActions(app);usb=nullptr;
 }
 {
  WifiApplication app(frame,Serial1);wifi_app=&app;checkGpsClockActions(app);wifi_app=nullptr;
 }
 {
  clock_known=false;clock_reception_available=false;
  UsbApplication app(frame,Serial1);usb=&app;
  const auto operations=usb_storage_commands;
  check(app.beginClock(),"USB clock entry survives GPS task start failure");
  check(app.ui_.model_.data().clock.required&&!app.ui_.model_.clockEntry().waiting()&&usb_storage_commands==operations,
        "USB shows manual clock entry without mounting SD");
  usb=nullptr;
 }
 {
  WifiApplication app(frame,Serial1);wifi_app=&app;
  const auto operations=wifi_storage_commands;
  check(app.beginClock(),"Wi-Fi clock entry survives GPS task start failure");
  check(app.ui_.model_.data().clock.required&&!app.ui_.model_.clockEntry().waiting()&&wifi_storage_commands==operations,
        "Wi-Fi shows manual clock entry without starting its file service");
  wifi_app=nullptr;clock_known=true;clock_reception_available=true;
 }
 {
  UsbApplication app(frame,Serial1);usb=&app;
  startup_phases=0;
  const auto operations=usb_storage_commands;
  check(app.beginClock()&&usb_storage_commands==operations,"RTC restoration still leaves USB media inactive during clock preparation");
  app.runClockOnce();
  check(app.clockReady()&&app.beginMode()&&app.storage_started_,"USB media activates only at the mode transition");
  app.runOnce();
  check(startup_phases==31u && app.ui_.model_.data().clock.phase==StartupPhase::Running,
        "hardware and clock startup, checks, completion, and normal UI are published in sequence");
  check(app.ui_.model_.data().settings.language==UiLanguage::English &&
        app.ui_.model_.data().settings.brightness==80,"USB retains UI settings across Storage initialization");
  checkPanelCdc(app,R"("mode":"usb_storage")","down",UiKey::Down);
  usb=nullptr;
 }
 {
  WifiApplication app(frame,Serial1);wifi_app=&app;
  startup_phases=0;
  const auto operations=wifi_storage_commands;
  check(app.beginClock()&&wifi_storage_commands==operations,"RTC restoration still leaves Wi-Fi service inactive during clock preparation");
  app.runClockOnce();
  check(app.clockReady()&&app.beginMode()&&app.storage_started_,"Wi-Fi service activates only at the mode transition");
  app.runOnce();
  check(startup_phases==31u && app.ui_.model_.data().clock.phase==StartupPhase::Running,
        "hardware and clock startup, checks, completion, and normal UI are published in sequence");
  check(app.ui_.model_.data().settings.language==UiLanguage::English &&
        app.ui_.model_.data().settings.brightness==80 &&
        wifi_startup_settings.language==UiLanguage::English && wifi_startup_settings.utc_offset_hours==-5,
        "Wi-Fi UI and Web startup use the settings loaded for clock preparation");
  checkPanelCdc(app,R"("mode":"wifi_management")","right",UiKey::Right);
  wifi_app=nullptr;
 }
 {
  UsbApplication app(frame,Serial1);usb=&app;
  check(app.events_.initialize()&&app.results_.initialize()&&app.ui_.initialize(),"USB gate queues");
  app.data_.clock.required=true;app.data_.clock.waiting_gps=true;check(app.publish(),"USB clock page");
  clock_known=false;app.ui_changed_=true;app.runClockOnce();
  check(!app.storage_started_,"USB does not initialize or publish SD before clock acquisition");
  usb=nullptr;clock_known=true;
 }
 {
  WifiApplication app(frame,Serial1);wifi_app=&app;
  check(app.events_.initialize()&&app.results_.initialize()&&app.ui_.initialize(),"Wi-Fi gate queues");
  app.data_.clock.required=true;app.data_.clock.waiting_gps=true;check(app.publish(),"Wi-Fi clock page");
  clock_known=false;app.ui_changed_=true;app.runClockOnce();
  check(!app.storage_started_,"Wi-Fi does not start its file service before clock acquisition");
  wifi_app=nullptr;clock_known=true;
 }
 {
  UsbApplication app(frame,Serial1);usb=&app;initialize(app);UsbState state{};state.revision=1;state.usb.ready=true;app.apply(state);check(app.publish(),"initial USB UI snapshot");
  app.ui_.model_.key(UiKey::Enter);app.ui_changed_=true;app.runOnce();check(last_usb.action==UsbActionKind::Begin&&!app.ui_.model_.pending(),"USB action accepted and acknowledged");
  state.revision=3;state.usb.local=true;state.export_job.phase=ExportPhase::Selecting;
  UsbChannels::Event complete{};complete.source=TaskId::Storage;complete.storage=state;app.events_.send(complete);app.runOnce();
  check(last_usb.action==UsbActionKind::List&&app.ui_.model_.data().browse().loading,"acceptance triggers asynchronous list and loading state");
  complete.storage.revision=5;complete.storage.files.loading=false;complete.storage.files.count=1;complete.storage.files.revision=1;std::strcpy(complete.storage.files.names[0],"sample.gps.dat");app.events_.send(complete);app.runOnce();
  check(app.ui_.model_.usbPage()==UsbPage::Files&&!app.ui_.model_.data().browse().loading,"async list completion reaches the USB UI");
  app.ui_.model_.key(UiKey::Enter);app.ui_.model_.key(UiKey::Down);app.ui_.model_.key(UiKey::Enter);app.ui_changed_=true;app.runOnce();
  check(last_usb.action==UsbActionKind::Start&&last_usb.format==ExportFormat::Kml&&!std::strcmp(last_usb.name,"sample.gps.dat"),"USB App pins the selected filename and format");
  check(app.ui_.model_.usbPage()==UsbPage::Progress&&!app.ui_.model_.pending(),"recording-free USB progress uses only USB state");usb=nullptr;
 }
 {
  WifiApplication app(frame,Serial1);wifi_app=&app;initialize(app);WifiState state{};state.revision=1;state.wifi.phase=WifiPhase::Ready;std::strcpy(state.wifi.url,"http://192.168.4.1/");app.apply(state);check(app.publish(),"initial Wi-Fi UI snapshot");
  app.ui_.model_.key(UiKey::Recalculate);app.ui_.model_.key(UiKey::Right);app.ui_.model_.key(UiKey::Enter);app.ui_changed_=true;app.runOnce();
  check(last_wifi==WifiActionKind::Regenerate&&!app.ui_.model_.pending(),"Wi-Fi regeneration remains speculative and acknowledged");
  WifiChannels::Event event{};event.source=TaskId::Storage;event.storage=state;event.storage.revision=2;event.storage.wifi.clients=1;app.events_.send(event);app.runOnce();
  check(app.ui_.model_.wifiPage()==WifiPage::WebQr,"first client state is routed to Wi-Fi QR UI");
  app.ui_.model_.key(UiKey::Escape);app.ui_.model_.key(UiKey::Right);app.ui_.model_.key(UiKey::Enter);app.ui_changed_=true;app.runOnce();check(last_wifi==WifiActionKind::Exit,"exit goes only to Wi-Fi Storage");wifi_app=nullptr;
 }
 {
  UsbApplication app(frame,Serial1);usb=&app;initialize(app);UsbState state{};state.revision=1;state.usb.ready=true;app.apply(state);check(app.publish(),"USB retry initial state");
  const auto before=usb_storage_commands;app.ui_.model_.key(UiKey::Enter);app.ui_changed_=true;fail_next_ui_update=true;app.runOnce();
  check(app.ui_.model_.pending()&&app.ui_changed_&&usb_storage_commands==before+1,"USB retains an unacknowledged action without resending it");
  app.runOnce();check(!app.ui_.model_.pending()&&usb_storage_commands==before+1,"USB retries only the acknowledgement");usb=nullptr;
 }
 {
  WifiApplication app(frame,Serial1);wifi_app=&app;initialize(app);WifiState state{};state.revision=1;state.wifi.phase=WifiPhase::Ready;std::strcpy(state.wifi.url,"http://192.168.4.1/");app.apply(state);check(app.publish(),"Wi-Fi retry initial state");
  const auto before=wifi_storage_commands;app.ui_.model_.key(UiKey::Recalculate);app.ui_.model_.key(UiKey::Right);app.ui_.model_.key(UiKey::Enter);app.ui_changed_=true;fail_next_ui_update=true;app.runOnce();
  check(app.ui_.model_.pending()&&app.ui_changed_&&wifi_storage_commands==before+1,"Wi-Fi retains an unacknowledged action without resending it");
  app.runOnce();check(!app.ui_.model_.pending()&&wifi_storage_commands==before+1,"Wi-Fi retries only the acknowledgement");wifi_app=nullptr;
 }
 {
  UsbApplication app(frame,Serial1);usb=&app;initialize(app);UsbState state{};state.revision=1;state.usb.ready=true;app.apply(state);check(app.publish(),"USB get retry initial state");
  const auto before=usb_storage_commands;app.ui_.model_.key(UiKey::Enter);app.ui_changed_=true;fail_next_ui_get=true;app.runOnce();
  check(app.ui_.model_.pending()&&app.ui_changed_&&usb_storage_commands==before,"USB retries a failed UI action read");
  app.runOnce();check(!app.ui_.model_.pending()&&usb_storage_commands==before+1,"USB executes the recovered action once");usb=nullptr;
 }
 {
  WifiApplication app(frame,Serial1);wifi_app=&app;initialize(app);WifiState state{};state.revision=1;state.wifi.phase=WifiPhase::Ready;std::strcpy(state.wifi.url,"http://192.168.4.1/");app.apply(state);check(app.publish(),"Wi-Fi get retry initial state");
  const auto before=wifi_storage_commands;app.ui_.model_.key(UiKey::Recalculate);app.ui_.model_.key(UiKey::Right);app.ui_.model_.key(UiKey::Enter);app.ui_changed_=true;fail_next_ui_get=true;app.runOnce();
  check(app.ui_.model_.pending()&&app.ui_changed_&&wifi_storage_commands==before,"Wi-Fi retries a failed UI action read");
  app.runOnce();check(!app.ui_.model_.pending()&&wifi_storage_commands==before+1,"Wi-Fi executes the recovered action once");wifi_app=nullptr;
 }
 {
  clock_known=false;UsbApplication app(frame,Serial1);usb=&app;initialize(app);app.data_.clock.required=true;check(app.publish(),"USB manual clock page");
  for(unsigned i=0;i<4;++i)app.ui_.model_.key(UiKey::Down);
  app.ui_.model_.key(UiKey::Enter);
  const auto before=clock_set_calls;const auto storage_before=usb_storage_commands;app.ui_changed_=true;fail_next_ui_update=true;app.runClockOnce();
  check(app.ui_.model_.pending()&&clock_set_calls==before+1,"USB clock action remains pending after an acknowledgement failure");
  clock_known=true;check(app.beginMode(),"USB starts while the clock acknowledgement is pending");
  fail_next_ui_update=true;app.runOnce();
  check(app.ui_.model_.pending()&&app.ui_.model_.data().clock.phase==StartupPhase::Complete,"USB retains the completed boot screen during an acknowledgement retry");
  app.runOnce();
  check(!app.ui_.model_.pending()&&!app.ui_.model_.data().clock.required&&clock_set_calls==before+1&&usb_storage_commands==storage_before+1,"USB mode snapshot acknowledges the clock action and initializes storage only once");usb=nullptr;
 }
 {
  clock_known=false;WifiApplication app(frame,Serial1);wifi_app=&app;initialize(app);app.data_.clock.required=true;check(app.publish(),"Wi-Fi manual clock page");
  for(unsigned i=0;i<4;++i)app.ui_.model_.key(UiKey::Down);
  app.ui_.model_.key(UiKey::Enter);
  const auto before=clock_set_calls;const auto storage_before=wifi_storage_commands;app.ui_changed_=true;fail_next_ui_update=true;app.runClockOnce();
  check(app.ui_.model_.pending()&&clock_set_calls==before+1,"Wi-Fi clock action remains pending after an acknowledgement failure");
  clock_known=true;check(app.beginMode(),"Wi-Fi starts while the clock acknowledgement is pending");
  fail_next_ui_update=true;app.runOnce();
  check(app.ui_.model_.pending()&&app.ui_.model_.data().clock.phase==StartupPhase::Complete,"Wi-Fi retains the completed boot screen during an acknowledgement retry");
  app.runOnce();
  check(!app.ui_.model_.pending()&&!app.ui_.model_.data().clock.required&&clock_set_calls==before+1&&wifi_storage_commands==storage_before+2,"Wi-Fi mode snapshot acknowledges the clock action and initializes storage and service once each");wifi_app=nullptr;
 }
 {
  WifiApplication app(frame,Serial1);wifi_app=&app;initialize(app);
  WifiState state{};state.revision=1;state.card_state=CardState::NoCard;state.wifi.phase=WifiPhase::Ready;
  app.apply(state);
  const auto before=wifi_storage_commands;
  frame.screenshot.request();app.runOnce();
  check(frame.screenshot.takeResult()==ScreenshotResult::NoCard && wifi_storage_commands==before,
        "Wi-Fi screenshot without SD skips Storage");
  ++state.revision;state.card_state=CardState::Mounted;state.wifi.phase=WifiPhase::Receiving;app.apply(state);
  frame.screenshot.request();app.runOnce();
  check(frame.screenshot.takeResult()==ScreenshotResult::Busy && wifi_storage_commands==before,
        "Wi-Fi screenshot during transfer preserves the running upload");
  ++state.revision;state.wifi.phase=WifiPhase::Ready;app.apply(state);
  frame.screenshot.request();app.runOnce();
  check(frame.screenshot.takeResult()==ScreenshotResult::Saved && wifi_storage_commands==before+1,
        "Wi-Fi screenshot completes one Storage call and releases the frame");
  wifi_app=nullptr;
 }
 hostQueueHook=nullptr;std::puts("PASS: independent USB/Wi-Fi App dispatch, mode-local queues, asynchronous lists, export selection, QR state and speculative exit controls");
}
