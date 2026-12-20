#include "BleLogBrowser.h"

#include "../../utils/FatTime.h"
#include <algorithm>

namespace geoputer {
namespace {
bool datasetEntry(ManagedFolder folder, std::string_view name, bool directory) {
    return folder == ManagedFolder::Datasets ? directory && DatasetId::valid(name) : !directory && managedName(name);
}

bool validTransferName(std::string_view name, bool exported) {
    if (!validBleFileName(name)) return false;
    if (!exported) return validLogName(name.data());
    const auto dot = name.rfind('.');
    if (dot == name.npos) return false;
    const auto ext = name.substr(dot);
    return LogDirectory::equal(ext,".gpx",true) || LogDirectory::equal(ext,".kml",true) ||
           LogDirectory::equal(ext,".csv",true);
}
#ifdef ARDUINO_ARCH_ESP32
void fatFileInfo(const FILINFO& status, int8_t offset, BleLogFileInfo& info) {
    info.size_bytes = status.fsize;
    const uint32_t stamp = (uint32_t(status.fdate) << 16) | status.ftime;
    uint64_t utc;
    const auto seconds = (status.ftime & 31u) * 2u;
    if (stamp != FatUnknownTime && seconds < 60 &&
        localMinuteUtc({1980u + (status.fdate >> 9), (status.fdate >> 5) & 15u, status.fdate & 31u,
                        unsigned(status.ftime >> 11), (status.ftime >> 5) & 63u, 0},offset,utc))
        info.modified_utc_ms = utc + seconds * 1000u;
    info.version = (uint64_t(info.size_bytes) << 32) | stamp;
}
#else
LogReadError hostFileInfo(const struct stat& status, BleLogFileInfo& info) {
    if (status.st_size < 0 || uint64_t(status.st_size) > UINT32_MAX) return LogReadError::Io;
    info.size_bytes = static_cast<uint32_t>(status.st_size);
    info.version = (uint64_t(info.size_bytes) << 32) | static_cast<uint32_t>(status.st_mtime);
    if (status.st_mtime > 0) info.modified_utc_ms = uint64_t(status.st_mtime) * 1000;
    return LogReadError::None;
}
#endif
} // namespace

LogReadError BleLogBrowser::fileInfo(const LogDirectory& directory,const char* name,int8_t offset,
                                    BleLogFileInfo& info) {
    SdAccessScope access(observer_);
#ifdef ARDUINO_ARCH_ESP32
    FILINFO status{};
    const auto path = directory.path(name);
    const auto result = f_stat(fatFsPath(drive_,path.view()).c_str(),&status);
    if (result == FR_NO_FILE || result == FR_NO_PATH) return LogReadError::NotFound;
    if (result == FR_NOT_READY || result == FR_INVALID_DRIVE || result == FR_NOT_ENABLED ||
        result == FR_NO_FILESYSTEM) return LogReadError::NoCard;
    if (result != FR_OK) return LogReadError::Io;
    if (status.fattrib & AM_DIR) return LogReadError::InvalidName;
    fatFileInfo(status,offset,info);
    return LogReadError::None;
#else
    (void)offset;
    struct stat status{};
    if (directory.stat(name,status)) return errno == ENOENT ? LogReadError::NotFound : LogReadError::Io;
    if (!S_ISREG(status.st_mode)) return LogReadError::InvalidName;
    return hostFileInfo(status,info);
#endif
}

bool BleLogBrowser::begin(const BleLogBrowseRequest& request, LogWriter& writer, LogReadError& error) {
    if (request.transfer_entry) *request.transfer_entry = {};
    else *request.log = {};
    if (!reader_.releaseForReuse()) {
        error = LogReadError::Io;
        return false;
    }
    utc_offset_hours_ = request.utc_offset_hours;
    if (request.kind == BleLogBrowseKind::TransferList) return beginTransferList(request,writer,error);
    if (request.kind == BleLogBrowseKind::TransferListNext) {
        if (list_open_) return true;
        error = LogReadError::Io;
        return false;
    }
    if (request.kind == BleLogBrowseKind::List) {
        if (!request.limit || request.limit > BleLogPageSize) {
            error = LogReadError::Range;
            return false;
        }
        if (request.folder == ManagedFolder::Root || request.folder == ManagedFolder::Geoputer) {
            unsigned i = 0;
            while (request.name[0] && !managedChild(request.folder,i).empty() &&
                   managedChild(request.folder,i) != request.name) ++i;
            if (request.name[0] && !managedChild(request.folder,i).empty()) ++i;
            for (auto name = managedChild(request.folder,i); !name.empty(); name = managedChild(request.folder,++i)) {
                auto& reply = *request.log;
                if (reply.count == request.limit) { reply.has_older = true; break; }
                auto& file = reply.files[reply.count++];
                std::memcpy(file.name,name.data(),name.size());
                file.directory = true;
            }
            return false;
        }
        if (request.name[0] &&
            !(request.folder == ManagedFolder::Datasets ? DatasetId::valid(std::string_view(request.name)) :
              request.folder == ManagedFolder::Dataset ? managedName(request.name) :
              request.exported ? validBleFileName(request.name) : validLogName(request.name))) {
            error = LogReadError::InvalidName;
            return false;
        }
        const bool opened = openList(listPath(request).view(),error);
        if (!opened && error == LogReadError::None &&
            (request.folder == ManagedFolder::Dataset || request.folder == ManagedFolder::Datasets)) error = LogReadError::NotFound;
        return opened;
    }
    LogReadRequest read{};
    read.kind = LogReadKind::Point;
    read.start = request.index;
    std::memcpy(read.name,request.name,sizeof(read.name));
    if (!validLogName(read.name)) error = LogReadError::InvalidName;
    else if (writer.matches(directory_,read.name,true)) error = LogReadError::Active;
    else {
        BleLogFileInfo info;
        error = fileInfo(directory_,read.name,request.utc_offset_hours,info);
        if (error == LogReadError::None && info.version != request.version)
            error = LogReadError::Changed;
    }
    if (error != LogReadError::None) return false;
    if (reader_.begin(read)) return true;
    error = LogReadError::Io;
    return false;
}

bool BleLogBrowser::step(const BleLogBrowseRequest& request, LogWriter& writer, bool cancelled, LogReadError& error) {
    if (request.transfer_entry) return stepTransferList(writer,cancelled,*request.transfer_entry,error);
    if (request.kind == BleLogBrowseKind::List) return stepList(request,writer,cancelled,error);
    if (cancelled) reader_.cancel();
    else if (!reader_.step(&writer)) return false;
    const auto& result = reader_.result();
    error = result.error;
    if (error == LogReadError::None)
        std::memcpy(request.log->record,result.data.records[0],sizeof(request.log->record));
    return true;
}

bool BleLogBrowser::beginTransferList(const BleLogBrowseRequest& request, LogWriter& writer, LogReadError& error) {
    transfer_exported_ = request.exported;
    transfer_folder_ = request.folder;
    if (!openList(listPath(request).view(),error)) {
        if (error == LogReadError::None &&
            (request.folder == ManagedFolder::Dataset || request.folder == ManagedFolder::Datasets)) error = LogReadError::NotFound;
        return false;
    }
    transfer_total_ = transfer_remaining_ = 0;
    const auto excluded = transfer_exported_ || transfer_folder_ == ManagedFolder::Dataset ||
        transfer_folder_ == ManagedFolder::Datasets ? std::string_view{} : writer.retainedName();
    if (!excluded.empty()) std::memcpy(transfer_excluded_,excluded.data(),excluded.size());
    transfer_excluded_[excluded.size()] = '\0';
    transfer_counting_ = true;
    return true;
}

TemporaryPath BleLogBrowser::listPath(const BleLogBrowseRequest& request) const {
    if (request.folder == ManagedFolder::Datasets) return TemporaryPath(datasets_);
    if (request.folder == ManagedFolder::Dataset) return datasetDirectory(request.dataset.view(), datasets_);
    return TemporaryPath(request.exported ? exports_.root() : directory_.root());
}

bool BleLogBrowser::openList(std::string_view directory, LogReadError& error) {
    SdAccessScope access(observer_);
#ifdef ARDUINO_ARCH_ESP32
    const auto path = fatFsPath(drive_,directory);
    const auto status = f_opendir(&list_,path.c_str());
    if (status != FR_OK) {
        if (status != FR_NO_PATH && status != FR_NO_FILE) error = LogReadError::Io;
        return false;
    }
#else
    list_ = opendir(TemporaryPath(directory).c_str());
    if (!list_) {
        if (errno != ENOENT) error = LogReadError::Io;
        return false;
    }
#endif
    list_open_ = true;
    return true;
}

void BleLogBrowser::closeList() {
    if (!list_open_) return;
    SdAccessScope access(observer_);
#ifdef ARDUINO_ARCH_ESP32
    f_closedir(&list_);
#else
    closedir(list_);
    list_ = nullptr;
#endif
    list_open_ = false;
}

bool BleLogBrowser::stepTransferList(LogWriter& writer, bool cancelled, BleTransferListEntry& reply, LogReadError& error) {
    if (cancelled) {
        error = LogReadError::Cancelled;
        closeList();
        return true;
    }
    SdAccessScope access(observer_);
    const auto& directory = transfer_exported_ ? exports_ : directory_;
    // Limit directory reads per turn so logging can flush between batches.
    for (unsigned scanned = 0; scanned < 10; ++scanned) {
#ifdef ARDUINO_ARCH_ESP32
        FILINFO entry{};
        const auto status = f_readdir(&list_,&entry);
        if (status != FR_OK) {
            error = LogReadError::Io;
            break;
        }
        const std::string_view name(entry.fname);
        const bool end = name.empty();
        const bool is_directory = entry.fattrib & AM_DIR;
#else
        errno = 0;
        const auto* entry = readdir(list_);
        if (!entry && errno) {
            error = LogReadError::Io;
            break;
        }
        const auto name = entry ? std::string_view(entry->d_name) : std::string_view{};
        const bool end = !entry;
        const bool is_directory = entry && entry->d_type == DT_DIR;
#endif
        if (end) {
            if (!transfer_counting_) error = LogReadError::Changed;
            if (!transfer_counting_ || !transfer_total_) {
                reply.total = transfer_total_;
                closeList();
                return true;
            }
            // The wire format requires the total in every entry.
#ifdef ARDUINO_ARCH_ESP32
            if (f_readdir(&list_,nullptr) != FR_OK) {
                error = LogReadError::Io;
                break;
            }
#else
            rewinddir(list_);
#endif
            transfer_remaining_ = transfer_total_;
            transfer_counting_ = false;
            continue;
        }
        const bool datasets = transfer_folder_ == ManagedFolder::Dataset || transfer_folder_ == ManagedFolder::Datasets;
        if (datasets ? !datasetEntry(transfer_folder_,name,is_directory) :
            is_directory || !validTransferName(name,transfer_exported_) ||
            (!transfer_exported_ && (LogDirectory::equal(name,transfer_excluded_,true) ||
                                     writer.matches(directory,name,true)))) continue;
        BleLogFileInfo info{};
#ifdef ARDUINO_ARCH_ESP32
        if (!datasets && !transfer_exported_ && entry.fsize < LogHeaderBytes) continue;
        if (!transfer_counting_) fatFileInfo(entry,utc_offset_hours_,info);
#else
        struct stat status{};
        if (datasets ? fstatat(dirfd(list_),name.data(),&status,AT_SYMLINK_NOFOLLOW) : directory.stat(name,status)) {
            error = LogReadError::Io;
            break;
        }
        if ((!S_ISREG(status.st_mode) && !is_directory) ||
            (!datasets && !transfer_exported_ && status.st_size < static_cast<off_t>(LogHeaderBytes))) continue;
        if (!transfer_counting_) {
            error = hostFileInfo(status,info);
            if (error != LogReadError::None) break;
        }
#endif
        if (transfer_counting_) {
            ++transfer_total_;
            continue;
        }
        std::memcpy(reply.name,name.data(),name.size());
        reply.modified_utc_ms = info.modified_utc_ms;
        reply.size_bytes = info.size_bytes;
        reply.total = transfer_total_;
        reply.directory = is_directory;
        if (!--transfer_remaining_) closeList();
        return true;
    }
    if (error == LogReadError::None) return false;
    reply.total = transfer_total_;
    closeList();
    return true;
}

bool BleLogBrowser::stepList(const BleLogBrowseRequest& request, LogWriter& writer, bool cancelled, LogReadError& error) {
    SdAccessScope access(observer_);
    if (cancelled) {
        error = LogReadError::Cancelled;
        closeList();
        return true;
    }
    const auto& directory = request.exported ? exports_ : directory_;
    auto& reply = *request.log;
    const bool datasets = request.folder == ManagedFolder::Dataset || request.folder == ManagedFolder::Datasets;
    const auto compare = [plain = request.exported || datasets](const char* a, const char* b) {
        return plain ? std::strcmp(a,b) : compareLogNames(a,b);
    };
    for (unsigned scanned=0; scanned<10; ++scanned) {
#ifdef ARDUINO_ARCH_ESP32
        FILINFO status{};
        if (f_readdir(&list_,&status) != FR_OK) error = LogReadError::Io;
        const auto* name = status.fname;
        const bool is_directory = status.fattrib & AM_DIR;
#else
        errno = 0;
        const auto* entry = readdir(list_);
        if (!entry && errno) error = LogReadError::Io;
        const auto* name = entry ? entry->d_name : "";
        const bool is_directory = entry && entry->d_type == DT_DIR;
#endif
        if (error != LogReadError::None || !name[0]) {
            closeList();
            if (error == LogReadError::None && !request.exported && !datasets) {
                for (unsigned i=0; i<reply.count; ++i) {
                    auto& file = reply.files[i];
                    file.readable = file.size_bytes >= LogHeaderBytes && !writer.matches(directory,file.name,true);
                }
            }
            return true;
        }
        if ((datasets ? !datasetEntry(request.folder,name,is_directory) :
             is_directory || !(request.folder == ManagedFolder::Export ? validTransferName(name,true) :
                               request.exported ? validBleFileName(name) : validLogName(name))) ||
            (request.name[0] && compare(name,request.name) >= 0)) continue;
        if (!datasets && !directory.fits(name)) {
            error = LogReadError::Range;
            closeList();
            return true;
        }
#ifndef ARDUINO_ARCH_ESP32
        struct stat status{};
        if (datasets ? fstatat(dirfd(list_),name,&status,AT_SYMLINK_NOFOLLOW) : directory.stat(name,status)) {
            error = LogReadError::Io;
            closeList();
            return true;
        }
        if (!S_ISREG(status.st_mode) && !is_directory) continue;
#endif

        auto* end = reply.files + reply.count;
        auto* insert = std::find_if(reply.files,end,[&](const BleLogFileInfo& info) {
            return compare(name,info.name) > 0;
        });
        if (reply.count == request.limit) {
            reply.has_older = true;
            if (insert == end) continue;
            --end;
        } else ++reply.count;
        std::move_backward(insert,end,end+1);
        *insert = {};
        std::strcpy(insert->name,name);
#ifdef ARDUINO_ARCH_ESP32
        fatFileInfo(status,request.utc_offset_hours,*insert);
#else
        error = hostFileInfo(status,*insert);
        if (error != LogReadError::None) {
            closeList();
            return true;
        }
#endif
        insert->directory = is_directory;
        insert->readable = !is_directory && (request.exported || datasets);
    }
    return false;
}

LogReadError BleLogBrowser::openLog(const BleLogBrowseRequest& request,LogWriter& writer,
                                    BleLogMetadata& metadata) {
    closeBulk();
    if (!validLogName(request.name) || !directory_.fits(request.name)) return LogReadError::InvalidName;
    if (writer.matches(directory_,request.name,true)) return LogReadError::Active;
    BleLogFileInfo info;
    if (const auto error = fileInfo(directory_,request.name,0,info); error != LogReadError::None) return error;
    if (info.version != request.version) return LogReadError::Changed;
    if (info.size_bytes < LogHeaderBytes) return LogReadError::Header;
    if (!reader_.releaseForReuse()) return LogReadError::Io;

    SdAccessScope access(observer_);
    if (!bulk_.openRead(directory_.path(request.name).view())) return LogReadError::Io;
    uint64_t size = 0;
    if (!bulk_.size(size)) {
        bulk_.close();
        return LogReadError::Io;
    }
    if (size != info.size_bytes) {
        bulk_.close();
        return LogReadError::Changed;
    }
    if (!bulk_.read(request.bytes,LogHeaderBytes)) {
        bulk_.close();
        return LogReadError::Io;
    }
    if (!validLogHeader(request.bytes)) {
        bulk_.close();
        return LogReadError::Header;
    }
    metadata.started = logGet(request.bytes+24,8);
    metadata.records = (info.size_bytes-LogHeaderBytes)/LogRecordBytes;
    metadata.format = logGet(request.bytes+8,2);
    return LogReadError::None;
}

LogReadError BleLogBrowser::readLogInfo(const BleLogBrowseRequest& request,LogWriter& writer) {
    const auto error = openLog(request,writer,request.log->metadata);
    if (error != LogReadError::None) return error;
    SdAccessScope access(observer_);
    return bulk_.close() ? LogReadError::None : LogReadError::Io;
}

LogReadError BleLogBrowser::openRecords(const BleLogBrowseRequest& request,LogWriter& writer) {
    auto& out = *request.bulk;
    out = {};
    BleLogMetadata metadata;
    const auto error = openLog(request,writer,metadata);
    if (error != LogReadError::None) return error;
    if (!request.length || request.index > metadata.records) {
        closeBulk();
        return LogReadError::Range;
    }
    const auto count = std::min(request.length,metadata.records - request.index);
    out.total_bytes = count * LogRecordBytes;
    out.eof = request.index + count == metadata.records;
    {
        SdAccessScope access(observer_);
        if (!count) return bulk_.close() ? LogReadError::None : LogReadError::Io;
        const auto offset = LogHeaderBytes + request.index * LogRecordBytes;
        if (request.index && !bulk_.seek(offset)) {
            bulk_.close();
            return LogReadError::Io;
        }
    }
    bulk_remaining_ = out.total_bytes;
    return readBulk(out,request.bytes);
}

LogReadError BleLogBrowser::openFile(const BleLogBrowseRequest& request,LogWriter& writer) {
    auto& out = *request.bulk;
    out = {};
    const bool dataset = request.folder == ManagedFolder::Dataset;
    const auto directory_path = dataset ? datasetDirectory(request.dataset.view(), datasets_) : TemporaryPath();
    const LogDirectory dataset_directory(directory_path.view());
    const auto& directory = dataset ? dataset_directory : request.exported ? exports_ : directory_;
    const bool streaming = request.kind == BleLogBrowseKind::FileStream;
    const std::string_view name(request.name,strnlen(request.name,sizeof(request.name)));
    const auto valid = dataset ? managedName(name) :
        streaming || request.folder == ManagedFolder::Export ? validTransferName(name,request.exported) :
        request.exported ? validBleFileName(name) : validLogName(request.name);
    if (!valid || !directory.fits(request.name)) return LogReadError::InvalidName;
    if (!dataset && !request.exported && writer.matches(directory,request.name,true)) return LogReadError::Active;
    BleLogFileInfo info;
    if (const auto error = fileInfo(directory,request.name,0,info); error != LogReadError::None) return error;
    if (!streaming && info.version != request.version) return LogReadError::Changed;
    if (streaming && !dataset && !request.exported && info.size_bytes < LogHeaderBytes) return LogReadError::Header;
    if (!request.length || request.index > info.size_bytes) return LogReadError::Range;

    const auto range = std::min(request.length,info.size_bytes - request.index);
    out.total_bytes = streaming ? info.size_bytes : range;
    out.eof = request.index + range == info.size_bytes;
    if (!range) return LogReadError::None;
    return openRange(directory.path(request.name).view(),request.index,range,out,request.bytes);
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
