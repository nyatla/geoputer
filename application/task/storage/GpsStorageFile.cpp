#include "GpsStorageTask.h"
#include "../../utils/CdcCommandTransport.h"
#include <algorithm>
#include <cstring>

namespace geoputer {
namespace {

CdcFileError fileError(FRESULT error) {
    if (error == FR_NO_FILE || error == FR_NO_PATH) return CdcFileError::NotFound;
    if (error == FR_NOT_READY || error == FR_INVALID_DRIVE || error == FR_NOT_ENABLED ||
        error == FR_NO_FILESYSTEM) return CdcFileError::NoCard;
    return CdcFileError::Io;
}

bool listedEntry(const ManagedPath& path, std::string_view name, bool directory,
                 std::string_view active) {
    if (path.folder == ManagedFolder::Datasets) return directory && DatasetId::valid(name);
    if (directory || !managedName(name)) return false;
    return path.folder != ManagedFolder::Logs || (validLogName(name.data()) && !fatNameEqual(name,active));
}

} // namespace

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
    cdc_reader_.reset();
    screens.endFile(memory);
    return {nullptr,error};
}

CdcFileError GpsStorageTask::listCdcFiles(const CdcFileRequest& request, const ManagedPath& path,
                                         CdcFileReply& reply) {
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
    if (opened != FR_OK) return fileError(opened);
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
        if (read != FR_OK) { result = fileError(read); break; }
        if (!info.fname[0]) break;
        if (index < request.offset) continue;
        const bool folder = (info.fattrib & AM_DIR) != 0;
        const auto active = gpsState().log_.writer().retainedName();
        if (!listedEntry(path,info.fname,folder,active)) continue;
        if (reply.size == CdcFilePageSize) { reply.next = index; break; }
        auto& entry = reply.list.entries[reply.size++];
        entry.index = index;
        entry.size = info.fsize;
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
        if (opened != FR_OK) return fileError(opened);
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
            if (read != FR_OK) { result = fileError(read); break; }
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
        if (status != FR_OK) return fileError(status);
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
    auto& file = cdc_reader_.emplace(drive_,slot);
    const auto opened = file.openNativeRead(file_path.view());
    if (opened != FR_OK) return fileError(opened);
    if (!file.seek(request.offset)) return CdcFileError::Io;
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
    if (!cdc_reader_) return {0,CdcFileError::Io};
    const auto size = static_cast<uint16_t>(std::min<uint32_t>(CdcFileRange,cdc_remaining_));
    if (request.offset > CdcFileBufferBytes - size) return {0,CdcFileError::Invalid};
    auto& reply = gpsState().code_images_.map.file();
    // The App can run during this read. Publish one access notification, so
    // starting the read does not force a second synchronous UI update.
    beginSdAccess(false);
    const auto error = fillCdcChunk(reply.data.bytes+request.offset,size);
    sdEnd();
    return {size,error};
}

} // namespace geoputer
