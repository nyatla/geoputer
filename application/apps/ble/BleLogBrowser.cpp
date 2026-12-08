#include "BleLogBrowser.h"

#include "../../utils/FatTime.h"
#include <algorithm>

namespace geoputer {

LogReadError BleLogBrowser::fileInfo(const LogDirectory& directory,const char* name,int8_t offset,
                                    BleLogFileInfo& info) {
    SdAccessScope access(observer_);
    uint32_t stamp;
#ifdef ARDUINO_ARCH_ESP32
    FILINFO status{};
    const auto path = directory.path(name);
    const auto result = f_stat(fatFsPath(drive_,path.view()).c_str(),&status);
    if (result == FR_NO_FILE || result == FR_NO_PATH) return LogReadError::NotFound;
    if (result == FR_NOT_READY || result == FR_INVALID_DRIVE || result == FR_NOT_ENABLED ||
        result == FR_NO_FILESYSTEM) return LogReadError::NoCard;
    if (result != FR_OK) return LogReadError::Io;
    if (status.fattrib & AM_DIR) return LogReadError::InvalidName;
    info.size_bytes = status.fsize;
    stamp = (uint32_t(status.fdate) << 16) | status.ftime;
    uint64_t utc;
    const auto seconds = (status.ftime & 31u) * 2u;
    if (stamp != FatUnknownTime && seconds < 60 &&
        localMinuteUtc({1980u + (status.fdate >> 9), (status.fdate >> 5) & 15u, status.fdate & 31u,
                        unsigned(status.ftime >> 11), (status.ftime >> 5) & 63u, 0},offset,utc))
        info.modified_utc_ms = utc + seconds * 1000u;
#else
    (void)offset;
    struct stat status{};
    if (directory.stat(name,status)) return errno == ENOENT ? LogReadError::NotFound : LogReadError::Io;
    if (!S_ISREG(status.st_mode)) return LogReadError::InvalidName;
    if (status.st_size < 0 || uint64_t(status.st_size) > UINT32_MAX) return LogReadError::Io;
    info.size_bytes = static_cast<uint32_t>(status.st_size);
    stamp = static_cast<uint32_t>(status.st_mtime);
    if (status.st_mtime > 0) info.modified_utc_ms = uint64_t(status.st_mtime) * 1000;
#endif
    info.version = (uint64_t(info.size_bytes) << 32) | stamp;
    return LogReadError::None;
}

bool BleLogBrowser::begin(const BleLogBrowseRequest& request, LogWriter& writer) {
    reply_ = {};
    if (!reader_.releaseForReuse()) {
        reply_.error = LogReadError::Io;
        return false;
    }
    utc_offset_hours_ = request.utc_offset_hours;
    LogReadRequest read{};
    if (request.kind == BleLogBrowseKind::List) {
        if (!request.limit || request.limit > BleLogPageSize) {
            reply_.error = LogReadError::Range;
            return false;
        }
        if (request.exported) return beginExportList(request);
        if (request.name[0] && !validLogName(request.name)) {
            reply_.error = LogReadError::InvalidName;
            return false;
        }
        read.kind = LogReadKind::List;
        read.count = request.limit;
        read.direction = request.name[0] ? LogListDirection::Older : LogListDirection::Newest;
        std::memcpy(read.anchor,request.name,sizeof(read.anchor));
    } else {
        read.kind = LogReadKind::Point;
        read.start = request.index;
        std::memcpy(read.name,request.name,sizeof(read.name));
        if (!validLogName(request.name)) reply_.error = LogReadError::InvalidName;
        else if (writer.matches(directory_,read.name,true)) reply_.error = LogReadError::Active;
        else {
            BleLogFileInfo info;
            reply_.error = fileInfo(directory_,read.name,request.utc_offset_hours,info);
            if (reply_.error == LogReadError::None && info.version != request.version)
                reply_.error = LogReadError::Changed;
        }
        if (reply_.error != LogReadError::None) return false;
    }
    if (reader_.begin(read)) return true;
    reply_.error = LogReadError::Io;
    return false;
}

bool BleLogBrowser::step(LogWriter& writer, bool cancelled) {
    if (export_list_) return stepExportList(cancelled);
    if (cancelled) reader_.cancel();
    else if (!reader_.step(&writer)) return false;
    const auto& result = reader_.result();
    reply_.error = result.error;
    if (reply_.error != LogReadError::None) return true;
    if (result.request.kind == LogReadKind::Point) {
        std::memcpy(reply_.record,result.data.records[0],sizeof(reply_.record));
        return true;
    }
    reply_.count = result.count;
    reply_.has_older = result.has_older;
    for (unsigned i=0; i<reply_.count; ++i) {
        auto& entry = reply_.files[i];
        std::memcpy(entry.name,result.data.list.names[i],sizeof(entry.name));
        reply_.error = fileInfo(directory_,entry.name,utc_offset_hours_,entry);
        if (reply_.error != LogReadError::None) return true;
        entry.readable = entry.size_bytes >= LogHeaderBytes && !writer.matches(directory_,entry.name,true);
    }
    return true;
}

bool BleLogBrowser::beginExportList(const BleLogBrowseRequest& request) {
    if (request.name[0] && !validBleFileName({request.name,strnlen(request.name,sizeof(request.name))})) {
        reply_.error = LogReadError::InvalidName;
        return false;
    }
    SdAccessScope access(observer_);
    errno = 0;
    export_list_ = exports_.open();
    if (!export_list_) {
        if (errno != ENOENT) reply_.error = LogReadError::Io;
        return false;
    }
    std::memcpy(export_cursor_,request.name,sizeof(export_cursor_));
    export_limit_ = request.limit;
    return true;
}

void BleLogBrowser::closeExportList() {
    if (!export_list_) return;
    SdAccessScope access(observer_);
    closedir(export_list_);
    export_list_ = nullptr;
}

bool BleLogBrowser::stepExportList(bool cancelled) {
    SdAccessScope access(observer_);
    if (cancelled) {
        reply_.error = LogReadError::Cancelled;
        closeExportList();
        return true;
    }
    for (unsigned scanned=0; scanned<10; ++scanned) {
        errno = 0;
        const auto* entry = readdir(export_list_);
        if (!entry) {
            if (errno) reply_.error = LogReadError::Io;
            closeExportList();
            for (unsigned i=0; reply_.error == LogReadError::None && i<reply_.count; ++i) {
                auto& info = reply_.files[i];
                reply_.error = fileInfo(exports_,info.name,utc_offset_hours_,info);
                info.readable = reply_.error == LogReadError::None;
            }
            return true;
        }
        const char* name = entry->d_name;
        if (!validBleFileName(name) || (export_cursor_[0] && std::strcmp(name,export_cursor_) >= 0)) continue;
        if (entry->d_type != DT_REG) {
            if (entry->d_type != DT_UNKNOWN) continue;
            struct stat status{};
            if (exports_.stat(name,status)) {
                reply_.error = LogReadError::Io;
                closeExportList();
                return true;
            }
            if (!S_ISREG(status.st_mode)) continue;
        }

        auto* end = reply_.files + reply_.count;
        auto* insert = std::find_if(reply_.files,end,[&](const BleLogFileInfo& info) {
            return std::strcmp(name,info.name) > 0;
        });
        if (reply_.count == export_limit_) {
            reply_.has_older = true;
            if (insert == end) continue;
            --end;
        } else ++reply_.count;
        std::move_backward(insert,end,end+1);
        std::strcpy(insert->name,name);
    }
    return false;
}

LogReadError BleLogBrowser::openFile(const BleLogBrowseRequest& request,LogWriter& writer) {
    auto& out = *request.bulk;
    out = {};
    const auto& directory = request.exported ? exports_ : directory_;
    const auto valid = request.exported
        ? validBleFileName({request.name,strnlen(request.name,sizeof(request.name))})
        : validLogName(request.name);
    if (!valid || !directory.fits(request.name)) return LogReadError::InvalidName;
    if (!request.exported && writer.matches(directory,request.name,true)) return LogReadError::Active;
    BleLogFileInfo info;
    if (const auto error = fileInfo(directory,request.name,0,info); error != LogReadError::None) return error;
    if (info.version != request.version) return LogReadError::Changed;
    if (!request.length || request.index > info.size_bytes) return LogReadError::Range;

    out.total_bytes = std::min(request.length,info.size_bytes - request.index);
    out.eof = request.index + out.total_bytes == info.size_bytes;
    if (!out.total_bytes) return LogReadError::None;
    return openRange(directory.path(request.name).view(),request.index,out.total_bytes,out,request.bytes);
}

LogReadError BleLogBrowser::openRange(FileReadPath path,uint32_t offset,uint32_t length,
                                     BleBulkTransfer& out,uint8_t* bytes) {
    closeBulk();
    if (!reader_.releaseForReuse()) return LogReadError::Io;
    {
        SdAccessScope access(observer_);
        uint64_t size = 0;
        if (!bulk_.openRead(path) || !bulk_.size(size) || uint64_t(offset) + length > size ||
            !bulk_.seek(offset)) {
            closeBulk();
            return LogReadError::Io;
        }
    }
    bulk_remaining_ = length;
    return readBulk(out,bytes);
}

LogReadError BleLogBrowser::readBulk(BleBulkTransfer& out,uint8_t* bytes) {
    out.chunk_bytes = 0;
    if (!bulk_.opened() || !bulk_remaining_) return LogReadError::Io;
    SdAccessScope access(observer_);
    const uint16_t count = std::min<uint32_t>(bulk_remaining_,BleBulkChunkBytes);
    if (!bulk_.read(bytes,count)) {
        closeBulk();
        return LogReadError::Io;
    }
    bulk_remaining_ -= count;
    if (!bulk_remaining_ && !bulk_.close()) return LogReadError::Io;
    out.chunk_bytes = count;
    return LogReadError::None;
}

void BleLogBrowser::closeBulk() {
    if (bulk_.opened()) {
        SdAccessScope access(observer_);
        bulk_.close();
    }
    bulk_remaining_ = 0;
}

} // namespace geoputer
