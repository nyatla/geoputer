#include "GpsStorageTask.h"
#include "ManagedDatasetFiles.h"
#include "../../utils/CdcCommandTransport.h"
#include <algorithm>
#include <cstring>

namespace geoputer {

bool GpsStorageTask::handleCdcFile(const StorageRequest& request, SyncReturn& result) {
    CdcFileResult response{nullptr,CdcFileError::None};
    switch (request.kind) {
        case MessageKind::ReadCdcDataset: response = readCdcDataset(request.payload.cdc_session); break;
        case MessageKind::ReadCdcDetail: response = readCdcDetail(request.payload.cdc_detail); break;
        case MessageKind::ReadCdcFile: response = readCdcFile(request.payload.cdc_file); break;
        case MessageKind::BeginCdcUpload: response = beginCdcUpload(request.payload.cdc_upload); break;
        case MessageKind::WriteCdcUpload: response.error = writeCdcUpload(request.payload.cdc_upload_piece); break;
        case MessageKind::AbortCdcUpload: {
            const auto cancel = request.payload.cdc_upload_cancel;
            if (!cancel.loan || cancel.loan != cdc_file_loan_ || CdcCommandTransport::connection() != cancel.session)
                response.error = CdcFileError::Cancelled;
            else if (!closeCdcUpload()) response.error = CdcFileError::Io;
            break;
        }
        case MessageKind::MutateCdcFile: response.error = mutateCdcFile(request.payload.cdc_mutation); break;
        case MessageKind::ReleaseCdcFile:
            if (cdc_file_loan_ && request.payload.cdc_loan != cdc_file_loan_) {
                result.status = OperationStatus::StaleContent;
                return true;
            }
            if (cdc_file_loan_ && !endCdcFile()) response.error = CdcFileError::Io;
            break;
        default: return false;
    }
    if (response.data) cdc_file_loan_ = request.request_id;
    result.cdc_file = response;
    result.status = OperationStatus::Ok;
    return true;
}

bool GpsStorageTask::endCdcFile() {
    bool closed = closeCdcUpload();
    if (cdc_reader_) {
        SdAccessScope access(this);
        closed = cdc_reader_->close() && closed;
        cdc_reader_.reset();
    }
    gpsState().screen_resources_.endFile(gpsState().code_images_.map);
    cdc_remaining_ = 0;
    cdc_file_loan_ = 0;
    return closed;
}

CdcFileError GpsStorageTask::nativeCdcError(int error) {
    if (error == FR_NO_FILE || error == FR_NO_PATH) return CdcFileError::NotFound;
    if (error == FR_NOT_READY || error == FR_INVALID_DRIVE || error == FR_NOT_ENABLED ||
        error == FR_NO_FILESYSTEM) return CdcFileError::NoCard;
    return CdcFileError::Io;
}

namespace {
bool listedEntry(const ManagedPath& path, std::string_view name, bool directory,
                 std::string_view active) {
    if (path.folder == ManagedFolder::Datasets) return directory && DatasetId::valid(name);
    if (directory || !managedName(name)) return false;
    return path.folder != ManagedFolder::Logs || (validLogName(name.data()) && !fatNameEqual(name,active));
}

} // namespace

CdcFileResult GpsStorageTask::beginCdcUpload(const CdcUploadRequest& request) {
    if (state_.card_state != CardState::Mounted) return {nullptr,CdcFileError::NoCard};
    if (CdcCommandTransport::connection() != request.session) return {nullptr,CdcFileError::Cancelled};
    auto& slot = work().files().primary();
    if (!initialized_ || has_read_ || slot.inUse()) return {nullptr,CdcFileError::Busy};
    const auto path = managedPath(request.path);
    if (path.folder != ManagedFolder::Dataset || path.directory()) return {nullptr,CdcFileError::Active};

    auto& screens = gpsState().screen_resources_;
    auto& memory = gpsState().code_images_.map;
    auto* loan = screens.beginFile(memory,false);
    if (!loan) return {nullptr,CdcFileError::Busy};

    SdAccessScope access(this);
    static_assert(sizeof(wifi::Files) <= CdcFileBufferBytes - CdcFileRange);
    static_assert(alignof(wifi::Files) <= alignof(CdcFileReply::Range) &&
                  CdcFileRange % alignof(wifi::Files) == 0);
    // The upload uses only the first 4 KiB for data. The read stream and
    // its 6 KiB FIFO cannot hold this reservation at the same time.
    auto& writer = *new (loan->data.bytes + CdcFileRange) wifi::Files(slot.borrowNative());
    cdc_writer_ = &writer;
    writer.attach(drive_);
    writer.protectDataset(gpsState().selected_dataset_.id.c_str());
    const auto target = TemporaryPath({request.path});
    const auto parent = TemporaryPath({ManagedDatasets,"/",path.dataset});
    FILINFO info{};
    auto error = CdcFileError::None;
    if (!writer.writeAllowed(request.path)) error = CdcFileError::Active;
    else if (writer.stat(parent.c_str(),info) != FR_OK || !(info.fattrib & AM_DIR)) error = CdcFileError::NotFound;
    else if (!writer.beginWrite(target.c_str(),request.total,true)) error = CdcFileError::Io;
    if (error == CdcFileError::None) return {loan,error};

    endCdcFile();
    return {nullptr,error};
}

CdcFileError GpsStorageTask::writeCdcUpload(const CdcUploadPiece& piece) {
    if (!piece.loan || piece.loan != cdc_file_loan_ || CdcCommandTransport::connection() != piece.session)
        return CdcFileError::Cancelled;
    if (!cdc_writer_ || piece.size > CdcFileRange) return CdcFileError::Invalid;
    const auto& reply = gpsState().code_images_.map.file();
    SdAccessScope access(this);
    auto& writer = *cdc_writer_;
    if (piece.final && !writer.writeAllowed(writer.target())) return CdcFileError::Active;
    if (piece.size && !writer.write(reply.data.bytes,piece.size)) return CdcFileError::Io;
    if (!piece.final) return CdcFileError::None;
    if (CdcCommandTransport::connection() != piece.session) return CdcFileError::Cancelled;
    return writer.finish() ? CdcFileError::None : CdcFileError::Io;
}

bool GpsStorageTask::closeCdcUpload() {
    if (!cdc_writer_) return true;
    SdAccessScope access(this);
    const bool ok = !cdc_writer_->writing() || cdc_writer_->abort();
    cdc_writer_->~Files();
    cdc_writer_ = nullptr;
    work().files().primary().returnNative();
    return ok;
}

CdcFileError GpsStorageTask::mutateCdcFile(const CdcFileMutation& request) {
    if (CdcCommandTransport::connection() != request.session) return CdcFileError::Cancelled;
    if (state_.card_state != CardState::Mounted) return CdcFileError::NoCard;
    auto* slot = work().files().tryAvailable();
    if (!slot || !initialized_ || has_read_ || work().mapBusy() || !gpsState().code_images_.map.available())
        return CdcFileError::Busy;

    const TemporaryPath path(request.path), target(request.target);
    SdAccessScope access(this);
    auto serviceLog = [&] {
        flushLog(false,false);
        return CdcCommandTransport::connection() != request.session;
    };
    if (serviceLog()) return CdcFileError::Cancelled;
    LogReadError outcome;
    {
        wifi::Files files(slot->borrowNative());
        files.attach(drive_);
        files.protectDataset(gpsState().selected_dataset_.id.c_str());
        outcome = changeDatasetFiles(files,request.change,path.c_str(),target.c_str(),
            [](void* context) { return (*static_cast<decltype(serviceLog)*>(context))(); }, &serviceLog);
    }
    slot->returnNative();
    switch (outcome) {
        case LogReadError::None: return CdcFileError::None;
        case LogReadError::Active: return CdcFileError::ReadOnly;
        case LogReadError::InvalidName: return CdcFileError::Invalid;
        default: return CdcFileError::Io;
    }
}

CdcFileResult GpsStorageTask::readCdcDataset(uint32_t session) {
    if (CdcCommandTransport::connection() != session) return {nullptr,CdcFileError::Cancelled};
    const auto& selected = gpsState().selected_dataset_;
    if (state_.card_state != CardState::Mounted || !selected.ready() || !selected.info.protocol_revision)
        return {nullptr,CdcFileError::DatasetUnavailable};
    auto* slot = work().files().tryAvailable();
    if (!slot || !initialized_) return {nullptr,CdcFileError::Busy};
    auto& screens = gpsState().screen_resources_;
    auto& memory = gpsState().code_images_.map;
    auto* loan = screens.beginFile(memory,false);
    if (!loan) return {nullptr,CdcFileError::Busy};

    auto& data = *new (&loan->dataset) CdcDatasetReply{};
    DatasetMetadata metadata;
    const auto directory = datasetDirectory(selected.id.view());
    readDatasetMetadataInto(directory.view(),state_.settings.language,selected.language,
        metadata,this,{data.title,sizeof(data.title)},data.available,{drive_,slot});
    if (metadata.error != DatasetError::None || std::string_view(metadata.language) != selected.language ||
        std::string_view(metadata.map) != selected.map_name || std::string_view(metadata.wordbook) != selected.wordbook_name) {
        endCdcFile();
        return {nullptr,CdcFileError::DatasetUnavailable};
    }
    data.id = selected.id;
    data.revision = selected.info.protocol_revision;
    std::memcpy(data.wordbook,selected.language,sizeof(data.wordbook));
    return {loan,CdcFileError::None};
}

CdcFileResult GpsStorageTask::readCdcFile(const CdcFileRequest& request) {
    if (state_.card_state != CardState::Mounted) return {nullptr,CdcFileError::NoCard};
    if (has_read_ || !initialized_) return {nullptr,CdcFileError::Busy};
    if (CdcCommandTransport::connection() != request.session) return {nullptr,CdcFileError::Cancelled};

    const auto path = managedPath(request.path);
    if (path.folder == ManagedFolder::Invalid || (request.list && !path.directory()))
        return {nullptr,CdcFileError::Invalid};
    auto& screens = gpsState().screen_resources_;
    auto& memory = gpsState().code_images_.map;
    auto* loan = screens.beginFile(memory,request.list);
    if (!loan) return {nullptr,CdcFileError::Busy};

    SdAccessScope access(this);
    const auto error = request.list ? listCdcFiles(request,path,*loan) : readCdcRange(request,path,*loan);
    if (error == CdcFileError::None) return {loan,error};
    endCdcFile();
    return {nullptr,error};
}

CdcFileError GpsStorageTask::listCdcFiles(const CdcFileRequest& request, const ManagedPath& path,
                                         CdcFileReply& reply) {
    reply.log_list = path.folder == ManagedFolder::Logs;
    if (const auto child = managedChild(path.folder,0); !child.empty()) {
        for (uint32_t i = request.offset; !managedChild(path.folder,i).empty(); ++i) {
            auto& entry = reply.list.entries[reply.size++];
            entry.index = i;
            entry.size = 0;
            entry.directory = true;
            const auto name = managedChild(path.folder,i);
            std::memcpy(entry.name,name.data(),name.size());
            entry.name[name.size()] = '\0';
        }
        return CdcFileError::None;
    }

    const auto native = fatFsPath(drive_,TemporaryPath({"/sd",request.path}).view());
    FF_DIR directory{};
    const auto opened = f_opendir(&directory,native.c_str());
    if (opened != FR_OK) return nativeCdcError(opened);
    CdcFileError result = CdcFileError::None;
    for (uint32_t index = 0;; ++index) {
        if (index % 8 == 0) {
            if (CdcCommandTransport::connection() != request.session) {
                result = CdcFileError::Cancelled;
                break;
            }
            flushLog(false,false);
        }
        FILINFO info{};
        const auto read = f_readdir(&directory,&info);
        if (read != FR_OK) { result = nativeCdcError(read); break; }
        if (!info.fname[0]) break;
        if (index < request.offset) continue;
        const bool folder = (info.fattrib & AM_DIR) != 0;
        const auto active = gpsState().log_.writer().retainedName();
        if (!listedEntry(path,info.fname,folder,active)) continue;
        if (reply.size == CdcFilePageSize) { reply.next = index; break; }
        auto& entry = reply.list.entries[reply.size++];
        entry.index = index;
        entry.size = info.fsize;
        if (reply.log_list)
            entry.version = logFileVersion(info.fsize,(uint32_t(info.fdate) << 16) | info.ftime);
        entry.directory = folder;
        const auto size = std::strlen(info.fname);
        std::memcpy(entry.name,info.fname,size+1);
    }
    return f_closedir(&directory) == FR_OK ? result : CdcFileError::Io;
}

CdcFileError GpsStorageTask::readCdcRange(const CdcFileRequest& request, const ManagedPath& path,
                                         CdcFileReply& reply) {
    if (!request.length ||
        (path.folder != ManagedFolder::Logs && path.folder != ManagedFolder::Export &&
         path.folder != ManagedFolder::Dataset)) return CdcFileError::Invalid;

    FILINFO info{};
    std::string_view name = path.name;
    if (request.index != CdcFileNoIndex) {
        if (!path.directory()) return CdcFileError::Invalid;
        const auto native = fatFsPath(drive_,TemporaryPath({"/sd",request.path}).view());
        FF_DIR directory{};
        const auto opened = f_opendir(&directory,native.c_str());
        if (opened != FR_OK) return nativeCdcError(opened);
        CdcFileError result = CdcFileError::None;
        for (uint32_t i = 0;; ++i) {
            if (i % 8 == 0) {
                if (CdcCommandTransport::connection() != request.session) {
                    result = CdcFileError::Cancelled;
                    break;
                }
                flushLog(false,false);
            }
            const auto read = f_readdir(&directory,&info);
            if (read != FR_OK) { result = nativeCdcError(read); break; }
            if (!info.fname[0]) { result = CdcFileError::NotFound; break; }
            if (i == request.index) break;
        }
        if (f_closedir(&directory) != FR_OK) return CdcFileError::Io;
        if (result != CdcFileError::None) return result;
        name = info.fname;
    }

    const auto& writer = gpsState().log_.writer();
    if (name.empty()) return CdcFileError::Invalid;
    if (path.folder == ManagedFolder::Logs && fatNameEqual(name,writer.retainedName())) return CdcFileError::Active;
    const TemporaryPath file_path({"/sd",request.path,path.directory()?"/":"",path.directory()?name:std::string_view{}});
    if (request.index == CdcFileNoIndex) {
        const auto status = f_stat(fatFsPath(drive_,file_path.view()).c_str(),&info);
        if (status != FR_OK) return nativeCdcError(status);
        name = info.fname;
    }
    if (!listedEntry(path,name,(info.fattrib & AM_DIR) != 0,writer.retainedName())) return CdcFileError::Invalid;
    if (request.offset > info.fsize) return CdcFileError::Range;
    reply.total = std::min<uint32_t>(request.length,info.fsize-request.offset);
    reply.eof = request.offset + reply.total == info.fsize;
    if (!reply.total) return CdcFileError::None;

    // Map and local log reads share the primary slot. The map reservation
    // keeps them out until CDC returns it. Recording owns a separate handle.
    auto* slot = reply.total <= CdcFileRange ? work().files().tryAvailable() : &work().files().primary();
    if (!slot || slot->inUse()) return CdcFileError::Busy;
    return beginCdcRange(file_path.view(),request.offset,reply,*slot);
}

CdcFileError GpsStorageTask::beginCdcRange(FileReadPath path, uint32_t offset, CdcFileReply& reply, ReadFileSlot& slot) {
    auto& file = cdc_reader_.emplace(drive_,&slot);
    const auto opened = file.openNativeRead(path);
    if (opened != FR_OK) return nativeCdcError(opened);
    if (!file.seek(offset)) return CdcFileError::Io;
    return startCdcChunks(reply);
}

CdcFileError GpsStorageTask::startCdcChunks(CdcFileReply& reply) {
    cdc_remaining_ = reply.total;
    reply.size = std::min<uint32_t>(CdcFileRange,cdc_remaining_);
    return fillCdcChunk(reply.data.bytes,reply.size);
}

CdcFileError GpsStorageTask::fillCdcChunk(uint8_t* target, uint16_t size) {
    if (!cdc_reader_->read(target,size)) {
        cdc_reader_.reset();
        return CdcFileError::Io;
    }
    cdc_remaining_ -= size;
    if (cdc_remaining_) return CdcFileError::None;
    const bool closed = cdc_reader_->close();
    cdc_reader_.reset();
    return closed ? CdcFileError::None : CdcFileError::Io;
}

CdcFileChunkResult GpsStorageTask::continueCdcFile(const CdcFileRefill& request) {
    if (CdcCommandTransport::connection() != request.session) return {0,CdcFileError::Cancelled};
    auto& memory = gpsState().code_images_.map;
    if (!memory.sendingFile()) return {0,CdcFileError::Io};
    auto& reply = memory.file();
    if (reply.detail == CdcDetail::Grid || reply.detail == CdcDetail::Batch || reply.detail == CdcDetail::Names) {
        auto* slot = work().files().tryAvailable();
        if (!slot) return {0,CdcFileError::Busy};
        if (reply.detail != CdcDetail::Grid) ++reply.places.index;
        beginSdAccess(false);
        const auto error = nextCdcMap(reply,*slot);
        sdEnd();
        return {reply.size,error};
    }
    if (!cdc_reader_) return {0,CdcFileError::Io};
    const auto size = static_cast<uint16_t>(std::min<uint32_t>(CdcFileRange,cdc_remaining_));
    if (request.offset > CdcFileBufferBytes - size) return {0,CdcFileError::Invalid};
    // The App can run during this read. Publish one access notification, so
    // starting the read does not force a second synchronous UI update.
    beginSdAccess(false);
    const auto error = fillCdcChunk(reply.data.bytes+request.offset,size);
    sdEnd();
    return {size,error};
}

} // namespace geoputer
