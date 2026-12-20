#include "BleRecorder.h"
#include "BleFileMutationSession.h"
#include "NusService.h"
#include "BleLogBrowser.h"
#include "../../hardware/CardSpi.h"
#include "../../task/storage/StorageCard.h"
#include "../../task/storage/StorageDirectories.h"
#include "../../utils/SyncClientBase.h"
#include "../../utils/SystemClock.h"
#include <esp_system.h>

namespace geoputer {

bool BleLogStorage::begin(const DatasetId& dataset, std::string_view language, ble::BleStack& stack, ble::NusService& nus) {
    stack_ = &stack;
    nus_ = &nus;
    geo_.configure(dataset,language);
    return initialize() && results_.initialize() && browse_inbox_.initialize() && browse_results_.initialize() &&
           start("BleStorage",12 * 1024,1);
}

CardState BleLogStorage::mount() {
    SdAccessScope access(this);
    const auto drive = initStorageCard(12,&spi_,config::SdSpiHz);
    if (drive == 0xff) return CardState::NoCard;
    int result = FR_INT_ERR;
    if (!mountStorageCard(drive,"/sd",config::SdMaxOpenFiles,false,&result)) {
        releaseStorageCard(drive);
        return result == FR_NO_FILESYSTEM ? CardState::Unsupported : CardState::Failed;
    }
    char volume[]{static_cast<char>('0'+drive),':',0};
    DWORD free = 0;
    FATFS* fs = nullptr;
    CardState state = CardState::Failed;
    if (f_getfree(volume,&free,&fs) == FR_OK && fs) {
        if (fs->fs_type != FS_FAT32) state = CardState::Unsupported;
        else {
            const auto directories = storage_directories::check();
            if (directories == storage_directories::State::Ready) state = CardState::Mounted;
            else if (directories == storage_directories::State::Missing) state = CardState::NeedsSetup;
        }
    }
    if (state == CardState::Mounted) {
        drive_ = drive;
        session_.writer().setDrive(drive);
    }
    else releaseStorageCard(drive);
    return state;
}

SdAccessSnapshot BleLogStorage::activity() {
    ShortLock::Guard guard(activity_lock_);
    return activity_;
}

void BleLogStorage::sdBegin() {
    if (sd_depth_++) return;
    ShortLock::Guard guard(activity_lock_);
    activity_.active = true;
    ++activity_.access_id;
    ++activity_.revision;
}

void BleLogStorage::sdEnd() {
    if (--sd_depth_) return;
    ShortLock::Guard guard(activity_lock_);
    activity_.active = false;
    ++activity_.revision;
}

void BleLogStorage::run() {
    initializeCardSpi(spi_);
    card_.store(mount());
    BleLogBrowser browser(read_file_,drive_,this);
    auto& writer = session_.writer();
    BleFileMutationSession files(read_file_, drive_, geo_.datasetId());
    struct Session {
        uint32_t connection = 0, nus = 0;
        explicit operator bool() const { return connection != 0; }
    } browse_session, stream_session, upload_session;
    const auto cancelled = [this](Session session) {
        if (browse_cancelled_.load()) return true;
        const auto connection = stack_->state();
        return !connection.authenticated || session.connection != connection.generation ||
               (session.nus && session.nus != nus_->session());
    };
    BleLogBrowseRequest browse_request;
    for (;;) {
        BleLogWork work{};
        if (inbox().receive(work,browse_session ? 0 : pdMS_TO_TICKS(20))) {
            const auto& command = work.command;
            LogError result;
            if (work.action == LogAction::Start)
                result = card() == CardState::Mounted ? writer.open(command.session_id,command.created_utc_ms,command.utc_offset_hours) : LogError::Io;
            else result = writer.requestFlush(command.session_id,command.sample_seq,work.action == LogAction::Stop);
            // App has only one submitted command, so the result queue has room.
            results_.send(result);
        }
        const auto log = snapshot();
        if (card() == CardState::Mounted) session_.flush(log,taskTimeMs(),flush_ms_.load());
        if (upload_session && cancelled(upload_session)) {
            SdAccessScope access(this);
            files.abort();
            upload_session = {};
        }
        if (!browse_session && stream_session && cancelled(stream_session)) {
            browser.closeStream();
            stream_session = {};
        }
        auto error = LogReadError::None;
        if (!browse_session && browse_inbox_.receive(browse_request)) {
            const Session session{browse_request.connection,browse_request.session};
            const bool continuation = browse_request.kind == BleLogBrowseKind::BulkNext ||
                                      browse_request.kind == BleLogBrowseKind::TransferListNext;
            const bool geo = browse_request.band || browse_request.geo ||
                             browse_request.kind == BleLogBrowseKind::GeoBlock;
            if (stream_session && (!continuation || stream_session.connection != session.connection ||
                                   stream_session.nus != session.nus)) {
                browser.closeStream();
                stream_session = {};
            }
            if (upload_session && (!browse_request.mutation || upload_session.connection != session.connection ||
                                   upload_session.nus != session.nus)) {
                SdAccessScope access(this);
                files.abort();
                upload_session = {};
            }
            if (card() != CardState::Mounted || cancelled(session)) {
                error = card() != CardState::Mounted ? LogReadError::NoCard : LogReadError::Cancelled;
                browse_results_.send(error);
            } else if (browse_request.mutation) {
                SdAccessScope access(this);
                auto serviceLog = [&] {
                    session_.flush(snapshot(),taskTimeMs(),flush_ms_.load());
                    return cancelled(session);
                };
                if (!browser.releaseReadSlot()) error = LogReadError::Io;
                else error = files.execute(*browse_request.mutation, [](void* work) {
                    return (*static_cast<const decltype(serviceLog)*>(work))();
                }, &serviceLog);
                *browse_request.upload_open = files.uploading();
                upload_session = files.uploading() ? session : Session{};
                browse_results_.send(error);
            } else if (geo && !browser.releaseReadSlot()) {
                browse_results_.send(LogReadError::Io);
            } else if (browse_request.bulk) {
                auto& bulk = *browse_request.bulk;
                if (browse_request.kind == BleLogBrowseKind::BulkNext)
                    error = browser.readBulk(bulk,browse_request.bytes);
                else if (browse_request.kind == BleLogBrowseKind::LogRecords)
                    error = browser.openRecords(browse_request,writer);
                else if (browse_request.kind == BleLogBrowseKind::FileRead ||
                         browse_request.kind == BleLogBrowseKind::FileStream)
                    error = browser.openFile(browse_request,writer);
                else {
                    bulk = {};
                    uint32_t offset = 0;
                    error = geo_.locateBlock(bulk.block,offset,bulk.total_bytes,browse_request.latitude,
                                             browse_request.longitude,drive_,*this);
                    if (error == LogReadError::None && bulk.total_bytes) {
                        error = cancelled(session) ? LogReadError::Cancelled :
                            browser.openRange(geo_.mapPath(),offset,bulk.total_bytes,bulk,browse_request.bytes);
                    }
                }
                stream_session = browser.hasStream() ? session : Session{};
                browse_results_.send(error);
            } else if (browse_request.kind == BleLogBrowseKind::LogInfo) {
                browse_results_.send(browser.readLogInfo(browse_request,writer));
            } else if (browse_request.band) {
                geo_.readRect(*browse_request.band,browse_request.rect,drive_,*this);
                browse_results_.send(LogReadError::None);
            } else if (browse_request.geo) {
                geo_.read(*browse_request.geo,browse_request,drive_,*this);
                browse_results_.send(LogReadError::None);
            } else {
                if (browser.begin(browse_request,writer,error)) browse_session = session;
                else browse_results_.send(error);
            }
        }
        if (browse_session && browser.step(browse_request,writer,cancelled(browse_session),error)) {
            stream_session = browser.hasStream() ? browse_session : Session{};
            browse_session = {};
            browse_results_.send(error);
        }
        if (browse_session) vTaskDelay(1);
    }
}

void BleRecorder::begin(unsigned flush_seconds, bool gps_available, const DatasetId& dataset, std::string_view language, ble::BleStack& stack, ble::NusService& nus) {
    view_.gps_available = gps_available;
    storage_.flushInterval(flush_seconds);
    ready_ = storage_.begin(dataset,language,stack,nus);
    if (!ready_) view_.card = CardState::Failed;
}

bool BleRecorder::queue(LogAction action) {
    if (!view_.allowed(action)) return false;
    if (!++last_action_) ++last_action_;
    if (!recorder_.queue(action,last_action_,view_.recording.state)) return false;
    if (action == LogAction::Start) {
        if (!++view_.session_id) ++view_.session_id;
        file_session_ = 0;
        view_.started_utc_ms = UINT64_MAX;
        view_.recording = {};
        view_.log = {};
    }
    view_.control_pending = true;
    view_.stopping = action == LogAction::Stop;
    view_.error = LogError::None;
    return true;
}

bool BleRecorder::local(LogAction action, uint32_t target_session, bool clock_available) {
    return (action == LogAction::Start ? clock_available && !target_session : target_session == view_.session_id) &&
           queue(action);
}

LogControlResult BleRecorder::setTarget(LogTarget target, uint32_t session, bool supplied, bool clock_available) {
    auto decision = decideLogTarget(view_,target,session,supplied,clock_available);
    if (decision.change && !queue(decision.action)) decision.error = LogControlError::Busy;
    return {decision.error,view_.session_id};
}

void BleRecorder::complete(LogError result, const GpsSnapshot& gps, uint32_t now) {
    if (result != LogError::None && recorder_.control().action == LogAction::Start)
        view_.started_utc_ms = UINT64_MAX;
    recorder_.completeControl(view_.recording,result == LogError::None,gps.sample_seq,now);
    view_.control_pending = false;
    view_.error = result;
    sent_ = false;
}

void BleRecorder::tick(const GpsSnapshot& gps, const Settings& settings, uint32_t now) {
    if (!ready_) return;
    storage_.flushInterval(FlushIntervals[settings.flush_interval]);
    view_.sd = storage_.activity();
    const auto log = storage_.snapshot();
    if (log.session_id == file_session_) view_.log = log;
    view_.card = view_.log.error == LogError::Io || view_.error == LogError::Io ? CardState::Failed : storage_.card();
    recorder_.updateElapsed(view_.recording,now);
    LogError result;
    if (sent_ && storage_.receive(result)) {
        const auto current = storage_.snapshot();
        if (current.session_id == file_session_) view_.log = current;
        complete(result,gps,now);
    }
    view_.stopping = view_.log.closing || (view_.control_pending && recorder_.control().action == LogAction::Stop);
    recorder_.adopt(view_.recording,gps,view_.log.session_id,now,LogIntervals[settings.log_interval]*1000u);
    if (view_.recording.pending && recorder_.retryDue(now)) {
        result = storage_.append(recorder_.pendingRecord(),now);
        if (result == LogError::None) {
            recorder_.accepted(view_.recording,now);
            view_.log = storage_.snapshot();
            view_.error = LogError::None;
        } else {
            view_.error = result;
            if (result == LogError::BufferFull) recorder_.retryAt(now+1000);
            else { view_.recording.pending = false; ++view_.recording.dropped; }
        }
    }

    if (!view_.control_pending || sent_ || view_.recording.pending) return;
    const auto action = recorder_.control().action;
    if (action == LogAction::Resume) {
        complete(LogError::None,gps,now);
        return;
    }
    BleLogWork work{action,{}};
    auto& command = work.command;
    command.session_id = view_.log.session_id;
    command.sample_seq = view_.log.accepted_seq;
    if (action == LogAction::Start) {
        command.created_utc_ms = UINT64_MAX;
        if (!systemClockUtcNow(command.created_utc_ms)) {
            complete(LogError::Invalid,gps,now);
            return;
        }
        command.session_id = (uint64_t(esp_random()) << 32) | esp_random();
        if (!command.session_id) command.session_id = 1;
        command.utc_offset_hours = settings.utc_offset_hours;
    }
    sent_ = storage_.submit(work);
    if (sent_ && action == LogAction::Start) {
        file_session_ = command.session_id;
        view_.started_utc_ms = command.created_utc_ms;
    }
}

} // namespace geoputer
