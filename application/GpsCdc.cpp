#include "GpsApplication.h"
#include "utils/SystemClock.h"
#include <cstring>
#include <new>

namespace geoputer {

void GpsApplication::wakeForCdc(void* context) {
    auto& app = *static_cast<GpsApplication*>(context);
    if (app.cdc_wake_pending_.exchange(true)) return;
    AppNotification event{};
    event.kind = MessageKind::CdcActivity;
    event.source = TaskId::Application;
    if (sendSpeculative(app.notifications_, event) != SpeculativeResult::Queued)
        app.cdc_wake_pending_.store(false);
}

void GpsApplication::serviceCdc(uint32_t now) {
    auto& ui = ui_.cdcExchange();
    if (!usb_started_ || !ui.ready()) return;
    auto& cdc = CdcCommandTransport::system();
    cdc.startCommands();
    const auto returnFile = [&] {
        if (!cdc_file_borrowed_ || cdc_commands_.holdingFile() || cdc.txSourcePending()) return;
        StorageRequest release{};
        release.kind = MessageKind::ReleaseCdcFile;
        SyncReturn result{};
        if (callTask(TaskId::Storage,storage_.inbox(),release,result) && result.status == OperationStatus::Ok)
            cdc_file_borrowed_ = false;
    };
    const auto settleTransfer = [&] {
        returnFile();
        if (ui.transferActive() && !cdc_file_borrowed_ && !cdc_commands_.sending())
            ui.setTransferActive(false);
    };
    settleTransfer();
    if (ui.transferActive() && !cdc_commands_.sending()) return;
    const auto input = cdc_commands_.poll(cdc, ui, now, !remoteDatasetActive());
    if (input.kind == SerialUiInput::Kind::File || input.kind == SerialUiInput::Kind::Detail) {
        StorageRequest request{};
        const bool detail = input.kind == SerialUiInput::Kind::Detail;
        if (detail) {
            request.kind = MessageKind::ReadCdcDetail;
            new (&request.payload.cdc_detail) CdcDetailRequest(input.detail);
        } else {
            request.kind = MessageKind::ReadCdcFile;
            new (&request.payload.cdc_file) CdcFileRequest(input.file);
        }
        SyncReturn result{};
        CdcFileResult response{nullptr,CdcFileError::Busy};
        if (!cdc_file_borrowed_ && !remoteDatasetActive() &&
            callTask(TaskId::Storage,storage_.inbox(),request,result) && result.status == OperationStatus::Ok)
            response = result.cdc_file;
        cdc_file_borrowed_ = cdc_file_borrowed_ || response.data != nullptr;
        cdc_commands_.completeFile(response,taskTimeMs());
    } else if (input.kind == SerialUiInput::Kind::UploadBegin) {
        StorageRequest request{};
        request.kind = MessageKind::BeginCdcUpload;
        request.payload.cdc_upload = input.upload;
        SyncReturn result{};
        CdcFileResult response{nullptr,CdcFileError::Busy};
        if (!cdc_file_borrowed_ && !remoteDatasetActive() &&
            callTask(TaskId::Storage,storage_.inbox(),request,result) && result.status == OperationStatus::Ok)
            response = result.cdc_file;
        cdc_file_borrowed_ = cdc_file_borrowed_ || response.data != nullptr;
        cdc_commands_.completeUploadBegin(response,taskTimeMs());
    } else if (input.kind == SerialUiInput::Kind::UploadWrite) {
        StorageRequest request{};
        request.kind = MessageKind::WriteCdcUpload;
        request.payload.cdc_upload_piece = input.upload_piece;
        SyncReturn result{};
        auto error = CdcFileError::Busy;
        if (callTask(TaskId::Storage,storage_.inbox(),request,result) && result.status == OperationStatus::Ok)
            error = result.cdc_file.error;
        cdc_commands_.completeUploadWrite(error,input.upload_piece.final,taskTimeMs());
    } else if (input.kind == SerialUiInput::Kind::UploadCancel) {
        StorageRequest request{};
        request.kind = MessageKind::AbortCdcUpload;
        request.payload.cdc_session = cdc_commands_.session();
        SyncReturn result{};
        auto error = CdcFileError::Io;
        if (callTask(TaskId::Storage,storage_.inbox(),request,result) && result.status == OperationStatus::Ok)
            error = result.cdc_file.error;
        cdc_commands_.completeUploadCancel(error,taskTimeMs());
    } else if (input.kind == SerialUiInput::Kind::Mutation) {
        StorageRequest request{};
        request.kind = MessageKind::MutateCdcFile;
        new (&request.payload.cdc_mutation) CdcFileMutation(input.mutation);
        SyncReturn result{};
        auto error = CdcFileError::Busy;
        if (!cdc_file_borrowed_ && !remoteDatasetActive() &&
            callTask(TaskId::Storage,storage_.inbox(),request,result) && result.status == OperationStatus::Ok)
            error = result.cdc_file.error;
        cdc_commands_.completeMutation(error,taskTimeMs());
    } else if (input.kind == SerialUiInput::Kind::Reference) {
        if (input.reference.kind == CdcReference::Dataset) {
            StorageRequest request{};
            request.kind = MessageKind::ReadCdcDataset;
            request.payload.cdc_session = cdc_commands_.session();
            SyncReturn result{};
            CdcFileResult response{nullptr,CdcFileError::Busy};
            if (!cdc_file_borrowed_ && !remoteDatasetActive() &&
                callTask(TaskId::Storage,storage_.inbox(),request,result) && result.status == OperationStatus::Ok)
                response = result.cdc_file;
            cdc_file_borrowed_ = cdc_file_borrowed_ || response.data != nullptr;
            cdc_commands_.completeDatasetReference(response,taskTimeMs());
        } else {
            if (input.reference.kind == CdcReference::Config) {
                cdc_reference_.settings = referenceConfig(data_.settings);
            } else {
                auto& snapshot = cdc_reference_;
                auto& live = snapshot.live;
                const auto clock = readSystemClock();
                const auto control = gpsState().recorder_.control();
                auto& log = live.log;
                live.gps = data_.gps;
                live.battery = ui.battery();
                live.clock_utc_ms = clock.known() ? clock.utc_epoch_ms : UINT64_MAX;
                live.now = now;
                live.utc_offset_hours = data_.settings.utc_offset_hours;
                log.card = data_.storage.card_state;
                log.recording = data_.recording;
                log.log = data_.storage.log;
                log.error = data_.storage.log_result;
                log.control_pending = control.id != 0;
                log.stopping = (control.id && control.action == LogAction::Stop) || log.log.closing;
                const bool active = !loggerStopped(log.recording,log.log);
                log.session_id = active ? log_reference_session_ : 0;
                log.started_utc_ms = active ? log_reference_started_ : UINT64_MAX;
                snapshot.dataset = data_.storage.selected_dataset;
                snapshot.dataset_revision = log.card == CardState::Mounted && data_.dataset.state == PlaceState::Ready
                    ? data_.dataset.protocol_revision : 0;
                ++snapshot.revision;
            }
            cdc_commands_.completeReference(cdc_reference_,taskTimeMs());
        }
    } else if (input.kind == SerialUiInput::Kind::DatasetApply) {
        DatasetRequest request{};
        request.remote = true;
        request.action = DatasetAction::Apply;
        request.id = input.dataset.id;
        std::memcpy(request.language, input.dataset.wordbook.data(), input.dataset.wordbook.size());
        if (!requestDataset(request)) cdc_commands_.completeDataset(DatasetError::Busy,taskTimeMs());
    }
    // Arm before writing: a TX completion can arrive while finish() is running.
    if (cdc_commands_.startingBinaryTransfer()) ui.setTransferActive(true);
    const auto needsTxWake = [&] {
        return (cdc_file_borrowed_ && !cdc_commands_.holdingFile()) ||
               (cdc_commands_.sending() && !cdc_commands_.receivingFile()) ||
               ui.frame() == UiCdcExchange::Frame::Borrowed;
    };
    cdc.setTxWake(needsTxWake());
    cdc_commands_.finish(cdc, ui, ui_.frameBuffer(), taskTimeMs());
    if (cdc.isSessionCurrent(cdc_commands_.session()) && cdc_commands_.canPrepareFileRefill(cdc)) {
        StorageRequest request{};
        request.kind = MessageKind::ContinueCdcFile;
        request.source = TaskId::Application;
        request.request_id = cdc_commands_.session();
        request.payload.cdc_refill = cdc_commands_.prepareFileRefill();
        if (sendSpeculative(storage_.inbox(),request) == SpeculativeResult::Queued) {
            cdc_commands_.fileRefillQueued();
            cdc_commands_.finish(cdc, ui, ui_.frameBuffer(), taskTimeMs());
        }
    }
    cdc.setTxWake(needsTxWake());
    settleTransfer();
}

} // namespace geoputer
