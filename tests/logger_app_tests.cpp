// Exercise production App dispatch and logging against queued GPS/UI and a real LogWriter.
#include "GpsApplication.h"
#include "LogReplay.h"
#include "task/storage/dataset/DatasetReadMemory.h"
#include "support/ConsoleStub.h"
#include "support/CdcTransportStub.h"
#include "task/storage/log/LogFormat.h"
#include "task/storage/ScreenshotFile.h"
#include "task/ui/KeyBindings.h"
#include "task/ui/AlarmText.h"
#include "utils/SystemClock.h"
#include <Arduino.h>
#include <HardwareSerial.h>
#include <stdexcept>
#include <cstring>
#include <cstdio>
#include <vector>
#include <filesystem>
using namespace geoputer;
namespace {
UiFrameBuffer frame;
GpsApplication* app=nullptr;
std::vector<MessageKind> calls;
bool fail_open=false,hold_place_queries=false;
enum class CommitFixChange { None, Lost, Reacquired };
CommitFixChange commit_fix_change=CommitFixChange::None;
unsigned audio_starts=0,audio_stops=0;alarm::AudioCommand last_audio{};
AppNotification late_dataset{};bool deliver_dataset_on_ui_send=false;
StorageRequest last_read{};
ReadFileSlot map_backend_file;MapBuildJob map_backend(map_backend_file);map::CodeImageBuffer shared_map_pixels{};map::MapSession live_session(shared_map_pixels),log_session(shared_map_pixels);
bool reject_screen=false,reject_place_return=false,reject_dataset_return=false,reject_dataset_once=false;
bool reject_ui_update=false;
CommandTransport::Session cdc_session = 0;
std::string cdc_input, cdc_output;
CdcFileReply cdc_file_reply{};
AppNotification pending_cdc_chunk{};
std::string cdc_upload_body;
bool cdc_upload_committed = false;
uint32_t cdc_file_loan = 0;
bool cdc_stalled=false;
ActionResult last_ui_result=ActionResult::None;
unsigned ui_updates = 0;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
void route(QueueHandle_t queue) {
    ReturnMessage reply{};
    if(queue==app->gps_.inbox().handle_) {
        GpsRequest command{};app->gps_.inbox().receive(command);calls.push_back(command.kind);
        app->gps_.handle(command,reply);app->gps_.sendReturn(reply);return;
    }
    if(queue==app->ui_.inbox().handle_) {
        UiRequest command{};app->ui_.inbox().receive(command);
        if(deliver_dataset_on_ui_send) {
            deliver_dataset_on_ui_send=false;
            app->handleNotification(late_dataset);
        }
        prepareSyncReturn(reply,TaskId::UI,command,1);auto& result=reply.payload.result;
        if(command.kind==MessageKind::GetUiContent){result.content=app->ui_.model_.snapshot();result.status=OperationStatus::Ok;}
        else if(command.kind==MessageKind::UpdateUiContent) {
            ++ui_updates;
            last_ui_result=command.payload.update.action_result;
            result.status=reject_ui_update?OperationStatus::Unavailable:app->ui_.model_.updateContent(command.payload.update);
            reject_ui_update=false;
        }
        else if(command.kind==MessageKind::SetUiScreen) {
            result.status=reject_screen?OperationStatus::Unavailable:app->ui_.model_.setScreen(command.payload.screen);
            reject_screen=false;
        }
        else if(command.kind==MessageKind::ControlAudio) {
            if(command.payload.audio.play)++audio_starts;else ++audio_stops;
            last_audio=command.payload.audio;app->ui_.model_.setAudioPreview(command.payload.audio.preview);
            app->ui_.model_.setAudioActive(command.payload.audio.play);result.status=OperationStatus::Ok;
        }
        else if(command.kind==MessageKind::BeginRemoteDataset)
            result.status=app->ui_.model_.beginRemoteDataset(command.payload.dataset.request);
        else if(command.kind==MessageKind::BeginDatasetRead)result.status=app->ui_.model_.beginDatasetRead(command.payload.dataset.request,result.map_buffer);
        else if(command.kind==MessageKind::CommitDatasetRead)result.status=app->ui_.model_.commitDatasetRead(command.payload.dataset);
        else if(command.kind==MessageKind::DiscardDatasetRead) {
            if(reject_dataset_return){reject_dataset_return=false;result.status=OperationStatus::Unavailable;}
            else result.status=app->ui_.model_.discardDatasetRead(command.payload.dataset);
        }
        else if(command.kind==MessageKind::DatasetReadError)result.status=app->ui_.model_.datasetReadError(command.payload.dataset);
        else if(command.kind==MessageKind::UpdateDatasetProgress)result.status=app->ui_.model_.updateDatasetProgress(command.payload.dataset_progress);
        else if(command.kind==MessageKind::BeginPlaceSearch)result.status=app->ui_.model_.beginPlaceSearch(command.payload.place,result.map_buffer);
        else if(command.kind==MessageKind::CommitPlaceSearch) {
            result.status=app->ui_.model_.commitPlaceSearch(command.payload.place);
            if(commit_fix_change!=CommitFixChange::None && result.status==OperationStatus::Ok) {
                // Simulate GPS notifications drained after UI consumes the
                // loan but before App receives its synchronous return.
                auto lost=app->data_.gps;
                lost.fix.valid=false;lost.reception=GpsReception::NoFix;
                ++lost.revision;
                AppNotification gps{};gps.source=TaskId::GPS;gps.kind=MessageKind::GpsStatusChanged;
                gps.payload.gps=lost;app->handleNotification(gps);
                if(commit_fix_change==CommitFixChange::Reacquired) {
                    ++lost.revision;++lost.sample_seq;
                    lost.fix.valid=true;lost.reception=GpsReception::Fix;
                    gps.payload.gps=lost;app->handleNotification(gps);
                }
                commit_fix_change=CommitFixChange::None;
            }
        }
        else if(command.kind==MessageKind::DiscardPlaceSearch) {
            if(reject_place_return){reject_place_return=false;result.status=OperationStatus::Unavailable;}
            else result.status=app->ui_.model_.discardPlaceSearch(command.payload.place);
        }
        else if(command.kind==MessageKind::BeginMapFrame)result.status=app->ui_.model_.beginMapFrame(command.payload.map.request,result.map_buffer);
        else if(command.kind==MessageKind::DiscardMapFrame)result.status=app->ui_.model_.discardMapFrame(command.payload.map.request);
        else if(command.kind==MessageKind::CommitMapFrame)result.status=app->ui_.model_.commitMapFrame(command.payload.map);
        else throw std::runtime_error("unexpected UI request");
        check(app->results_.send(reply),"UI return queue full");return;
    }
    if(queue==app->storage_.inbox().handle_) {
        if(hold_place_queries)return;
        StorageRequest command{};app->storage_.inbox().receive(command);calls.push_back(command.kind);
        prepareSyncReturn(reply,TaskId::Storage,command,1);auto& result=reply.payload.result;
        if (command.kind == MessageKind::ReadCdcDetail) {
            const auto& detail = command.payload.cdc_detail;
            check(!cdc_file_loan && detail.session == cdc_session && detail.kind == CdcDetail::LogInfo &&
                  detail.input == "/geoputer/logs/record.gps.dat" && detail.version == 0x123abcd,
                  "App sends the CDC log path and file version to Storage");
            cdc_file_loan = command.request_id;
            cdc_file_reply = CdcFileReply{};
            cdc_file_reply.log_info = {1760000000000ULL,150,1};
            result.cdc_file = {&cdc_file_reply,CdcFileError::None};
            result.status = OperationStatus::Ok;
            check(app->results_.send(reply),"CDC detail Storage return");
            return;
        }
        if (command.kind == MessageKind::ReadCdcDataset) {
            check(!cdc_file_loan && command.payload.cdc_session == cdc_session,"geo.dataset borrows one Storage result");
            cdc_file_loan = command.request_id;
            new (&cdc_file_reply.dataset) CdcDatasetReply{};
            auto& dataset = cdc_file_reply.dataset;
            dataset.id.assign("test-map");
            dataset.revision = 19;
            std::strcpy(dataset.title,"Map");
            std::strcpy(dataset.wordbook,"ja");
            std::strcpy(dataset.available.ids[0].data(),"ja");
            dataset.available.count=1;
            result.cdc_file = {&cdc_file_reply,CdcFileError::None};
            result.status = OperationStatus::Ok;
            check(app->results_.send(reply),"CDC dataset Storage return");
            return;
        }
        if (command.kind == MessageKind::MutateCdcFile || command.kind == MessageKind::AbortCdcUpload) {
            if (command.kind == MessageKind::MutateCdcFile) {
                const auto& mutation = command.payload.cdc_mutation;
                check(!cdc_file_loan && mutation.session == cdc_session && mutation.change == DatasetFileChange::Move &&
                      mutation.path == "/geoputer/dataset/staging/source.bin" &&
                      mutation.target == "/geoputer/dataset/staging/dest.bin","App sends move paths to Storage");
            } else {
                check(cdc_file_loan && command.payload.cdc_upload_cancel.loan == cdc_file_loan &&
                      command.payload.cdc_upload_cancel.session == cdc_session && !cdc_upload_committed && cdc_upload_body.size() == CdcFileRange,
                      "App aborts the staged upload before returning its Storage loan");
                cdc_upload_body.clear();
            }
            result.cdc_file = {nullptr,CdcFileError::None};
            result.status = OperationStatus::Ok;
            check(app->results_.send(reply),"CDC mutation Storage return");
            return;
        }
        if (command.kind == MessageKind::BeginCdcUpload || command.kind == MessageKind::QueueCdcUpload || command.kind == MessageKind::WriteCdcUpload) {
            if (command.kind == MessageKind::BeginCdcUpload) {
                const auto upload = command.payload.cdc_upload;
                check(!cdc_file_loan && upload.session == cdc_session && upload.total == 4099 &&
                      upload.path == "/geoputer/dataset/staging/from-cdc.bin","App passes the upload destination and size");
                cdc_file_loan = command.request_id;
                cdc_upload_body.clear();
                cdc_upload_committed = false;
                cdc_file_reply = CdcFileReply{};
                result.cdc_file = {&cdc_file_reply,CdcFileError::None};
            } else {
                const auto piece = command.payload.cdc_upload_piece;
                check(cdc_file_loan && piece.loan == cdc_file_loan && piece.session == cdc_session && piece.size <= CdcFileRange,
                      "one SD write uses the borrowed upload buffer");
                cdc_upload_body.append(reinterpret_cast<const char*>(cdc_file_reply.data.bytes) + (piece.second ? CdcFileRange : 0),piece.size);
                if (command.kind == MessageKind::QueueCdcUpload) {
                    check(!piece.final && !pending_cdc_chunk.request_id,"at most one pending SD write");
                    pending_cdc_chunk.kind = MessageKind::CdcFileChunkReady;
                    pending_cdc_chunk.source = TaskId::Storage;
                    pending_cdc_chunk.request_id = command.request_id;
                    pending_cdc_chunk.payload.cdc_chunk = {0,CdcFileError::None};
                    return;
                }
                if (piece.final) {
                    check(cdc_upload_body.size() == 4099,"only a complete stream may commit");
                    cdc_upload_committed = true;
                }
                result.cdc_file = {nullptr,CdcFileError::None};
            }
            result.status = OperationStatus::Ok;
            check(app->results_.send(reply),"CDC upload Storage return");
            return;
        }
        if (command.kind == MessageKind::ReadCdcFile || command.kind == MessageKind::ContinueCdcFile ||
            command.kind == MessageKind::ReleaseCdcFile) {
            if (command.kind == MessageKind::ReadCdcFile) {
                check(!cdc_file_loan && !command.payload.cdc_file.list &&
                      command.payload.cdc_file.path == "/geoputer/logs/sample.gps.dat" &&
                      command.payload.cdc_file.offset == 0,
                      "App submits the CDC read to Storage");
                cdc_file_loan = command.request_id;
                cdc_file_reply = CdcFileReply{};
                const auto length = command.payload.cdc_file.length;
                check(length == 64 || length == CdcFileRange + 5,"CDC sends the requested range to Storage");
                cdc_file_reply.total = length == 64 ? 5 : length;
                cdc_file_reply.size = length == 64 ? 5 : CdcFileRange;
                cdc_file_reply.eof = true;
                std::memset(cdc_file_reply.data.bytes,'x',cdc_file_reply.size);
                std::memcpy(cdc_file_reply.data.bytes,"track",5);
                result.cdc_file = {&cdc_file_reply,CdcFileError::None};
            } else if (command.kind == MessageKind::ContinueCdcFile) {
                const auto refill = command.payload.cdc_refill;
                check(cdc_file_loan && command.request_id == cdc_file_loan && refill.session == cdc_session &&
                      refill.offset > 0 && refill.offset <= CdcFileBufferBytes - CdcFileRange,
                      "refill appends to untransmitted data in the same CDC loan");
                check(!pending_cdc_chunk.request_id,"only one CDC refill can be pending");
                std::memcpy(cdc_file_reply.data.bytes+refill.offset,"tail!",5);
                pending_cdc_chunk.kind = MessageKind::CdcFileChunkReady;
                pending_cdc_chunk.source = TaskId::Storage;
                pending_cdc_chunk.request_id = command.request_id;
                pending_cdc_chunk.payload.cdc_chunk = {5,CdcFileError::None};
                return;
            } else {
                check(cdc_file_loan && cdc_file_loan == command.payload.cdc_loan,
                      "App returns exactly the loan it received");
                cdc_file_loan = 0;
                result.cdc_file = {nullptr,CdcFileError::None};
            }
            result.status = OperationStatus::Ok;
            check(app->results_.send(reply),"CDC file Storage return");
            return;
        }
        if(command.kind==MessageKind::ActivateStorage) {
            result.status=OperationStatus::Ok;
            result.storage=app->data_.storage;
            ++result.storage.revision;
            check(app->results_.send(reply),"storage activation return");
            return;
        }
        if(command.kind==MessageKind::SaveScreenshot) {
            check(frame.screenshot.pending() && command.payload.screenshot->pixels==frame.data,
                  "GPS Storage receives the pinned frame directly");
            command.payload.screenshot->result=ScreenshotResult::Saved;
            result.status=OperationStatus::Ok;
            check(app->results_.send(reply),"screenshot completion return");
            return;
        }
        if(command.kind==MessageKind::SaveClockHint) {
            result.status=OperationStatus::Ok;
            result.storage=app->data_.storage;
            ++result.storage.revision;
            result.storage.clock_hint=command.payload.clock_hint;
            result.storage.clock_hint_valid=true;
            check(app->results_.send(reply),"saved clock hint return");
            return;
        }
        if(command.kind==MessageKind::CancelLogRead)return;
        if(command.kind==MessageKind::ReleaseLogBrowse)return; // One-way, like cancellation.
        if(command.kind==MessageKind::CloseMapSession) {
            auto& session=command.payload.map.session==map::SessionId::Log?log_session:live_session;
            if(session.belongs(command.payload.map))session.clear();
            result.status=OperationStatus::Ok;check(app->results_.send(reply),"close map session return");return;
        }
        if(command.kind==MessageKind::RequestMap || command.kind==MessageKind::CancelMap || command.kind==MessageKind::ReleaseMap) {
            const bool ok=command.kind==MessageKind::RequestMap?map_backend.start(command.payload.map,command.payload.map.session==map::SessionId::Log?log_session:live_session):map_backend.release(command.payload.map);
            result.status=ok?OperationStatus::Ok:OperationStatus::Unavailable;
            check(app->results_.send(reply),"map job return queue full");return;
        }
        if(command.kind==MessageKind::DatasetOperation || command.kind==MessageKind::ListLogs ||
           command.kind==MessageKind::ReadLogSummary || command.kind==MessageKind::ReadLogRecords || command.kind==MessageKind::ReadLogStatistics) {
            last_read=command;result.status=OperationStatus::Ok;
            if(command.kind==MessageKind::DatasetOperation && reject_dataset_once){reject_dataset_once=false;result.status=OperationStatus::Unavailable;}
            result.storage=app->data_.storage;++result.storage.revision;
            result.storage.busy=command.kind==MessageKind::DatasetOperation;
            check(app->results_.send(reply),"read request return queue full");return;
        }
        const auto& log=command.payload.log;auto& writer=app->storage_.gpsState().log_.writer();
        const auto error=command.kind==MessageKind::OpenLogSession ? (fail_open?LogError::Io:writer.open(log.session_id,log.created_utc_ms,log.utc_offset_hours)) :
            writer.requestFlush(log.session_id,log.sample_seq,command.kind==MessageKind::CloseLogSession);
        result.status=error==LogError::None?OperationStatus::Ok:OperationStatus::Unavailable;
        result.storage=app->data_.storage;++result.storage.revision;result.storage.log=writer.snapshot();result.storage.log_result=error;
        check(app->results_.send(reply),"storage return queue full");
    }
}
void operation(LogAction operation) {
    auto& ui=app->ui_.model_;ui.keyPressed(UiKey::GpsControl,host_tick);
    // Select the requested operation from the production default (Pause/Resume).
    if(operation==LogAction::Stop)ui.keyPressed(UiKey::Left,host_tick);
    ui.keyPressed(UiKey::Enter,host_tick);app->readUiContent();app->processLog();
    check(ui.snapshot().action.kind==ActionKind::None,"logging action was not acknowledged");
}
void sample(unsigned second) {
    char body[120];std::snprintf(body,sizeof(body),"GNRMC,0100%02u.000,A,3540.98460,N,14001.63164,E,2.0,140.0,251026,,,A",second);
    unsigned crc=0;for(const char* p=body;*p;++p)crc^=static_cast<unsigned char>(*p);
    char sentence[140];std::snprintf(sentence,sizeof(sentence),"$%s*%02X\r\n",body,crc);
    host_tick+=1000;for(const char* p=sentence;*p;++p)app->gps_.receiver_.feed(*p,host_tick);
    host_tick+=100;app->gps_.receiver_.poll(host_tick);app->gps_.notify();app->drainNotifications();app->publishUiContent();
}
}
namespace geoputer {
void CdcCommandTransport::setActivityHandler(void (*)(void*), void*) {}
void CdcCommandTransport::startCommands() {}
bool CdcCommandTransport::inputPending() const { return !cdc_input.empty(); }
CommandTransport::Session CdcCommandTransport::session() { return cdc_session; }
CommandTransport::Session CdcCommandTransport::currentSession() const { return cdc_session; }
size_t CdcCommandTransport::read(Session id, uint8_t* bytes, size_t capacity) {
    if (id != cdc_session) return 0;
    const auto count = std::min(capacity, cdc_input.size());
    std::memcpy(bytes, cdc_input.data(), count);
    cdc_input.erase(0, count);
    return count;
}
uint16_t CdcCommandTransport::maxWriteSize(Session id) { return id == cdc_session ? 64 : 0; }
size_t CdcCommandTransport::write(Session id, const uint8_t* bytes, size_t size) {
    if (cdc_stalled || id != cdc_session) return 0;
    cdc_output.append(reinterpret_cast<const char*>(bytes), size);
    return size;
}
size_t CdcCommandTransport::writeBuffered(Session id, const uint8_t* bytes, size_t size) { return write(id, bytes, size); }
void CdcCommandTransport::flush(Session) {}
void CdcCommandTransport::close(Session id) { if (id == cdc_session) cdc_session = 0; }

void GpsUiTask::run(){} void GpsStorageTask::run(){}
void GpsStorageTask::sdBegin(){} void GpsStorageTask::sdEnd(){} void GpsStorageTask::cacheState(RgCacheState,bool){}
LogError GpsStorageTask::tryAppendLog(const LogCommand& command,LogSnapshot& snapshot){const auto error=gpsState().log_.writer().append(command,taskTimeMs());snapshot=gpsState().log_.writer().snapshot();return error;}
// Unrelated App routes are peer boundaries in this test; reaching them is a failure.




bool GpsApplication::saveStartupSetting(const UiAction&){throw std::runtime_error("unexpected startup setting operation");}



}
int main(){
    char directory[]="/tmp/rgp-app-log-XXXXXX";check(mkdtemp(directory)!=nullptr,"temp directory");
    const std::string log_directory=std::string(directory)+"/logs";
    Serial1.opened=true;
    GpsApplication instance(frame,Serial1);app=&instance;check(&app->storage_.gpsState().selected_dataset_==&app->storage_.gpsState().place_lookup_.selected_,
        "Storage owns one session borrowed by lookup; App stores no second session");app->storage_.gpsState().log_.writer().directory_=LogDirectory(log_directory);
    check(app->results_.initialize() && app->notifications_.initialize() && app->gps_.initialize() && app->ui_.initialize() && app->storage_.initialize(),"queues");
    hostQueueHook=route;app->screen_=ScreenId::Boot;app->generation_=1;
    app->data_.storage.card_state=CardState::NoCard;
    frame.screenshot.request();app->saveScreenshot();
    check(frame.screenshot.takeResult()==ScreenshotResult::NoCard && calls.empty(),
          "GPS screenshot without media does not request Storage");
    app->data_.storage.card_state=CardState::Mounted;
    app->storage_started_=true;
    frame.screenshot.request();app->saveScreenshot();
    check(frame.screenshot.takeResult()==ScreenshotResult::Saved && calls.back()==MessageKind::SaveScreenshot,
          "GPS screenshot returns the shared frame after exactly one Storage call");
    calls.clear();
    app->storage_started_=false;
    app->data_.settings=defaultSettings();app->data_.settings.log_interval=0;
    app->gpsState().boot_stage_=AppBootStage::NeedClock;
    check(app->ui_.model_.setScreen({ScreenId::Boot,DisplayMode::View,1,app->data_,0,ActionResult::None})==OperationStatus::Ok,
          "startup Boot UI is ready");
    app->ui_.model_.keyPressed(UiKey::Escape,host_tick);app->readUiContent();
    check(app->data_.boot.maintenance && app->gpsState().boot_stage_==AppBootStage::NeedClock &&
          app->screen_==ScreenId::Boot,
          "early maintenance request is deferred without skipping the clock gate");
    app->data_.boot.maintenance=false;
    app->ui_.model_.action(ActionKind::SaveSettings);
    reject_ui_update=true;
    app->readUiContent();
    check(last_ui_result==ActionResult::Rejected && app->ui_changed_ &&
          app->ui_.model_.snapshot().action.kind==ActionKind::SaveSettings,
          "failed acknowledgement leaves the rejected action pending");
    app->readUiContent();
    check(last_ui_result==ActionResult::Rejected && app->ui_.model_.snapshot().action.kind==ActionKind::None,
          "retry acknowledges the original rejection");
    app->screen_=ScreenId::GpsLogger;app->generation_=2;
    app->data_.storage.card_state=CardState::Mounted;app->data_.storage.revision=1;
    app->ui_.model_.setScreen({app->screen_,DisplayMode::View,2,app->data_,0,ActionResult::None});
    check(!app->setScreen(ScreenId::LivePlace) && app->screen_==ScreenId::GpsLogger,
          "clock unknown blocks normal GPS screen transitions");
    app->gpsState().boot_stage_=AppBootStage::WaitClock;
    app->gpsState().boot_wait_started_at_=host_tick;
    app->data_.boot.clock_waiting=true;
    check(app->setScreen(ScreenId::Boot),"GPS startup starts on Boot before time is known");
    app->advanceClockStartup();
    check(app->screen_==ScreenId::Boot,"waiting for GPS does not open Settings immediately");
    app->ui_.model_.keyPressed(UiKey::Enter,host_tick);app->readUiContent();
    check(app->screen_==ScreenId::Settings && app->ui_.model_.snapshot().page==SettingsPage::Clock,
          "Enter opens time entry from Boot");
    app->ui_.model_.keyPressed(UiKey::Escape,host_tick);app->readUiContent();
    check(app->screen_==ScreenId::Boot,"Escape restarts GPS time wait on Boot");
    host_tick+=ClockAcquisitionTimeoutMs-1;
    app->advanceClockStartup();
    check(app->screen_==ScreenId::Boot,"Boot still waits before the deadline");
    ++host_tick;
    app->advanceClockStartup();
    check(app->screen_==ScreenId::Settings && app->ui_.model_.snapshot().page==SettingsPage::Clock,
          "deadline opens the time entry form");
    app->ui_.model_.keyPressed(UiKey::Escape,host_tick);app->readUiContent();
    check(app->screen_==ScreenId::Boot,"returning to Boot waits for the next GPS sample");
    setSystemClockMode(SystemClockMode::Manual);
    check(!synchronizeGpsClock(1789309921000ull),"manual mode ignores GPS time");
    uint64_t manual_utc=0;
    check(!systemClockUtcNow(manual_utc) &&
          setManualClockLocal({2026,11,26,10,45,38}) && systemClockUtcNow(manual_utc),
          "manual local minute establishes the shared clock without GPS");
    LocalDateTime manual_local{};
    check(localDateTime(manual_utc,9,manual_local) && manual_local.second==0 && manual_local.minute==45,
          "manual entry drops seconds before starting the clock");
    const uint64_t gps_candidate=1789309921456ull;
    check(setManualClockFromGps(gps_candidate) && systemClockUtcNow(manual_utc) &&
          manual_utc>=gps_candidate && manual_utc<gps_candidate+1000,
          "explicit GPS acquisition preserves subsecond UTC while remaining in manual mode");
    setSystemClockMode(SystemClockMode::Gps);
    calls.clear();
    check(synchronizeGpsClock(1789309921000ull),"system clock accepts UTC before logging");
    app->advanceClockStartup();
    check(app->screen_==ScreenId::Boot,"a valid clock continues startup without opening time entry");
    app->storage_started_=true;
    check(app->clockReady() && app->beginMode() &&
          app->screen_==ScreenId::Boot && app->gpsState().boot_stage_==AppBootStage::NeedSdDecision &&
          calls.size()==1 && calls.front()==MessageKind::ActivateStorage,
          "a valid clock returns to Boot and activates Storage before the SD checks");
    check(app->setScreen(ScreenId::GpsLogger),"open GPS controls for recording tests");
    calls.clear();
    operation(LogAction::Start);check(app->data_.recording.state==RecordingState::Starting && app->data_.storage.log.open,"Start opens session");
    check(calls.size()==2 && calls[0]==MessageKind::StartGpsReception && calls[1]==MessageKind::OpenLogSession,"GPS starts before session");
    sample(1);check(app->data_.recording.state==RecordingState::Recording && app->data_.storage.log.accepted==1,"next fixed sample records");
    const auto session=app->data_.storage.log.session_id;
    operation(LogAction::Pause);check(app->data_.recording.state==RecordingState::Paused && app->gps_.ready_ && calls.back()==MessageKind::FlushLog,"pause flushes but keeps GPS");
    check(app->storage_.gpsState().log_.writer().flush(host_tick),"flush pause");app->data_.storage.log=app->storage_.gpsState().log_.writer().snapshot();app->publishUiContent();
    check(app->data_.storage.log.name[0] && app->data_.storage.log.saved==1,"published name and saved count");
    sample(2);check(app->data_.storage.log.accepted==1,"paused samples are not logged");
    operation(LogAction::Resume);sample(3);check(app->data_.recording.state==RecordingState::Recording && app->data_.storage.log.accepted==2 && app->data_.storage.log.session_id==session,"resume same session");
    operation(LogAction::Stop);check(app->data_.recording.state==RecordingState::Stopped && app->data_.storage.log.closing && app->data_.gps.fix.valid,"stop closes asynchronously and preserves GPS fix");
    check(calls.back()==MessageKind::CloseLogSession && Serial1.sent.empty(),"log stop leaves GPS continuously receiving without standby TX");
    check(app->storage_.gpsState().log_.writer().flush(host_tick),"finish close");app->data_.storage.log=app->storage_.gpsState().log_.writer().snapshot();app->publishUiContent();
    // Stale notifications cannot replace the newer receiver snapshot.
    AppNotification old{};old.source=TaskId::GPS;old.kind=MessageKind::GpsSampleReady;old.payload.gps.revision=1;old.payload.gps.fix.valid=false;
    app->handleNotification(old);check(app->data_.gps.fix.valid,"late notification replaced current fix");
    operation(LogAction::Start);check(app->data_.recording.state==RecordingState::Starting && app->data_.gps.fix.valid,"restart keeps continuously received fix");
    sample(4);
    check(app->data_.recording.state==RecordingState::Recording && app->data_.storage.log.accepted==1 && app->data_.storage.log.session_id!=session,"restart uses fresh session and sequence");
    operation(LogAction::Stop);app->storage_.gpsState().log_.writer().flush(host_tick);app->data_.storage.log=app->storage_.gpsState().log_.writer().snapshot();app->publishUiContent();
    fail_open=true;operation(LogAction::Start);check(app->data_.recording.state==RecordingState::Stopped && !app->gpsState().recorder_.accepting(),"failed session start cannot enable recording");
    check(app->ui_.model_.resultNotice(),"failed session start reports an error dialog");
    app->ui_.model_.keyPressed(UiKey::ScreenOff,host_tick);app->readUiContent();
    check(app->ui_.model_.resultNotice() && app->mode_==DisplayMode::Background && host_cpu_mhz==80,
          "S sleeps with the result still pending");
    app->ui_.model_.keyPressed(UiKey::OpenMap,host_tick);app->readUiContent();
    check(app->ui_.model_.resultNotice() && app->mode_==DisplayMode::View && app->screen_==ScreenId::GpsLogger,
          "the first key wakes the same screen and the result");
    app->ui_.model_.keyPressed(UiKey::Other,host_tick);app->readUiContent();
    check(!app->ui_.model_.resultNotice() && app->mode_==DisplayMode::View && host_cpu_mhz==240,
          "the dismissal key does not change the display power policy");
    // Display sleep/wake never changes task, record or current screen state.
    app->ui_.model_.keyPressed(UiKey::ScreenOff,host_tick);app->readUiContent();check(app->mode_==DisplayMode::Background && host_cpu_mhz==80,"S sleep reduces CPU at maximum");
    app->ui_.model_.keyPressed(UiKey::OpenMap,host_tick);app->readUiContent();check(app->mode_==DisplayMode::View && app->screen_==ScreenId::GpsLogger && host_cpu_mhz==240,"wake restores CPU without shortcut execution");
    // Map tracking does not gate current-place searches. Feed real App dispatch
    // two completed name results while the boundary image's anchor stays fixed.
    hold_place_queries=true;
    app->screen_=ScreenId::Map;app->mode_=DisplayMode::View;app->data_.boot.maintenance=false;
    app->data_.settings.dataset=1;app->data_.storage.busy=false;
    app->data_.storage.card_state=CardState::Mounted;
    app->data_.dataset={PlaceState::Ready,1,1500,42,10000,10000};
    app->data_.gps.fix={35.68,140.02,1000,true};app->data_.gps.reception=GpsReception::Fix;
    app->data_.gps.sample_seq=500;app->data_.map.scale=1;app->gpsState().place_flow_.refresh();
    check(app->setScreen(ScreenId::Map),"enter map through the production generation transition");
    map::FrameInfo shown{};shown.width=240;shown.height=101;shown.region=17;shown.meters_per_pixel=9;
    shown.request.token=77;shown.request.screen_generation=app->generation_;
    shown.request.dataset_generation=app->data_.dataset.generation;shown.request.latitude=35.68;shown.request.longitude=140.02;
    check(app->ui_.model_.beginMapFrame(shown.request,shown.request.buffer)==OperationStatus::Ok,"map fixture begins");
    std::memset(shown.request.buffer.data,0,map::BoundaryBytes);
    check(app->ui_.model_.commitMapFrame(shown)==OperationStatus::Ok,"map fixture commits");
    auto lookup=[&](const char* name,bool hidden=false,PlaceState result=PlaceState::Ready) {
        app->requestPlace();StorageRequest query{};
        check(app->storage_.inbox().receive(query) && query.kind==MessageKind::SearchPlace,"map queues shared place lookup");
        AppNotification event{};event.source=TaskId::Storage;
        event.kind=result==PlaceState::Waiting?MessageKind::ReadFailed:MessageKind::ReadCompleted;
        auto& reply=event.payload.storage_completion;reply.request_id=query.request_id;reply.read_kind=StorageReadKind::Place;
        reply.snapshot=app->data_.storage;reply.snapshot.settings=app->data_.settings;++reply.snapshot.revision;
        auto& output=*placeResultMemory(query.payload.place_request);
        output={};output.request=query.payload.place_request;output.state=result;
        output.dataset=app->data_.dataset;output.region_code=42;std::strcpy(output.lines[0],name);
        reply.place_loan=output.request.buffer.id;
        if(hidden)app->mode_=DisplayMode::Background;
        app->handleNotification(event);
        check(app->gpsState().place_flow_.pending(),"notification handler must defer UI sync until the main loop");
        const auto fix_change=commit_fix_change;
        app->processPlace();app->publishUiContent();
        if(fix_change!=CommitFixChange::None) {
            const auto expected=fix_change==CommitFixChange::Lost?PlaceState::NoFix:PlaceState::Waiting;
            const auto& view=app->ui_.model_.data();
            check(commit_fix_change==CommitFixChange::None && !app->gpsState().place_request_.token &&
                  !app->ui_.model_.mapFrame().leased(),"a committed place loan is released after FIX changes");
            check(app->data_.place_state==expected && !app->data_.place_has_text &&
                  !app->data_.place_fix.valid && !app->data_.place_region && view.place_state==expected &&
                  !view.place[0][0] && !view.place[1][0] && !view.place_fix.valid && !view.place_region,
                  "FIX loss during the UI commit cannot restore an obsolete name, coordinates or region");
        } else if(hidden) {
            check(app->gpsState().place_flow_.waitMs(app->data_.gps.sample_seq,app->data_.gps.fix,10000,10000)==0,
                  "hidden completion must not suppress the lookup after wake");
            app->mode_=DisplayMode::View;app->publishUiContent();
        } else if(result==PlaceState::Waiting) {
            check(!app->gpsState().place_request_.token && app->data_.place_has_text && !std::strcmp(app->ui_.model_.data().place[0],"FIRST AREA") &&
                  app->gpsState().place_flow_.waitMs(app->data_.gps.sample_seq)==0,
                  "busy lookup returns its loan, preserves the visible place and permits the same sample to retry");
        } else check(!std::strcmp(app->ui_.model_.data().place[0],name),"map accepts current-place result without rebuilding image");
        check(app->ui_.model_.mapFrame().info().request.token==77 && app->ui_.model_.mapFrame().image().bytes()==6060,
              "place result changed the displayed boundary image");
    };
    lookup("FIRST AREA");
    app->data_.gps.fix.longitude+=0.00001;++app->data_.gps.sample_seq;app->requestPlace();
    StorageRequest no_query{};check(!app->storage_.inbox().receive(no_query),"same lattice cell sends no storage query");
    app->data_.gps.fix.longitude+=0.00006;++app->data_.gps.sample_seq;
    lookup("",false,PlaceState::Waiting);
    lookup("SECOND AREA");
    app->gpsState().map_request_.token=123;++app->data_.gps.sample_seq;app->data_.gps.fix.longitude+=0.0001;app->requestPlace();
    check(!app->storage_.inbox().receive(no_query),"map job ownership prevents a silently discarded search request");
    app->gpsState().map_request_={};app->mode_=DisplayMode::Background;app->requestPlace();
    check(!app->storage_.inbox().receive(no_query),"background mode does not start place IO");
    app->mode_=DisplayMode::View;lookup("HIDDEN",true);lookup("THIRD AREA");
    const auto original_gps=app->data_.gps;
    app->data_.gps.fix.longitude+=0.001;++app->data_.gps.sample_seq;
    commit_fix_change=CommitFixChange::Lost;lookup("LATE DURING FIX LOSS");
    app->requestPlace();
    check(!app->storage_.inbox().receive(no_query),"no new place lookup while FIX is absent");
    AppNotification recovered{};recovered.source=TaskId::GPS;recovered.kind=MessageKind::GpsSampleReady;
    recovered.payload.gps=app->data_.gps;
    ++recovered.payload.gps.revision;++recovered.payload.gps.sample_seq;
    recovered.payload.gps.fix.valid=true;recovered.payload.gps.reception=GpsReception::Fix;
    app->handleNotification(recovered);
    commit_fix_change=CommitFixChange::Reacquired;lookup("LATE AFTER FIX RECOVERY");
    lookup("FRESH AFTER FIX RECOVERY");
    // Subsequent recording tests resume using the real mock UART revision stream.
    app->data_.gps=original_gps;
    std::puts("PASS: in-flight place commit survives FIX loss and requires a fresh result after reacquisition");
    // UI lending may succeed while Storage's queue is full. Retain and return
    // the unsubmitted loan even if the first UI return itself is rejected.
    app->gpsState().place_flow_.refresh();StorageRequest blocker{};blocker.kind=MessageKind::GetStorageStatus;
    check(app->storage_.inbox().send(blocker),"fill Storage before place query");
    app->requestPlace();check(app->gpsState().place_request_.token && !app->gpsState().place_queued_ && !app->gpsState().place_flow_.pending(),"queue-full search must retain an unsubmitted loan");
    reject_place_return=true;app->processPlace();check(app->gpsState().place_request_.token && app->ui_.model_.mapFrame().leased(),"failed UI return keeps memory unavailable");
    app->processPlace();check(!app->gpsState().place_request_.token && !app->ui_.model_.mapFrame().leased(),"unsubmitted loan returns on retry");
    check(app->storage_.inbox().receive(blocker) && blocker.kind==MessageKind::GetStorageStatus,"failed search did not replace queued Storage work");
    // The writer may finish after both App and UI replaced their screen data.
    app->requestPlace();StorageRequest departing{};check(app->storage_.inbox().receive(departing),"place pending before screen switch");
    check(app->setScreen(ScreenId::Settings) && app->ui_.model_.mapFrame().leased(),"screen switch preserves place workspace");
    auto* old_result=placeResultMemory(departing.payload.place_request);
    old_result->request=departing.payload.place_request;old_result->state=PlaceState::Ready;old_result->dataset=app->data_.dataset;
    std::strcpy(old_result->lines[0],"LATE SCREEN NAME");
    AppNotification finished{};finished.source=TaskId::Storage;finished.kind=MessageKind::ReadCompleted;
    auto& completion=finished.payload.storage_completion;completion.request_id=departing.request_id;
    completion.read_kind=StorageReadKind::Place;completion.snapshot=app->data_.storage;completion.snapshot.settings=app->data_.settings;
    completion.place_loan=departing.payload.place_request.buffer.id;
    auto other_loan = finished;
    ++other_loan.payload.storage_completion.place_loan;
    app->handleNotification(other_loan);
    check(!app->gpsState().place_completion_ready_ && app->ui_.model_.mapFrame().leased(),
          "a place completion for the same request with a different loan ID cannot release the back image");
    app->handleNotification(finished);check(app->gpsState().place_flow_.pending(),"late notification only stages completion");
    reject_place_return=true;app->processPlace();check(app->gpsState().place_request_.token,"stale result return can be retried");
    app->processPlace();check(!app->gpsState().place_request_.token && !app->gpsState().place_flow_.pending() &&
        std::strcmp(app->ui_.model_.data().place[0],"LATE SCREEN NAME"),"old screen result is returned without publication");
    check(app->setScreen(ScreenId::Map),"restore map after place-lifetime scenarios");
    std::puts("PASS: shared current-place lookup on map, changed-cell dispatch, same-cell suppression and map-job exclusion");
    // Dataset text stays in the UI back loan, including a screen switch during a sync wait.
    hold_place_queries=false;app->data_.storage.busy=false;
    app->data_.recording={};app->data_.storage.log={};app->data_.storage.settings_state=SettingsState::Loaded;
    check(app->setScreen(ScreenId::Settings),"enter settings before catalog read");
    DatasetRequest catalog{};catalog.action=DatasetAction::Open;
    check(app->requestDataset(catalog) && !app->data_.hasDatasets() && app->ui_.model_.data().datasets().loading,"UI owns pending catalog, App holds control only");
    auto request=app->gpsState().dataset_borrow_;check(validDatasetMemory(request) && app->ui_.model_.mapFrame().leased(),"catalog borrows the fixed back image");
    auto makeCatalog=[&](const DatasetRequest& req,const char* id) {
        auto& view=*datasetResultMemory(req);view={};view.revision=req.token;view.count=1;view.rows[0].id.assign(id);
        AppNotification event{};event.source=TaskId::Storage;event.kind=MessageKind::ReadCompleted;
        auto& done=event.payload.storage_completion;done.read_kind=StorageReadKind::DatasetBrowser;
        done.snapshot=app->data_.storage;++done.snapshot.revision;done.snapshot.busy=false;
        done.dataset={req,DatasetError::None};return event;
    };
    late_dataset=makeCatalog(request,"test-delayed");deliver_dataset_on_ui_send=true;
    check(app->setScreen(ScreenId::Logs),"shortcut to logs during catalog write");
    check(app->gpsState().dataset_waiting_ && app->ui_.model_.mapFrame().leased(),"notification cannot return a loan from inside a sync wait");
    app->processDataset();
    check(!app->gpsState().dataset_waiting_ && !app->ui_.model_.mapFrame().leased() && app->data_.hasBrowse() && !app->data_.browse().names[0][0],"late catalog returns loan without replacing Logs");
    app->processBrowser();check(last_read.kind==MessageKind::ListLogs,"browser queues read");
    const auto log_request=last_read.payload.log_read;
    check(app->setScreen(ScreenId::Settings) && app->requestDataset(catalog),"catalog intent can wait for an old log read");
    LogReadReply late_log{};late_log.request=log_request;late_log.count=1;std::strcpy(late_log.data.list.names[0],"must-not-overwrite-dataset.gps.dat");
    app->completeBrowser(late_log);app->processDataset();
    check(app->gpsState().dataset_waiting_ && !app->data_.hasDatasets(),"App never stores catalog result");
    auto current=makeCatalog(app->gpsState().dataset_borrow_,"test-current");app->handleNotification(current);app->processDataset();
    check(!app->gpsState().dataset_waiting_ && app->ui_.model_.data().datasets().rows[0].id.view()=="test-current","current catalog publishes in UI");
    app->publishUiContent();
    check(app->ui_.model_.data().datasets().rows[0].id.view()=="test-current","general App updates cannot overwrite the UI-owned page");
    // Superseding read, failed return and resubmission preserve the old lease.
    app->data_.storage.busy=false;check(app->requestDataset(catalog),"first superseded read");request=app->gpsState().dataset_borrow_;
    catalog.id.assign("a02");check(app->requestDataset(catalog) && app->gpsState().dataset_borrow_.token==request.token,"new intent cannot revoke Storage loan");
    auto superseded=makeCatalog(request,"test-superseded");app->handleNotification(superseded);reject_dataset_return=true;app->processDataset();
    check(app->gpsState().dataset_borrow_.token==request.token,"failed return retains owner");app->processDataset();
    check(app->gpsState().dataset_borrow_.token && app->gpsState().dataset_borrow_.token!=request.token,"next read begins after old loan returns");
    current=makeCatalog(app->gpsState().dataset_borrow_,"test-latest");app->handleNotification(current);app->processDataset();
    check(app->ui_.model_.data().datasets().rows[0].id.view()=="test-latest","superseded result never publishes");
    reject_dataset_once=true;check(app->requestDataset(catalog) && app->gpsState().dataset_ready_,"rejected Storage submission schedules loan return");
    app->processDataset();check(app->gpsState().dataset_borrow_.token && app->gpsState().dataset_queued_,"rejected request retries after returning UI back");
    current=makeCatalog(app->gpsState().dataset_borrow_,"test-retried");app->handleNotification(current);app->processDataset();
    DatasetRequest verify{};verify.action=DatasetAction::VerifyIndex;verify.purpose=DatasetPurpose::Verify;verify.id.assign("a02");
    check(app->requestDataset(verify) && app->gpsState().dataset_applying_,"maintenance enters busy state without an App result payload");
    AppNotification progress_event{};progress_event.source=TaskId::Storage;progress_event.kind=MessageKind::DatasetProgress;
    progress_event.payload.index_progress.token=app->gpsState().dataset_waiting_;progress_event.payload.index_progress.percent=55;
    app->handleNotification(progress_event);app->processDataset();
    check(app->ui_.model_.data().datasets().progress.percent==55,"App forwards progress without copying display text");
    current=makeCatalog(app->gpsState().dataset_borrow_,"test-maintenance");app->handleNotification(current);app->processDataset();
    check(app->gpsState().dataset_check_needed_ && !app->gpsState().dataset_applying_ && !app->ui_.model_.data().datasets().applying,"maintenance completion schedules dataset check and releases UI loan");
    check(app->ui_.model_.resultNotice() && app->ui_.model_.resultTone()==ResultTone::Information,
          "completed verification reports information without keeping a second result message");
    app->ui_.model_.keyPressed(UiKey::Other,host_tick);
    app->gpsState().dataset_check_needed_=false;
    auto& dataset_ui=app->ui_.model_;
    dataset_ui.screen_resources_.settings.page=SettingsPage::DatasetChoice;
    DatasetRequest apply{};apply.action=DatasetAction::Apply;apply.id.assign("a02");
    std::strcpy(apply.language,"en");
    check(app->requestDataset(apply),"Apply starts a dataset mutation");
    current=makeCatalog(app->gpsState().dataset_borrow_,"a02");
    auto& saved=current.payload.storage_completion.snapshot;
    saved.selected_dataset=apply.id;saved.settings=app->data_.settings;
    saved.settings_state=SettingsState::Saved;saved.settings.dataset=1;
    std::strcpy(saved.settings.wordbook_language,"en");
    app->handleNotification(current);reject_ui_update=true;app->processDataset();
    check(app->gpsState().dataset_ready_ && dataset_ui.data().datasets().applying &&
          !dataset_ui.resultNotice(),"a rejected UI update retains the completed apply until it can publish the saved pair");
    app->processDataset();
    check(!app->gpsState().dataset_borrow_.token && dataset_ui.resultNotice() &&
          dataset_ui.snapshot().page==SettingsPage::DatasetChoice &&
          dataset_ui.data().storage.selected_dataset==apply.id &&
          !std::strcmp(dataset_ui.data().settings.wordbook_language,"en"),
          "Apply delivers the saved pair before its successful result and stays on the candidate");
    dataset_ui.keyPressed(UiKey::Other,host_tick);
    app->gpsState().dataset_check_needed_=false;
    // Scratch contention during initialization is retryable and keeps the selected dataset.
    const auto selected=app->data_.settings.dataset;app->gpsState().dataset_check_waiting_=123;
    AppNotification busy{};busy.source=TaskId::Storage;busy.kind=MessageKind::ReadCompleted;
    auto& blocked=busy.payload.storage_completion;blocked.read_kind=StorageReadKind::Dataset;blocked.request_id=123;
    blocked.snapshot=app->data_.storage;++blocked.snapshot.revision;new (&blocked.dataset_check) DatasetCheckResult{PlaceState::Waiting,{}};
    app->handleNotification(busy);
    check(!app->gpsState().dataset_check_waiting_ && app->gpsState().dataset_check_needed_ && app->data_.settings.dataset==selected,"initialization scratch contention retries without unselecting dataset");
    app->gpsState().dataset_check_needed_=false;
    std::puts("PASS: UI dataset loans, App control-only state, stale/superseded results, retryable returns and init scratch contention");
    // A CDC Apply uses the same Storage request but keeps the original screen and
    // returns the borrowed image instead of publishing a local dataset page.
    const bool boot_complete = app->data_.boot.complete;
    const bool mode_started = app->mode_started_;
    app->data_.boot.complete = app->mode_started_ = true;
    app->data_.storage.busy = false;
    app->processBrowser();
    check(app->setScreen(ScreenId::GpsLogger),"enter logger before remote Apply");
    const auto before_remote = app->generation_;
    app->ui_.cdcExchange().markReady();
    cdc_session=1;
    const auto deliverCdcChunk = [&] {
        if (!pending_cdc_chunk.request_id) return;
        const auto ready = pending_cdc_chunk;
        pending_cdc_chunk = {};
        app->handleNotification(ready);
    };
    const auto runCdc = [&] {
        for (unsigned i = 0; i < 16; ++i) {
            deliverCdcChunk();
            app->serviceCdc(host_tick);
            if (cdc_input.empty() && !app->cdc_commands_.sending()) return;
        }
        throw std::runtime_error("CDC request or response did not finish");
    };
    const auto sendCdc = [&](std::string_view command) {
        cdc_input = command;
        cdc_output.clear();
        runCdc();
    };
    const auto apply_line = R"({"jsonrpc":"2.0","id":7,"method":"dataset.apply","params":{"dataset":{"id":"a02","wordbook":"en"}}})" "\n";
    app->data_.storage.log.closing = true;
    app->publishUiContent();
    sendCdc(apply_line);
    check(cdc_output.find(R"("message":"Busy")") != std::string::npos &&
          !app->remoteDatasetActive() && !dataset_ui.mapFrame().leased(),"closing log rejects remote Apply without borrowing");
    auto& remote_recorder = app->gpsState().recorder_;
    check(remote_recorder.queue(LogAction::Start, 1, RecordingState::Stopped), "start recorder for remote Apply");
    remote_recorder.completeControl(app->data_.recording, true, app->data_.gps.sample_seq, host_tick);
    remote_recorder.accepted(app->data_.recording, host_tick);
    app->data_.storage.log.closing = false;
    app->data_.storage.log.open = true;
    app->publishUiContent();
    const auto action_before_cdc = dataset_ui.next_action_id_;
    sendCdc(apply_line);
    check(cdc_output.empty() && app->remoteDatasetActive() && dataset_ui.remoteDatasetActive(),
          "App accepts CDC Apply while recording and shows the remote overlay");
    check(action_before_cdc == dataset_ui.next_action_id_,
          "CDC Apply does not generate a UI action");
    dataset_ui.keyPressed(UiKey::OpenSettings,host_tick);
    check(dataset_ui.snapshot().action.kind==ActionKind::None,"local input cannot interrupt remote mutation");
    app->processDataset();
    request=app->gpsState().dataset_borrow_;
    check(request.remote && request.action==DatasetAction::Apply && validDatasetMemory(request) &&
          dataset_ui.mapFrame().leased(),"remote Apply borrows the existing back image");
    progress_event.payload.index_progress.token=request.token;
    progress_event.payload.index_progress.percent=43;
    app->handleNotification(progress_event);app->processDataset();
    check(dataset_ui.remoteDatasetProgress()==43 && !dataset_ui.data().hasDatasets(),
          "remote progress updates the overlay without opening dataset settings");
    current=makeCatalog(request,"a02");
    app->handleNotification(current);reject_dataset_return=true;app->processDataset();
    check(dataset_ui.remoteDatasetActive() && app->remoteDatasetActive(),"failed return retains the overlay and loan");
    app->processDataset();
    runCdc();
    check(cdc_output.find(R"("id":7,"result":{"ok":true})") != std::string::npos &&
          !app->remoteDatasetActive() && !dataset_ui.remoteDatasetActive() && !dataset_ui.mapFrame().leased() &&
          app->screen_==ScreenId::GpsLogger && app->generation_==before_remote && !dataset_ui.resultNotice(),
          "remote completion returns memory and preserves the original screen without a dismiss step");
    check(remote_recorder.accepting() && app->data_.recording.state == RecordingState::Recording &&
          app->data_.storage.log.open, "dataset Apply keeps the recording session active");
    app->gpsState().dataset_check_needed_=false;
    sendCdc(apply_line);
    app->processDataset();
    current=makeCatalog(app->gpsState().dataset_borrow_,"a02");
    cdc_session=2;
    sendCdc("/sys.info\n");
    check(cdc_output.find(R"("mode":"gps_logger")") != std::string::npos &&
          app->remoteDatasetActive(), "new CDC session serves queries while the accepted Apply finishes");
    cdc_output.clear();
    app->handleNotification(current);
    app->processDataset();
    runCdc();
    check(cdc_output.empty() && !app->remoteDatasetActive() && !dataset_ui.remoteDatasetActive(),
          "old Apply completes with no response leaking to the new CDC session");
    const auto file_line = R"({"jsonrpc":"2.0","id":8,"method":"fs.read","params":{"file":"/geoputer/logs/sample.gps.dat","offset":0,"length":64}})" "\n";
    sendCdc(file_line);
    check(!cdc_file_loan && cdc_output.find("track") != std::string::npos &&
          cdc_output.find(R"("bytes":5,"eof":true)") != std::string::npos,
          "CDC read during normal recording returns the loan after the entire response");
    const auto call_start = calls.size();
    const auto multi_file_line = R"({"jsonrpc":"2.0","id":8,"method":"fs.read","params":{"file":"/geoputer/logs/sample.gps.dat","offset":0,"length":4101}})" "\n";
    sendCdc(multi_file_line);
    const auto body = cdc_output.find('\n') + 1;
    check(!cdc_file_loan && cdc_output.compare(body,7,std::string("\0\x10" "track",7)) == 0 &&
          cdc_output.compare(body+CdcFileRange+2,9,std::string("\x05\0" "tail!\0\0",9)) == 0 &&
          cdc_output.find(R"("result":{"bytes":4101,"eof":true})") != std::string::npos,
          "one CDC request sends both Storage chunks before the final response");
    check(std::vector<MessageKind>(calls.begin()+call_start,calls.end()) ==
          std::vector<MessageKind>{MessageKind::ReadCdcFile,MessageKind::ContinueCdcFile,MessageKind::ReleaseCdcFile},
          "one read, one refill, and one release through the App");
    cdc_input = multi_file_line;
    while (!cdc_input.empty()) app->serviceCdc(host_tick);
    check(pending_cdc_chunk.request_id && cdc_file_loan && app->ui_.cdcExchange().transferActive(),
          "CDC has a refill in flight with the transfer dialog active");
    cdc_session = 0;
    app->serviceCdc(host_tick);
    check(cdc_file_loan && app->ui_.cdcExchange().transferActive(),
          "disconnect keeps the dialog while Storage owns the append region");
    auto stale_chunk = pending_cdc_chunk;
    --stale_chunk.request_id;
    app->handleNotification(stale_chunk);
    app->serviceCdc(host_tick);
    check(cdc_file_loan && app->ui_.cdcExchange().transferActive(),
          "a late refill for an earlier loan cannot release the current buffer");
    deliverCdcChunk();
    app->serviceCdc(host_tick);
    check(!cdc_file_loan && !app->ui_.cdcExchange().transferActive(),
          "refill completion returns the loan and closes the dialog after disconnect");
    cdc_session = 2;
    cdc_input = file_line;
    cdc_stalled = true;
    while (!cdc_input.empty()) app->serviceCdc(host_tick);
    check(cdc_file_loan && app->cdc_commands_.holdingFile(),"stalled CDC retains the borrowed bytes");
    auto& transfer_model = app->ui_.model_;
    transfer_model.setCdcTransferActive(app->ui_.cdcExchange().transferActive(),host_tick);
    check(transfer_model.cdcTransferActive() && transfer_model.sdAccessLit(),
          "a stalled transfer keeps the SD lamp lit");
    transfer_model.keyPressed(UiKey::OpenSettings,host_tick);
    check(!transfer_model.actionPending(),"the transfer dialog discards a screen-change key");
    AppNotification sd_update{};
    sd_update.source = TaskId::Storage;
    sd_update.kind = MessageKind::SdAccessChanged;
    sd_update.payload.sd = app->data_.storage.sd;
    ++sd_update.payload.sd.revision;
    sd_update.payload.sd.active = false;
    const auto updates_before = ui_updates;
    app->handleNotification(sd_update);
    app->runOnce();
    check(ui_updates == updates_before && app->ui_data_dirty_,
          "SD activity is retained without a synchronous UI update during the transfer");
    testCdcSourcePending = true;
    cdc_session = 0;
    app->serviceCdc(host_tick);
    check(cdc_file_loan && app->ui_.cdcExchange().transferActive(),
          "a disconnected USB session can still borrow the Storage buffer");
    testCdcSourcePending = false;
    app->serviceCdc(host_tick);
    check(!cdc_file_loan && !app->cdc_commands_.holdingFile() && !app->ui_.cdcExchange().transferActive(),
          "the buffer returns and the modal closes when USB has stopped using the source");
    transfer_model.setCdcTransferActive(false,host_tick);
    cdc_stalled = false;
    cdc_session = 3;
    app->drainNotifications();
    GpsApplication::wakeForCdc(app);
    GpsApplication::wakeForCdc(app);
    AppNotification cdc_event{}, extra_event{};
    check(app->notifications_.receive(cdc_event) && cdc_event.kind==MessageKind::CdcActivity &&
          !app->notifications_.receive(extra_event), "USB events coalesce while App has a pending wake-up");
    app->handleNotification(cdc_event);
    check(!app->cdc_wake_pending_.load(), "servicing a CDC event rearms the wake-up");

    app->ui_.cdcExchange().publishBattery({79,true,true});
    sendCdc(R"({"jsonrpc":"2.0","id":25,"method":"live.get","params":{"topics":["system"]}})" "\n");
    check(cdc_output.find(R"("battery":79,"charging":true)") != std::string::npos &&
          cdc_output.find(R"("mode":"gps_logger")") != std::string::npos,
          "CDC live.get snapshots App state with the UI battery reading");
    const auto referenceStart = calls.size();
    sendCdc(R"({"jsonrpc":"2.0","id":26,"method":"geo.dataset"})" "\n");
    check(cdc_output.find(R"("id":"test-map","rev":19,"wordbook":"ja","title":"Map","wordbooks":["ja"])") != std::string::npos &&
          !cdc_file_loan,
          "geo.dataset returns Metadata and releases the Storage loan");
    check(std::vector<MessageKind>(calls.begin()+referenceStart,calls.end()) ==
          std::vector<MessageKind>{MessageKind::ReadCdcDataset,MessageKind::ReleaseCdcFile},
          "geo.dataset performs exactly one request and one release");

    const auto detailStart = calls.size();
    sendCdc(R"({"jsonrpc":"2.0","id":27,"method":"log.info","params":{"file":"/geoputer/logs/record.gps.dat","version":"000000000123abcd"}})" "\n");
    check(cdc_output.find(R"("format":1,"records":150,"started":1760000000000)") != std::string::npos &&
          !cdc_file_loan,"log.info returns the borrowed result");
    check(std::vector<MessageKind>(calls.begin()+detailStart,calls.end()) ==
          std::vector<MessageKind>{MessageKind::ReadCdcDetail,MessageKind::ReleaseCdcFile},
          "log.info performs exactly one request and one release");

    const auto uploadStart = calls.size();
    cdc_output.clear();
    cdc_input = R"({"jsonrpc":"2.0","id":22,"method":"fs.write","params":{"path":"/geoputer/dataset/staging/from-cdc.bin","total":4099,"binary":{"mode":"single"}}})" "\n";
    for (unsigned i=0;i<10 && !app->cdc_commands_.receivingFile();++i) app->serviceCdc(host_tick);
    check(app->cdc_commands_.receivingFile() && cdc_file_loan && app->ui_.cdcExchange().transferActive() &&
          cdc_output.find(R"("params":{"ready":true})") != std::string::npos,"only a Storage loan starts CDC binary input");
    const std::string firstUpload(4096,'z');
    cdc_input = std::string("\0\x10",2) + firstUpload;
    while (!cdc_input.empty()) app->serviceCdc(host_tick);
    check(cdc_upload_body == firstUpload && !cdc_upload_committed,"the first 4 KiB is staged before the terminator");
    cdc_input = std::string("\x03\0" "end\0\0",7);
    app->serviceCdc(host_tick);
    check(cdc_input.empty() && pending_cdc_chunk.request_id && !cdc_upload_committed &&
          app->cdc_commands_.uploadBlocked(),"terminator waits for the pending page");
    runCdc();
    check(!cdc_file_loan && !app->ui_.cdcExchange().transferActive() &&
          cdc_upload_committed && cdc_upload_body == firstUpload+"end" &&
          cdc_output.find(R"("result":{"offset":4099,"complete":true})") != std::string::npos,
          "one CDC upload streams both parts and releases the loan");
    check(std::vector<MessageKind>(calls.begin()+uploadStart,calls.end()) ==
          std::vector<MessageKind>{MessageKind::BeginCdcUpload,MessageKind::QueueCdcUpload,
                                   MessageKind::WriteCdcUpload,MessageKind::ReleaseCdcFile},
          "CDC commits once after the zero-length terminator");
    sendCdc(R"({"jsonrpc":"2.0","id":28,"method":"fs.move","params":{"path":"/geoputer/dataset/staging/source.bin","to":"/geoputer/dataset/staging/dest.bin"}})" "\n");
    check(cdc_output.find(R"("id":28,"result":{"ok":true})") != std::string::npos,"CDC returns Storage move result");
    cdc_output.clear();
    cdc_input = R"({"jsonrpc":"2.0","id":29,"method":"fs.write","params":{"path":"/geoputer/dataset/staging/from-cdc.bin","total":4099,"binary":{"mode":"single","format":"chunk_u16le;file;cancel"}}})" "\n";
    for (unsigned i=0;i<10 && !app->cdc_commands_.receivingFile();++i) app->serviceCdc(host_tick);
    check(app->cdc_commands_.receivingFile() && cdc_file_loan,"cancellable upload starts");
    cdc_input = std::string("\0\x10",2) + firstUpload;
    while (!cdc_input.empty()) app->serviceCdc(host_tick);
    const auto cancelStart = calls.size();
    cdc_input = std::string("\xff\xff",2) + R"({"jsonrpc":"2.0","id":30,"method":"fs.cancel"})" "\n";
    runCdc();
    check(!cdc_file_loan && !app->ui_.cdcExchange().transferActive() && !cdc_upload_committed && cdc_upload_body.empty() &&
          cdc_output.find(R"("id":29,"error":{"code":-32010,"message":"cancelled")") != std::string::npos &&
          cdc_output.find(R"("id":30,"result":{"ok":true})") != std::string::npos,
          "upload cancellation discards staged bytes and returns to JSON");
    check(std::vector<MessageKind>(calls.begin()+cancelStart,calls.end()) ==
          std::vector<MessageKind>{MessageKind::AbortCdcUpload,MessageKind::ReleaseCdcFile},
          "CDC cancels before releasing without a final write");
    cdc_session=0;
    remote_recorder = {};
    app->data_.recording = {};
    app->data_.storage.log = {};
    app->gpsState().dataset_check_needed_=false;
    app->data_.boot.complete=boot_complete;app->mode_started_=mode_started;
    std::puts("PASS: remote dataset admission, progress, exclusive loan and screen restoration");
    // Preserve list names and selection through detail/point/back navigation.
    check(app->setScreen(ScreenId::Logs),"reopen browser after dataset use");
    auto& list=app->data_.editBrowse();list.loading=false;list.count=2;list.selected=1;++list.revision;
    std::strcpy(list.names[0],"20261025_120000_0.gps.dat");std::strcpy(list.names[1],"20261025_130000_0.gps.dat");
    UiAction open{};open.browse_action=BrowseAction::OpenFile;open.browse_index=1;open.browse_revision=list.revision;
    check(app->operateBrowser(open) && app->screen_==ScreenId::LogProperties,"open text directly with retained list");
    app->data_.editBrowse().summary.records=20;
    check(app->setScreen(ScreenId::Logs),"point and back navigation");
    check(app->data_.hasBrowse() && app->data_.browse().selected==1 && app->data_.browse().count==2 &&
          !std::strcmp(app->data_.browse().names[1],"20261025_130000_0.gps.dat"),"browser hierarchy retains list content and selection");
    std::puts("PASS: exclusive UI page payloads, delayed dataset/log responses and retained browser hierarchy");
    // Map work may still be owned by Storage when its display is left. App
    // releases its own union; late map results and cancellation must spare Logs.
    app->data_.storage.busy=false;app->data_.settings.dataset=1;app->gpsState().place_flow_.refresh();
    app->data_.gps.fix.valid=true;app->data_.gps.reception=GpsReception::Fix;
    check(app->setScreen(ScreenId::Map),"enter map resource group");
    app->processMap();check(map_backend.occupied() && app->gpsState().map_request_.token,"map job accepted by Storage peer");
    const auto old_map=map_backend.info();
    check(app->setScreen(ScreenId::Logs) && app->screenResources().hasLogs() && app->gpsState().map_cancel_,"Map -> Logs releases App map work and retains cancellation identity");
    auto& log_work=app->screenResources().logs();log_work.cache_count=1;log_work.records[0][0]=0x5a;
    app->completeMap(old_map);
    check(log_work.cache_count==1 && log_work.records[0][0]==0x5a,"late map completion overwrote log work");
    app->processMap();check(!map_backend.occupied() && !app->gpsState().map_request_.token && log_work.records[0][0]==0x5a,
          "off-screen cancellation must release Storage map job without reading App map union");
    // A record request can finish after the work union has become a map again.
    auto& point_view=app->data_.editBrowse();point_view.summary.session_id=81;point_view.summary.records=20;
    check(app->setScreen(ScreenId::LogProperties),"open properties resource group");
    app->processBrowser();check(last_read.kind==MessageKind::ReadLogSummary,"point entry first requests the file bounds");
    LogReadReply point_bounds{};point_bounds.request=last_read.payload.log_read;point_bounds.summary.session_id=81;point_bounds.summary.records=20;
    app->completeBrowser(point_bounds);
    UiAction enter_point{};enter_point.browse_action=BrowseAction::OpenPoint;check(app->operateBrowser(enter_point),"Enter opens point after properties");
    app->processBrowser();check(last_read.kind==MessageKind::ReadLogRecords,"record request accepted");
    const auto stale_records=last_read.payload.log_read;
    check(app->setScreen(ScreenId::Map) && app->screenResources().hasMap(),"Logs -> Map replaces log work");
    auto& map_work=app->screenResources().map();map_work.info.region=0xa5;map_work.retry_at=17;
    app->processMap();check(!app->gpsState().map_request_.token,"new map request must wait for the old read's terminal result");
    app->processBrowser(); // Send pending cancellation even without log work.
    LogReadReply stale{};stale.request=stale_records;stale.count=1;
    std::memset(stale.data.records,0xee,sizeof(stale.data.records));
    AppNotification log_done{};
    log_done.source=TaskId::Storage;log_done.kind=MessageKind::ReadCompleted;
    auto& result=log_done.payload.storage_completion;
    result.read_kind=StorageReadKind::LogBrowse;
    result.snapshot=app->data_.storage;result.logs=&stale;
    check(app->notifications_.send(log_done) && app->browse_waiting_==stale.request.token,
          "enqueueing the reader result does not release the outstanding request");
    app->drainNotifications();
    check(!app->browse_waiting_ && app->screenResources().hasMap() && map_work.info.region==0xa5 && map_work.retry_at==17,
          "late records must consume their token without touching the active map work");
    check(app->browse_release_generation_ && !app->browse_waiting_,"screen exit retains its release generation after late completion");
    hold_place_queries=true;StorageRequest blocking{};blocking.kind=MessageKind::GetStorageStatus;
    check(app->storage_.inbox().send(blocking),"fill queue before scope release");
    app->processBrowser();check(app->browse_release_generation_,"full queue retains release for retry without blocking");
    check(app->storage_.inbox().receive(blocking),"drain blocked queue");hold_place_queries=false;
    const auto calls_before_release=calls.size();app->processBrowser();
    check(!app->browse_release_generation_ && calls.size()==calls_before_release+1 && calls.back()==MessageKind::ReleaseLogBrowse,
          "finished browse is released without waiting for a synchronous return or log screen resources");
    // Failed screen acceptance leaves the original resources and display intact.
    reject_screen=true;const auto before_generation=app->generation_;
    check(!app->setScreen(ScreenId::Logs) && app->generation_==before_generation && app->screen_==ScreenId::Map &&
          app->screenResources().hasMap() && map_work.info.region==0xa5,"rejected screen transition released current resources");
    for(unsigned n=0;n<30;++n) {
        check(app->setScreen(ScreenId::Logs) && app->screenResources().hasLogs() && !app->screenResources().logs().cache_count,
              "fresh Logs work contains an old map or record cache");
        check(app->setScreen(ScreenId::Map) && app->screenResources().hasMap() && !app->screenResources().map().info.region,
              "fresh Map work contains the previous log cache");
    }
    std::puts("PASS: screen resource handoff, worker cancellation after leave, stale map/record results, rejected transition and repeated union reuse");

    // Exercise the complete log viewer using historical points far from live GPS.
    app->data_.dataset.state=PlaceState::Ready;app->data_.dataset.unit_inv_x=app->data_.dataset.unit_inv_y=10000;
    app->data_.settings.dataset=1;app->data_.storage.busy=false;
    app->data_.gps.fix={40.,145.,0,true};app->data_.gps.reception=GpsReception::Fix;
    check(app->setScreen(ScreenId::Logs),"viewer list");
    auto& browser=app->data_.editBrowse();browser.loading=false;browser.count=1;browser.point.valid=true;browser.point.latitude=80.;++browser.revision;
    std::strcpy(browser.names[0],"20261025_120000_0.gps.dat");
    open.browse_index=0;open.browse_revision=browser.revision;
    check(app->operateBrowser(open) && !app->data_.browse().point.valid,"new file must not expose the previous file's point");
    check(app->screen_==ScreenId::LogProperties,"file opens property-only screen");
    app->processBrowser();check(last_read.payload.log_read.kind==LogReadKind::Summary,"direct view first requests validated file bounds");
    LogReadReply opened{};opened.request=last_read.payload.log_read;opened.summary.session_id=91;opened.summary.records=25;
    app->completeBrowser(opened);
    auto& v=app->data_.editBrowse();check(v.replay_speed==config::LogReplayDefaultSpeed && !v.replay_reverse,"new file resets replay preferences");check(!v.loading && !app->screenResources().logs().need,"properties never trigger full scan or point reads");
    UiAction enter{};enter.browse_action=BrowseAction::Map;check(app->operateBrowser(enter) && v.map_mode,"2 opens historical map directly from properties");
    UiAction choose{};
    choose.browse_action=BrowseAction::Playback;
    check(app->operateBrowser(choose) && v.playing,"P starts map replay");
    app->processReplay();check(v.playing,"initial point loading must not abort replay");
    app->processBrowser();const auto historical_request=last_read.payload.log_read;
    LogReadReply points{};points.request=historical_request;points.count=10;
    for(unsigned n=0;n<10;++n) {
        GpsFix historical{35.68+n*.00001,140.02,0,true};historical.fields=GpsTime;historical.utc_epoch_ms=1789309921000ull+n*1000;
        check(encodeLogRecord(historical,points.data.records[n]),"historical record encoding");
    }
    app->completeBrowser(points);check(v.point_loaded && v.point.latitude==35.68 && v.index==0,"historical point loaded");
    hold_place_queries=true;app->requestPlace();StorageRequest historical_place{};
    check(app->storage_.inbox().receive(historical_place) && historical_place.kind==MessageKind::SearchPlace &&
          historical_place.payload.place_request.fix.latitude==v.point.latitude,"reverse geocode must use log coordinates");
    hold_place_queries=false;app->publishUiContent(); // Publish the loaded point as runOnce() does.
    AppNotification name{};name.kind=MessageKind::ReadCompleted;name.source=TaskId::Storage;
    auto& c=name.payload.storage_completion;c.read_kind=StorageReadKind::Place;c.request_id=historical_place.request_id;
    c.snapshot=app->data_.storage;
    auto& historical_result=*placeResultMemory(historical_place.payload.place_request);
    historical_result={};historical_result.request=historical_place.payload.place_request;
    historical_result.state=PlaceState::Ready;historical_result.dataset=app->data_.dataset;
    std::strcpy(historical_result.lines[0],"HISTORICAL REGION");c.place_loan=historical_result.request.buffer.id;
    app->handleNotification(name);app->processPlace();
    check(app->data_.place_has_text && app->data_.gps.fix.latitude==40.,"historical lookup leaves live GPS intact");
    app->data_.gps.fix.valid=false;app->data_.gps.reception=GpsReception::NoFix;
    app->publishUiContent();app->processMap();
    check(app->gpsState().map_request_.token && app->gpsState().map_request_.latitude==v.point.latitude,"historical map uses saved coordinates without live GPS fix");
    MapSourceResult source(shared_map_pixels);source.info.request=map_backend.info().request;
    check(map::planViewport(v.point.latitude,v.point.longitude,10000,10000,96*1024,source.plan)==map::Error::None,"historical viewport");
    source.info.width=240;source.info.height=101;source.info.meters_per_pixel=source.plan.meters_per_pixel;
    source.reserve(source.view().count);std::fill_n(source.pixels,source.view().count,11u);
    map_backend.loaded(std::move(source));while(!map_backend.complete())map_backend.step();app->completeMap(map_backend.info());
    for(unsigned n=0;n<20 && app->gpsState().map_request_.token;++n)app->processMap();
    check(!app->gpsState().map_request_.token && app->ui_.model_.mapFrame().image().bytes(),"historical map reaches UI atomically");
    const auto anchor=app->screenResources().map().anchor;
    host_tick+=999;app->processReplay();check(v.index==0,"replay waits a full second");
    host_tick+=1;app->processReplay();check(v.index==1 && v.playing,"replay advances one point from cache");
    app->requestPlace();check(!app->gpsState().place_flow_.pending() && app->data_.place_fix.latitude==v.point.latitude,"same cell reuses shared place lookup");
    app->processMap();check(!app->gpsState().map_request_.token && app->screenResources().map().anchor.request.token==anchor.request.token,
          "nearby historical point moves cursor without rebuilding map");
    app->publishUiContent();check(app->ui_.model_.mapCursor().valid && std::abs(app->ui_.model_.mapCursor().y)>.01,"log cursor follows historical point");
    app->publishUiContent();
    auto& ui=app->ui_.model_;
    ui.keyPressed(UiKey::Up,host_tick);app->readUiContent();
    check(v.playing && v.index==1 && v.replay_speed==3 && replay::intervalMs(v)==500,"PLAY Up accelerates without moving or pausing");
    ui.keyPressed(UiKey::Down,host_tick);app->readUiContent();
    check(v.playing && v.index==1 && v.replay_speed==2,"PLAY Down decelerates without moving");
    UiAction rate{};rate.browse_action=BrowseAction::ReplayFaster;
    for(unsigned i=0;i<10;++i)check(app->operateBrowser(rate),"rate increase handled");
    check(v.replay_speed==replay::SpeedCount-1 && replay::intervalMs(v)==250,"rate clamps at four-times");
    rate.browse_action=BrowseAction::ReplaySlower;
    for(unsigned i=0;i<10;++i)check(app->operateBrowser(rate),"rate decrease handled");
    check(!v.replay_speed && replay::intervalMs(v)==4000,"rate clamps at quarter-times");
    rate.browse_action=BrowseAction::ReplayFaster;
    check(app->operateBrowser(rate) && app->operateBrowser(rate),"restore default pace");
    // Control messages do not replace an already accepted record request.
    v.loading=true;const auto pending_read=app->screenResources().logs().request;
    check(app->operateBrowser(rate) && v.loading && v.index==1 &&
        !std::memcmp(&pending_read,&app->screenResources().logs().request,sizeof(pending_read)),"rate adjustment preserves in-flight read");
    host_tick+=1000;app->processReplay();check(v.index==1 && v.playing && app->screenResources().logs().next_at==host_tick+500,"loading retains the new hold interval without catch-up");
    v.loading=false;rate.browse_action=BrowseAction::ReplaySlower;check(app->operateBrowser(rate),"restore normal interval after loading");
    app->publishUiContent();ui.keyPressed(UiKey::Left,host_tick);app->readUiContent();
    check(v.replay_reverse && v.playing && v.index==1,"PLAY Left selects reverse without navigating");
    host_tick+=999;app->processReplay();check(v.index==1,"reverse holds the point for the chosen interval");
    ++host_tick;app->processReplay();check(v.index==0 && v.playing,"reverse advances to previous cached point");
    host_tick+=1000;app->processReplay();check(v.index==0 && !v.playing,"reverse pauses at the first point without underflow");
    check(!app->operateBrowser(rate),"rate-only request is rejected after pause");
    app->publishUiContent();ui.keyPressed(UiKey::Playback,host_tick);app->readUiContent();
    ui.keyPressed(UiKey::Right,host_tick);app->readUiContent();
    check(v.playing && !v.replay_reverse && v.index==0,"PLAY Right selects forward at first point");
    host_tick+=1000;app->processReplay();check(v.index==1 && v.playing,"forward resumes from current point");
    const auto local_generation=app->generation_;
    app->publishUiContent();ui.keyPressed(UiKey::OpenLivePlace,host_tick);app->readUiContent();
    check(!v.map_mode && !v.playing && v.index==1 && app->generation_==local_generation,"1 directly selects text, pauses and preserves point/generation");
    ui.keyPressed(UiKey::Tab,host_tick);app->readUiContent();
    check(v.map_mode && !v.playing && v.index==1 && app->generation_==local_generation,"Tab directly selects historical map without reentering screen");
    ui.keyPressed(UiKey::Playback,host_tick);app->readUiContent();
    ui.keyPressed(UiKey::OpenMap,host_tick);app->readUiContent();
    check(v.map_mode && v.playing && app->generation_==local_generation,"current view shortcut keeps replay and generation");
    ui.keyPressed(UiKey::OpenLivePlace,host_tick);app->readUiContent();
    check(!v.map_mode && !v.playing && v.index==1,"switching away from PLAY retains selected point");
    ui.keyPressed(UiKey::Down,host_tick);app->readUiContent();check(v.target==11 && v.loading,"down skips ten points");
    app->processBrowser();points.request=last_read.payload.log_read;points.count=10;
    for(unsigned n=0;n<10;++n) {
        GpsFix f{35.69+n*.00001,140.03,0,true};check(encodeLogRecord(f,points.data.records[n]),"second page encoding");
    }
    app->completeBrowser(points);check(v.index==11 && !v.loading,"page read fulfills current skip target");
    check(app->data_.place_has_text && app->data_.place_state==PlaceState::Waiting &&
          app->data_.place_fix.latitude!=v.point.latitude,"new-cell read keeps the completed label and its old coordinates while lookup waits");
    app->publishUiContent();
    check(!std::strcmp(ui.data().place[0],"HISTORICAL REGION"),"UI snapshot never publishes a blank label between log points");
    hold_place_queries=true;app->requestPlace();StorageRequest stale_name{};
    check(app->storage_.inbox().receive(stale_name),"historical name pending");hold_place_queries=false;
    UiAction move{};move.browse_action=BrowseAction::Point;move.browse_index=12;check(app->operateBrowser(move),"move during lookup");
    c.request_id=stale_name.request_id;
    auto& stale_result=*placeResultMemory(stale_name.payload.place_request);
    stale_result={};stale_result.request=stale_name.payload.place_request;
    stale_result.state=PlaceState::Ready;stale_result.dataset=app->data_.dataset;
    std::strcpy(stale_result.lines[0],"STALE POINT NAME");c.place_loan=stale_result.request.buffer.id;
    app->handleNotification(name);app->processPlace();
    check(!app->gpsState().place_flow_.pending() && app->data_.place_has_text,
          "late point result is rejected while the last completed label remains visible");
    app->publishUiContent();
    check(!std::strcmp(ui.data().place[0],"HISTORICAL REGION"),"discarding a stale lookup does not blank the UI label");
    hold_place_queries=true;app->requestPlace();StorageRequest current_name{};
    check(app->storage_.inbox().receive(current_name) && current_name.kind==MessageKind::SearchPlace,"retry names for the current point");
    hold_place_queries=false;app->publishUiContent();
    check(!std::strcmp(ui.data().place[0],"HISTORICAL REGION") && ui.data().place_state==PlaceState::Searching,
          "in-flight lookup retains completed labels in UI");
    auto& current_result=*placeResultMemory(current_name.payload.place_request);
    current_result={};current_result.request=current_name.payload.place_request;
    current_result.state=PlaceState::Ready;current_result.dataset=app->data_.dataset;current_result.region_code=22;
    std::strcpy(current_result.lines[0],"CURRENT REGION");std::strcpy(current_result.lines[1],"CURRENT DISTRICT");
    c.request_id=current_name.request_id;c.snapshot=app->data_.storage;c.place_loan=current_result.request.buffer.id;
    app->handleNotification(name);app->processPlace();
    check(app->data_.place_has_text &&
          app->data_.place_fix.latitude==v.point.latitude && app->data_.place_region==22,"accepted completion replaces both label rows and their coordinate/region together");
    check(!std::strcmp(ui.data().place[0],"CURRENT REGION") && !std::strcmp(ui.data().place[1],"CURRENT DISTRICT"),
          "UI commits the new labels without publishing the rejected or blank label");
    move.browse_index=11;check(app->operateBrowser(move),"restore point for return test");
    choose.browse_action=BrowseAction::Map;
    check(app->operateBrowser(choose) && v.index==11 && !v.loading && !v.playing,"2 retains the selected point without an intermediate screen");
    app->publishUiContent();ui.keyPressed(mapPhysicalKey('-',false),host_tick);app->readUiContent();
    check(app->data_.map.scale==2 && v.index==11,"minus changes historical map scale without navigating");
    ui.keyPressed(mapPhysicalKey('+',false),host_tick);app->readUiContent();
    check(app->data_.map.scale==1 && v.index==11,"plus restores historical map scale without navigating");
    ui.keyPressed(mapPhysicalKey('p',false),host_tick);app->readUiContent();check(v.playing,"P resumes");
    ui.keyPressed(UiKey::GpsControl,host_tick);app->readUiContent();check(!v.playing && ui.confirming(),"GPS modal pauses historical playback");
    ui.keyPressed(UiKey::Escape,host_tick);ui.keyPressed(mapPhysicalKey('p',false),host_tick);app->readUiContent();
    ui.keyPressed(UiKey::ScreenOff,host_tick);app->readUiContent();check(app->mode_==DisplayMode::Background && !v.playing,"screen off pauses replay");
    ui.keyPressed(UiKey::Other,host_tick);app->readUiContent();
    v.point_loaded=true;v.loading=false;v.point.valid=true;v.index=v.target=24;v.playing=true;
    app->data_.map.error=map::Error::None;app->data_.map.busy=false;app->data_.place_state=PlaceState::Ready;
    app->screenResources().logs().next_at=host_tick;app->processReplay();check(!v.playing && v.index==24,"EOF pauses without wrapping");
    // Reverse traversal crosses the ten-record cache boundary through normal IO.
    v.replay_reverse=true;v.index=v.target=10;v.playing=true;
    const auto scheduled_replay=host_tick;
    app->screenResources().logs().next_at=scheduled_replay;
    for(unsigned sample=0;sample<3;++sample) {
        app->gpsState().place_request_.token=200+sample;
        app->gpsState().place_request_.alarm_sample=true;
        app->gpsState().place_request_.include_name=false;
        host_tick+=60;
        app->processReplay();
        check(app->screenResources().logs().next_at==scheduled_replay && v.target==10,
              "even repeated live region loans leave the overdue replay deadline intact");
    }
    app->gpsState().place_request_={};app->processReplay();
    check(v.target==9 && v.loading && v.playing && app->screenResources().logs().need,"reverse crosses cache boundary without skipping points");
    app->processBrowser();check(last_read.payload.log_read.start==0 && last_read.payload.log_read.count==10,"reverse uses the previous aligned record batch");
    points.request=last_read.payload.log_read;points.count=10;
    for(unsigned n=0;n<10;++n) {GpsFix fix{35.68+n*.00001,140.02,0,true};check(encodeLogRecord(fix,points.data.records[n]),"reverse batch fixture");}
    app->completeBrowser(points);check(v.index==9 && !v.loading && v.playing,"reverse IO publishes the requested point and retains play");
    const auto previous_point=v.point;
    const auto notice_revision=app->data_.result_notice_revision;
    LogReadReply bad_point{};
    app->browse_waiting_=8000;
    bad_point.request.token=app->browse_waiting_;
    bad_point.request.screen_generation=app->generation_;
    bad_point.request.kind=LogReadKind::Records;
    bad_point.request.start=v.target;bad_point.request.count=1;bad_point.error=LogReadError::Corrupt;
    app->completeBrowser(bad_point);
    check(!v.playing && v.error==LogReadError::Corrupt && app->data_.result_notice_revision==notice_revision,
          "bad record pauses replay for a map error message without a second result dialog");
    v.point=previous_point;
    app->data_.settings.dataset=0;v.error=LogReadError::None;app->publishUiContent();ui.keyPressed(UiKey::OpenLivePlace,host_tick);app->readUiContent();
    check(!v.map_mode,"text remains available without dataset");
    ui.keyPressed(UiKey::OpenMap,host_tick);app->readUiContent();check(!v.map_mode,"2 map rejected without dataset");
    v.error=LogReadError::None;v.loading=false;
    UiAction stats_action{};stats_action.browse_action=BrowseAction::Statistics;
    app->publishUiContent();ui.keyPressed(UiKey::Tab,host_tick);app->readUiContent();
    check(app->screen_==ScreenId::LogStatistics,"Tab skips unavailable map and selects log statistics instead of live GPS");
    app->processBrowser();check(last_read.kind==MessageKind::ReadLogStatistics && app->browse_waiting_,"statistics accepted without waiting for complete file scan");
    const auto stats_request=last_read.payload.log_read;
    AppNotification progress{};progress.source=TaskId::Storage;progress.kind=MessageKind::LogStatisticsProgress;
    progress.payload.log_progress={stats_request.token,stats_request.screen_generation,8,25,200};app->handleNotification(progress);
    check(v.statistics.processed==8 && v.loading,"statistics progress reaches the screen through App");
    LogReadReply stats_done{};stats_done.request=stats_request;stats_done.summary=v.summary;
    stats_done.data.statistics.processed=25;stats_done.data.statistics.distance_m=12.5;
    app->completeBrowser(stats_done);check(v.statistics_ready && !v.loading && v.statistics.distance_m==12.5,"complete statistics held as one cached result");
    app->publishUiContent();ui.keyPressed(UiKey::Tab,host_tick);app->readUiContent();
    check(app->screen_==ScreenId::LogPoint && !v.map_mode && v.index==9 && v.point_loaded,"1 returns from statistics to retained text point");
    app->data_.settings.dataset=1;app->publishUiContent();ui.keyPressed(UiKey::OpenMap,host_tick);app->readUiContent();
    check(app->screen_==ScreenId::LogPoint && v.map_mode && v.index==9,"2 returns to historical map with retained point");
    check(app->operateBrowser(stats_action) && !app->screenResources().logs().need && v.statistics_ready,"reentry uses cached statistics without SD scan");
    stats_action.browse_action=BrowseAction::Recalculate;check(app->operateBrowser(stats_action) && !v.statistics_ready && v.loading,"R explicitly requests fresh statistics");
    app->processBrowser();const auto cancelled_stats=last_read.payload.log_read;
    check(app->setScreen(ScreenId::Map) && app->browse_cancel_,"leaving statistics retains cancellation outside screen union");
    LogReadReply late_stats{};late_stats.request=cancelled_stats;late_stats.data.statistics.processed=0xffffffff;
    app->completeBrowser(late_stats);check(!app->browse_waiting_ && !app->data_.hasBrowse(),"late statistics cannot overwrite a different screen resource");
    // Restore historical display for the independent recording regression below.
    check(app->setScreen(ScreenId::LogPoint),"restore point after stale result test");
    auto& restored=app->data_.editBrowse();restored.point.valid=true;restored.point.latitude=35.68;restored.index=11;restored.loading=false;
    // Live reception/recording remains independent of the currently displayed historical point.
    fail_open=false;const auto displayed_latitude=v.point.latitude;const auto displayed_index=v.index;
    operation(LogAction::Start);sample(5);
    check(app->data_.recording.state==RecordingState::Recording && app->data_.storage.log.accepted==1 &&
          v.index==displayed_index && v.point.latitude==displayed_latitude,"live recording replaced a historical point or stopped during viewing");
    operation(LogAction::Stop);check(app->storage_.gpsState().log_.writer().flush(host_tick),"finish log recorded while viewing");
    app->data_.storage.log=app->storage_.gpsState().log_.writer().snapshot();
    std::puts("PASS: log viewer modes, historical map and names, cursor tracking, skips, cache boundaries, replay timing, end/error/modal/screen-off pause and dataset constraints");
    // Direct entry also terminates cleanly for empty or invalid files.
    check(app->setScreen(ScreenId::Logs),"return to the retained file list");
    auto& final_list=app->data_.editBrowse();final_list.loading=false;final_list.count=1;final_list.total_files=1;
    std::strcpy(final_list.names[0],"20261025_120000_0.gps.dat");++final_list.revision;
    open.browse_index=0;open.browse_revision=final_list.revision;
    check(app->operateBrowser(open) && app->screen_==ScreenId::LogProperties,"empty-file direct entry");
    app->processBrowser();LogReadReply empty{};empty.request=last_read.payload.log_read;empty.summary.session_id=91;
    app->completeBrowser(empty);
    check(!app->data_.browse().loading && !app->data_.browse().point_loaded && !app->screenResources().logs().need,"empty summary must not schedule a record read or wait forever");
    app->publishUiContent();ui.keyPressed(UiKey::Escape,host_tick);app->readUiContent();
    check(app->screen_==ScreenId::Logs && !std::strcmp(app->data_.browse().names[0],"20261025_120000_0.gps.dat"),"Esc returns to the retained full filename");
    open.browse_revision=app->data_.browse().revision;
    check(app->operateBrowser(open),"invalid-file direct entry");app->processBrowser();
    LogReadReply invalid{};invalid.request=last_read.payload.log_read;invalid.error=LogReadError::Header;
    app->completeBrowser(invalid);
    check(!app->data_.browse().loading && app->data_.browse().error==LogReadError::Header && !app->screenResources().logs().need,"invalid headers retain a visible error without entering an action menu");
    std::puts("PASS: direct text entry, automatic initial batch, empty/header-error completion and Esc-to-list");
    // A fresh App exercises live alerts while a historical point is displayed
    // and the display is dark. No test substitutes the App scheduling logic.
    Serial1=HardwareSerial{1}; // Simulate the next boot.
    Serial1.opened=true;
    static GpsApplication alarm_instance(frame,Serial1);app=&alarm_instance;
    check(app->results_.initialize() && app->notifications_.initialize() && app->ui_.initialize() && app->gps_.initialize() && app->storage_.initialize(),"alarm App queues");
    app->screen_=ScreenId::LogPoint;app->generation_=1;app->mode_started_=app->storage_started_=true;
    app->data_.settings=defaultSettings();app->data_.settings.dataset=1;
    app->data_.settings.power_level=power::Level::Maximum;
    app->setDisplayMode(DisplayMode::Background);
    check(host_cpu_mhz==power::ScreenOffCpuMhz,"alarm scenario starts with reduced screen-off CPU");
    app->data_.dataset={PlaceState::Ready,1,1500,1,10000,10000};app->data_.storage.card_state=CardState::Mounted;
    app->data_.gps.fix={35.68,140.02,0,true};app->data_.gps.reception=GpsReception::Fix;app->data_.gps.sample_seq=100;
    auto& alert=app->data_.settings.alert;alert.enabled=true;alert.volume=3;
    auto& history=app->data_.editBrowse();history.summary.records=20;history.point_loaded=true;history.point={80.,12.,0,true};
    app->gpsState().place_flow_.sent(1,{1,1,history.point});
    app->gpsState().place_flow_.completed(1,1,1);
    app->data_.place_has_text = true;
    std::strcpy(app->ui_.model_.data_.place[0],"HISTORY LABEL");
    auto& alarm_ui=app->ui_.model_;alarm_ui.setScreen({app->screen_,DisplayMode::Background,1,app->data_,0,ActionResult::None});
    auto alarmSample=[&](uint32_t region,unsigned agreeing,PlaceState result_state=PlaceState::Ready,bool lose_fix=false) {
        hold_place_queries=true;app->processAlarm();app->requestPlace();StorageRequest query{};
        check(app->storage_.inbox().receive(query) && query.kind==MessageKind::SearchPlace && query.payload.place_request.alarm_sample &&
              !query.payload.place_request.include_name && validPlaceMemory(query.payload.place_request) &&
              query.payload.place_request.fix.latitude==app->data_.gps.fix.latitude && alarm_ui.mapFrame().leased(),
              "background alarm borrows UI workspace for a region-only query at the actual GPS fix");
        hold_place_queries=false;
        auto& result=*placeResultMemory(query.payload.place_request);
        result={};result.request=query.payload.place_request;
        result.state=result_state;result.dataset=app->data_.dataset;result.alarm.center=region;
        result.alarm.valid_points=9;result.alarm.agreeing=agreeing;
        AppNotification completed{};completed.source=TaskId::Storage;
        completed.kind=result_state==PlaceState::Waiting?MessageKind::ReadFailed:MessageKind::ReadCompleted;
        auto& body=completed.payload.storage_completion;body.request_id=query.request_id;body.snapshot=app->data_.storage;
        body.snapshot.revision=app->data_.storage.revision+1;body.read_kind=StorageReadKind::Place;body.place_loan=result.request.buffer.id;
        app->handleNotification(completed);check(app->gpsState().place_completion_ready_,"alarm async result is staged without a display search token");
        if(lose_fix)app->data_.gps.fix.valid=false;
        app->processPlace();app->processAlarm();
        check(!app->gpsState().place_request_.token && !alarm_ui.mapFrame().leased() &&
              app->data_.place_has_text && !std::strcmp(app->ui_.model_.data().place[0],"HISTORY LABEL"),"alarm releases the UI loan without replacing replay labels");
    };
    alarmSample(1,9);check(!audio_starts,"first live position establishes quiet alarm baseline");
    ++app->data_.gps.sample_seq;alarmSample(2,6);check(!audio_starts,"standard waits for seven adjacent-cell votes");
    ++app->data_.gps.sample_seq;alarmSample(2,7);check(audio_starts==1 && app->gpsState().alarm_audio_owned_,"standard crossing starts audio on the qualifying sample in dark-screen mode");
    alarm_ui.keyPressed(UiKey::OpenMap,host_tick);app->readUiContent();
    check(app->gpsState().alarm_audio_owned_ && audio_stops==0 && app->mode_==DisplayMode::View && app->screen_==ScreenId::LogPoint && host_cpu_mhz==240,"first key wakes and restores CPU while the pattern finishes");
    ++app->data_.gps.sample_seq;alarmSample(1,1);check(audio_starts==1,"weak return does not meet the region threshold");
    ++app->data_.gps.sample_seq;alarmSample(3,7);check(audio_starts==1,"a crossing during playback does not restart the pattern");
    host_tick+=alarm::SoundSession::cycleMs(alert.tone)+power::AudioPreparationBudgetMs+1;app->processAlarm();
    check(!app->gpsState().alarm_audio_owned_ && audio_stops==1,"the current pattern ends on its own");
    ++app->data_.gps.sample_seq;alarmSample(3,9);check(audio_starts==1,"no pending alert plays after the current pattern");
    ++app->data_.gps.sample_seq;alarmSample(4,7);check(audio_starts==2,"a new crossing after playback starts a new alert");
    app->data_.storage.card_state=CardState::NoCard;app->processAlarm();check(!app->gpsState().alarm_audio_owned_ && audio_stops==2,"SD unavailable stops sounding alarm");
    app->data_.storage.card_state=CardState::Mounted;
    ++app->data_.dataset.generation;
    ++app->data_.gps.sample_seq;
    alarm_ui.updateContent({DisplayMode::View,app->generation_,app->data_,0,ActionResult::None});
    alarmSample(42,9);check(audio_starts==2 && alert.enabled,"dataset change keeps settings and uses its first point as a quiet baseline");
    ++app->data_.gps.sample_seq;alarmSample(0,0,PlaceState::Waiting);
    check(!app->gpsState().alarm_sample_seq_,"busy alarm lookup releases the sample for retry");
    alarmSample(43,9,PlaceState::Ready,true);
    check(!app->data_.gps.fix.valid && audio_starts==2,"FIX loss before applying the completion prevents a stale alarm");

    app->data_.gps.fix.valid=true;
    check(app->setScreen(ScreenId::LivePlace),"open live screen for one shared region request");
    hold_place_queries=true;
    for(unsigned i=0;i<2;++i) {
        ++app->data_.gps.sample_seq;app->data_.gps.fix.longitude+=0.001;
        app->processAlarm();app->requestPlace();StorageRequest query{};
        check(app->storage_.inbox().receive(query) && validPlaceMemory(query.payload.place_request) &&
              query.payload.place_request.include_name && query.payload.place_request.alarm_sample && query.payload.place_request.neighborhood,
              "one request includes the UI name and neighborhood observation for the live fix");
        auto& output=*placeResultMemory(query.payload.place_request);
        output={};output.request=query.payload.place_request;output.state=PlaceState::Ready;
        output.dataset=app->data_.dataset;output.region_code=43+i;output.alarm={43+i,9,9};
        if(i==0) {
            AppNotification region{};region.source=TaskId::Storage;region.kind=MessageKind::AlarmRegionReady;
            new (&region.payload.alarm_region) alarm::Observation(output.alarm);
            region.request_id=query.request_id+1;app->handleNotification(region);
            check(!app->gpsState().place_alarm_seen_ && !app->gpsState().alarm_play_pending_,"unrelated regional progress is ignored");
            region.request_id=query.request_id;app->handleNotification(region);
            check(audio_starts==2 && app->gpsState().alarm_play_pending_ && !app->gpsState().place_completion_ready_,
                  "early region notification stages audio without nesting a synchronous call");
            app->processAlarm();
            check(audio_starts==3 && alarm_ui.mapFrame().leased() && !app->gpsState().place_completion_ready_,
                  "early sound runs before the Wordbook completion while Storage keeps the UI loan");
        }
        std::strcpy(output.lines[0],"LIVE DISTRICT");
        AppNotification done{};done.source=TaskId::Storage;done.kind=MessageKind::ReadCompleted;
        auto& reply=done.payload.storage_completion;
        reply.request_id=query.request_id;reply.read_kind=StorageReadKind::Place;
        reply.snapshot=app->data_.storage;++reply.snapshot.revision;reply.place_loan=output.request.buffer.id;
        app->handleNotification(done);app->processPlace();app->processAlarm();app->requestPlace();
        check(!app->storage_.inbox().receive(query) && !alarm_ui.mapFrame().leased() &&
              app->data_.place_has_text && !std::strcmp(app->ui_.model_.data().place[0],"LIVE DISTRICT"),"live completion updates the label and sends no second Storage request");
    }
    hold_place_queries=false;
    check(audio_starts==3,"combined live results also feed the alarm engine");
    app->data_.storage.card_state=CardState::NoCard;alert.enabled=false;app->processAlarm();
    app->data_.settings.power_level=power::Level::None; // The first audition covers unmanaged audio.
    check(app->playAlarm(alert,true),"audition works while notifications are OFF");
    host_tick+=alarm::SoundSession::cycleMs(alert.tone)+1;app->processAlarm();
    check(!app->gpsState().alarm_audio_owned_,"audition ends after one pattern");
    app->data_.settings.power_level=power::Level::Normal;
    check(app->playAlarm(alert,true),"managed audition accepted");
    host_tick+=alarm::SoundSession::cycleMs(alert.tone)+1;app->processAlarm();
    check(app->gpsState().alarm_audio_owned_,"App preserves managed one-shot during bounded preparation budget");
    host_tick+=power::AudioPreparationBudgetMs;app->processAlarm();
    check(!app->gpsState().alarm_audio_owned_,"managed audition watchdog ends after pattern and preparation budget");
    check(app->setScreen(ScreenId::Settings),"enter settings for tone-switch collaboration");
    for(unsigned i=0;i<settingsRootIndex(SettingsRootItem::Alarm);++i)alarm_ui.keyPressed(UiKey::Down,host_tick);
    alarm_ui.keyPressed(UiKey::Enter,host_tick);for(unsigned i=0;i<AlarmSoundRow;++i)alarm_ui.keyPressed(UiKey::Down,host_tick);
    alarm_ui.keyPressed(UiKey::Right,host_tick);const auto before_preview=audio_starts;app->readUiContent();
    check(audio_starts==before_preview+1 && last_audio.preview && last_audio.tone==alarm::Tone::Rising && last_audio.volume==3,
          "UI candidate goes through App to audio once, even with notifications OFF");
    check(app->data_.settings.alert.tone==alarm::Tone::Double && alarm_ui.editDirty(),"preview does not persist tone");
    alarm_ui.keyPressed(UiKey::Right,host_tick);app->readUiContent();
    check(last_audio.tone==alarm::Tone::Falling && alarm_ui.snapshot().action.kind==ActionKind::None,"next tone replaces active preview and is acknowledged");
    alarm_ui.keyPressed(UiKey::Escape,host_tick);alarm_ui.keyPressed(UiKey::Down,host_tick);
    const auto before_volume_preview=audio_starts;
    alarm_ui.keyPressed(UiKey::Right,host_tick);app->readUiContent();
    check(audio_starts==before_volume_preview+1 && last_audio.preview &&
          last_audio.tone==alarm::Tone::Double && last_audio.volume==4 &&
          app->data_.settings.alert.volume==3 && alarm_ui.editDirty(),
          "volume switches audition the selected tone at the candidate level");
    alarm_ui.keyPressed(UiKey::Right,host_tick);app->readUiContent();
    check(audio_starts==before_volume_preview+2 && last_audio.volume==0,
          "volume audition wraps from the highest to the lowest level");
    alarm_ui.keyPressed(UiKey::Escape,host_tick);
    check(!alarm_ui.editing() && app->data_.settings.alert.volume==3,
          "cancelling a volume audition leaves the saved level");
    app->stopAlarm();
    std::puts("PASS: production App alarms use live GPS on dark replay screen, wake without interruption, one pattern, SD failure and audition");
    setSystemClockMode(SystemClockMode::Manual);
    app->screen_=ScreenId::Settings;app->data_.settings.clock_mode=SystemClockMode::Manual;
    app->clock_acquire_pending_=app->clock_acquire_ready_=true;
    app->clock_acquire_started_ms_=host_tick;
    app->clock_sample_at_ms_=host_tick;app->clock_sample_utc_ms_=gps_candidate;
    app->data_.clock_acquire=ClockAcquireState::Waiting;
    const auto before_gps_notice=app->data_.result_notice_revision;
    app->processClockAcquisition();
    check(!app->clock_acquire_pending_ && app->data_.clock_acquire==ClockAcquireState::Applied &&
          systemClockUtcNow(manual_utc) && manual_utc>=gps_candidate && manual_utc<gps_candidate+1000,
          "App applies a fresh GPS sample at full precision without leaving Manual mode");
    check(app->data_.result_notice_revision==before_gps_notice+1 &&
          app->data_.result_tone==ResultTone::Information &&
          std::strcmp(app->data_.result_notice,"CLOCK SET")==0,"one-shot GPS setting reports success");
    app->clock_acquire_pending_=true;app->clock_acquire_ready_=false;
    app->clock_acquire_started_ms_=host_tick-10000;app->data_.clock_acquire=ClockAcquireState::Waiting;
    app->processClockAcquisition();
    check(!app->clock_acquire_pending_ && app->data_.clock_acquire==ClockAcquireState::TimedOut,
          "one-shot acquisition times out after ten seconds without changing the clock");
    check(app->setScreen(ScreenId::Settings),"open settings to enter a clock manually");
    auto& clock_ui=app->ui_.model_;
    if(clock_ui.resultNotice())clock_ui.keyPressed(UiKey::Other,host_tick);
    clock_ui.keyPressed(UiKey::Enter,host_tick);
    for(unsigned row=0;row<OperationRowCount-1;++row)clock_ui.keyPressed(UiKey::Down,host_tick);
    clock_ui.keyPressed(UiKey::Enter,host_tick);
    check(clock_ui.snapshot().page==SettingsPage::Clock,"open the manual clock form");
    clock_ui.keyPressed(UiKey::Down,host_tick);
    clock_ui.keyPressed(UiKey::Down,host_tick);
    clock_ui.keyPressed(UiKey::Right,host_tick);
    clock_ui.keyPressed(UiKey::Escape,host_tick);
    check(clock_ui.snapshot().action.kind==ActionKind::SetClock,"apply the edited time on exit");
    const auto before_manual_notice=app->data_.result_notice_revision;
    app->readUiContent();
    check(last_ui_result==ActionResult::Applied && app->data_.storage.clock_hint_valid &&
          clock_ui.snapshot().page==SettingsPage::Operation && !clock_ui.resultNotice() &&
          app->data_.result_notice_revision==before_manual_notice,"manual time saves and returns without a success dialog");
    for (const auto state : {RecordingState::Starting,RecordingState::Recording,RecordingState::Paused,
                            RecordingState::Stopped}) {
        app->data_.recording.state=state;
        app->data_.storage.log.closing=state==RecordingState::Stopped;
        ++app->data_.revision;
        check(app->publishUiContent(),"publish the logger state on the operation settings page");
        clock_ui.keyPressed(UiKey::Enter,host_tick);
        check(clock_ui.snapshot().page==SettingsPage::Operation && !app->canSetClock(),
              "GPS clock is disabled until the recording file is closed");
    }
    app->data_.storage.log.closing=false;
    ++app->data_.revision;
    check(app->publishUiContent() && app->canSetClock(),"closing the file enables clock editing");
    clock_ui.keyPressed(UiKey::Enter,host_tick);
    clock_ui.keyPressed(UiKey::Right,host_tick);
    clock_ui.keyPressed(UiKey::Escape,host_tick);
    check(clock_ui.snapshot().action.kind==ActionKind::SetClock,"queue a clock edit while stopped");
    const auto unchanged_offset=app->data_.settings.utc_offset_hours;
    app->data_.recording.state=RecordingState::Starting;
    ++app->data_.revision;
    app->readUiContent();
    check(last_ui_result==ActionResult::Rejected && app->data_.settings.utc_offset_hours==unchanged_offset &&
          clock_ui.snapshot().page==SettingsPage::Operation,"a newer recording state prevents applying a queued edit");
    app->data_.recording.state=RecordingState::Stopped;
    app->data_.gps.fix.valid=true;app->data_.gps.reception=GpsReception::Fix;
    app->data_.storage.card_state=CardState::Mounted;app->data_.dataset.state=PlaceState::Ready;
    app->data_.place_has_text = true;
    std::strcpy(app->ui_.model_.data_.place[0],"OLD CARD");
    auto media=app->data_.storage;
    media.settings=app->data_.settings;std::strcpy(media.settings.wordbook_language,"ja");
    media.settings_state=SettingsState::Loaded;media.selected_dataset.assign("jp-test");
    ++media.revision;media.card_state=CardState::Unmounted;app->applyStorage(media);
    check(app->data_.settings.dataset && !std::strcmp(app->data_.settings.wordbook_language,"ja") &&
          app->data_.dataset.state==PlaceState::NoCard && !app->data_.place_has_text &&
          app->mapAvailability()==map::Error::NoCard,"unmount retains selection and invalidates the previous map and label");
    ++media.revision;media.card_state=CardState::Failed;app->applyStorage(media);
    check(app->data_.settings.dataset && app->data_.dataset.state==PlaceState::NoCard,"failed remount keeps selection suspended");
    ++media.revision;media.card_state=CardState::Mounted;app->applyStorage(media);
    check(app->data_.settings.dataset && app->data_.dataset.state==PlaceState::Waiting &&
          app->mapAvailability()==map::Error::NoDataset,"a successful mount does not activate the old dataset");
    app->gpsState().dataset_check_waiting_=901;
    AppNotification verified{};verified.source=TaskId::Storage;verified.kind=MessageKind::ReadCompleted;
    auto& verified_reply=verified.payload.storage_completion;
    verified_reply.request_id=901;verified_reply.read_kind=StorageReadKind::Dataset;
    verified_reply.snapshot=media;++verified_reply.snapshot.revision;
    new (&verified_reply.dataset_check) DatasetCheckResult{PlaceState::Ready,app->data_.dataset};
    ++verified_reply.dataset_check.info.generation;verified_reply.dataset_check.info.state=PlaceState::Ready;
    app->handleNotification(verified);
    check(app->data_.settings.dataset && app->mapAvailability()==map::Error::None,
          "the saved selection resumes after verification on the new mount");

    check(app->setScreen(ScreenId::Settings),"open settings for operation result checks");
    {
        AppNotification event{};
        event.source=TaskId::Storage;event.kind=MessageKind::SettingsWritten;
        auto& completed=event.payload.storage_completion;
        completed.operation_id=++app->storage_operation_id_;
        completed.snapshot=app->data_.storage;
        ++completed.snapshot.revision;
        completed.snapshot.operation=StorageOperation::SaveSettings;
        completed.snapshot.operation_ok=true;
        app->quiet_settings_save_=true;
        const auto revision=app->data_.result_notice_revision;
        app->handleNotification(event);
        check(app->data_.result_notice_revision==revision && !app->quiet_settings_save_,
              "ordinary settings saves are silent on success");
    }
    for (const auto operation : {StorageOperation::SaveSettings, StorageOperation::Unmount, StorageOperation::Remount}) {
        const auto id=++app->storage_operation_id_;
        AppNotification event{};
        event.source=TaskId::Storage;
        event.kind=operation==StorageOperation::SaveSettings?MessageKind::SettingsWritten:MessageKind::StorageOperationCompleted;
        auto& completed=event.payload.storage_completion;
        completed.operation_id=id;
        completed.snapshot=app->data_.storage;
        ++completed.snapshot.revision;
        completed.snapshot.operation=operation;
        completed.snapshot.operation_ok=true;
        app->message("SD WORKING...");
        app->handleNotification(event);
        check(!app->data_.message[0] && app->publishUiContent() && app->ui_.model_.resultNotice() &&
              app->ui_.model_.resultTone()==ResultTone::Information,"an explicit storage success replaces the progress message");
        app->ui_.model_.keyPressed(UiKey::Escape,host_tick);
        const auto revision=app->data_.result_notice_revision;
        app->handleNotification(event);
        check(app->data_.result_notice_revision==revision && !app->ui_.model_.resultNotice() &&
              app->ui_.model_.snapshot().action.kind==ActionKind::None,"repeated completion and dismissal do not trigger actions");
    }

    Serial1=HardwareSerial{1};
    Serial1.opened=true;
    static GpsApplication degraded(frame,Serial1);
    app=&degraded;
    check(app->results_.initialize() && app->notifications_.initialize() &&
          app->ui_.initialize() && app->storage_.initialize(),"initialize queue without a Storage worker");
    hold_place_queries=true;
    app->data_.settings=defaultSettings();
    app->data_.settings.clock_mode=SystemClockMode::Manual;
    setSystemClockMode(SystemClockMode::Manual);
    app->gpsState().boot_stage_=AppBootStage::WaitClock;
    app->data_.boot.set(BootItem::Display,BootCheckState::Passed,"240X135");
    app->data_.boot.set(BootItem::Tasks,BootCheckState::Failed,"TASK ERR");
    app->data_.boot.set(BootItem::Settings,BootCheckState::Failed,"NO STORE");
    app->data_.boot.set(BootItem::GPS,BootCheckState::Passed,"UART OK");
    check(app->setScreen(ScreenId::Settings),"open boot clock entry without Storage");
    auto& degraded_ui=app->ui_.model_;
    degraded_ui.keyPressed(UiKey::Right,host_tick);
    for(unsigned row=0;row<4;++row)degraded_ui.keyPressed(UiKey::Down,host_tick);
    degraded_ui.keyPressed(UiKey::Enter,host_tick);app->readUiContent();
    check(last_ui_result==ActionResult::Applied && app->clockReady() && localUtcOffsetHours()==10 &&
          !degraded_ui.resultNotice(),
          "manual clock opens the startup gate silently even when its preset cannot be saved");
    check(app->beginMode(),"enter boot checks without Storage");
    host_tick+=config::BootMaintenanceWindowMs;app->advanceBoot();
    StorageRequest orphan{};
    check(app->data_.boot.complete && app->data_.storage.card_state==CardState::Failed &&
          !app->gpsState().dataset_check_waiting_ && !app->storage_.inbox().receive(orphan),
          "boot finishes without asking the unstarted worker to check the dataset");
    check(app->publishUiContent(),"publish degraded boot completion");
    check(!degraded_ui.resultNotice(),"startup leaves no pending clock notice to dismiss");
    degraded_ui.keyPressed(UiKey::Enter,host_tick);app->readUiContent();
    check(app->screen_==ScreenId::LivePlace,"completed boot can enter Live without Storage");
    check(app->setScreen(ScreenId::Logs),"open logs without Storage");
    UiAction reload{};reload.browse_action=BrowseAction::Reload;
    check(!app->operateBrowser(reload),"reload does not enter a retry loop without Storage");
    app->processBrowser();
    check(!app->data_.browse().loading && app->data_.browse().error==LogReadError::NoCard &&
          !app->screenResources().logs().need,"log screen reports the unavailable SD without retrying");
    check(app->setScreen(ScreenId::Settings),"leave logs and open settings without Storage");
    app->processBrowser();
    check(!app->requestDataset({}) && !app->gpsState().dataset_pending_ &&
          !app->gpsState().dataset_borrow_.token && !app->browse_release_generation_ &&
          !app->storage_.inbox().receive(orphan),"browsing does not send requests or borrow UI buffers without Storage");
    hold_place_queries=false;
    hostQueueHook=nullptr;std::filesystem::remove_all(directory);
    std::puts("PASS: production App logging, GPS pause/stop/restart, fresh epochs, async close, filename, failures and wake");
}
