#include "GpsApplication.h"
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
    const auto input = cdc_commands_.poll(cdc, ui, now, !remoteDatasetActive());
    const auto returnFile = [&] {
        if (!cdc_file_borrowed_ || cdc_commands_.holdingFile()) return;
        StorageRequest release{};
        release.kind = MessageKind::ReleaseCdcFile;
        SyncReturn result{};
        if (callTask(TaskId::Storage,storage_.inbox(),release,result) && result.status == OperationStatus::Ok)
            cdc_file_borrowed_ = false;
    };
    returnFile();
    if (input.kind == SerialUiInput::Kind::File) {
        StorageRequest request{};
        request.kind = MessageKind::ReadCdcFile;
        new (&request.payload.cdc_file) CdcFileRequest(input.file);
        SyncReturn result{};
        CdcFileResult response{nullptr,CdcFileError::Busy};
        if (!cdc_file_borrowed_ && !remoteDatasetActive() &&
            callTask(TaskId::Storage,storage_.inbox(),request,result) && result.status == OperationStatus::Ok)
            response = result.cdc_file;
        cdc_file_borrowed_ = cdc_file_borrowed_ || response.data != nullptr;
        cdc_commands_.completeFile(response, taskTimeMs());
    } else if (input.kind == SerialUiInput::Kind::DatasetApply) {
        DatasetRequest request{};
        request.remote = true;
        request.action = DatasetAction::Apply;
        request.id = input.dataset.id;
        std::memcpy(request.language, input.dataset.wordbook.data(), input.dataset.wordbook.size());
        if (!requestDataset(request)) cdc_commands_.completeDataset(DatasetError::Busy);
    }
    // Arm before writing: a TX completion can arrive while finish() is running.
    const bool sending_file = cdc_commands_.sendingFileRange();
    cdc.setFileTxWake(sending_file);
    cdc_commands_.finish(cdc, ui, ui_.frameBuffer(), taskTimeMs());
    if (cdc_commands_.needsFileChunk() && cdc.isSessionCurrent(cdc_commands_.session())) {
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
    if (sending_file && !cdc_commands_.sendingFileRange()) cdc.setFileTxWake(false);
    returnFile();
}

} // namespace geoputer
