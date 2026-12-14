#include "FileTransfer.h"
#include "BleRecorder.h"

namespace geoputer::ble {
using namespace file_transfer;
namespace {
constexpr uint32_t TransferIdleMs = 15'000;
}

void FileTransfer::poll(FileTransferService& service, BleRecorder& storage, uint8_t* bytes,
                        bool nus_busy, int8_t utc_offset_hours, uint32_t now) {
    const auto current = service.session();
    if (current != session_) {
        release(storage);
        session_ = current;
        connection_ = service.connection(current);
    }
    if ((owns_storage_ || frame_size_) && now - progress_ >= TransferIdleMs) {
        if (sending()) service.close(session_);
        release(storage);
    }
    if (pending_ != Pending::None) {
        complete(storage);
        return;
    }
    if (!session_) return;
    if (frame_size_ || read_left_) {
        send(service,storage,bytes,now);
        return;
    }
    Command command;
    if (!service.receive(session_,command)) return;
    progress_ = now;
    execute(command,storage,bytes,nus_busy,utc_offset_hours);
}

void FileTransfer::execute(const Command& command, BleRecorder& storage,
                           uint8_t* bytes, bool nus_busy, int8_t utc_offset_hours) {
    if (command.op == Op::ReadNext) {
        if (!waiting_read_ || !command.length || command.offset > bulk_.total_bytes) {
            release(storage);
            file_offset_ = command.offset;
            queueRead(Status::Error);
            return;
        }
        waiting_read_ = false;
        wanted_ = command.length;
        file_offset_ = command.offset;
        const auto cache_end = cache_offset_ + bulk_.chunk_bytes;
        if (file_offset_ == bulk_.total_bytes ||
            (file_offset_ >= cache_offset_ && file_offset_ < cache_end)) {
            queueRead(Status::Ok);
        } else if (file_offset_ == cache_end) {
            BleLogBrowseRequest work{};
            work.kind = BleLogBrowseKind::BulkNext;
            work.bulk = &bulk_;
            work.bytes = bytes;
            cache_offset_ = file_offset_;
            if (!submit(storage,work,Pending::Read)) queueRead(Status::Error);
        } else {
            openFile(storage,bytes);
        }
        return;
    }

    // A new command supersedes an abandoned read transaction.
    release(storage);
    const auto path = parsePath(command);
    if (command.op == Op::List) {
        list_index_ = list_total_ = 0;
        if (path.kind == Path::Kind::Root) {
            list_total_ = 2;
            after_send_ = AfterSend::Root;
            queueList(Status::Ok,"logs",true);
        } else if (!nus_busy && path.kind == Path::Kind::Directory) {
            utc_offset_hours_ = utc_offset_hours;
            BleLogBrowseRequest work{};
            work.kind = BleLogBrowseKind::TransferList;
            work.exported = path.exported;
            work.utc_offset_hours = utc_offset_hours_;
            if (!submit(storage,work,Pending::List)) queueList(Status::Error);
        } else queueList(Status::Error);
    } else if (command.op == Op::Read) {
        file_offset_ = command.offset;
        wanted_ = command.length;
        if (!nus_busy && path.kind == Path::Kind::File && wanted_) {
            std::memcpy(file_name_,path.name.data(),path.name.size());
            file_name_[path.name.size()] = '\0';
            exported_ = path.exported;
            openFile(storage,bytes);
        } else queueRead(Status::Error);
    } else {
        frame_size_ = readOnlyReply(frame_.data(),command);
    }
}

bool FileTransfer::submit(BleRecorder& storage, BleLogBrowseRequest& work, Pending pending) {
    work.connection = connection_;
    if (!connection_ || !storage.browse(work)) return false;
    owns_storage_ = true;
    pending_ = pending;
    return true;
}

void FileTransfer::openFile(BleRecorder& storage, uint8_t* bytes) {
    BleLogBrowseRequest work{};
    work.kind = BleLogBrowseKind::FileStream;
    std::memcpy(work.name,file_name_,sizeof(work.name));
    work.exported = exported_;
    work.index = cache_offset_ = file_offset_;
    work.length = UINT32_MAX;
    work.bulk = &bulk_;
    work.bytes = bytes;
    if (!submit(storage,work,Pending::Read)) queueRead(Status::Error);
}

void FileTransfer::queueRead(Status status) {
    uint32_t length = 0;
    if (status == Status::Ok && file_offset_ < bulk_.total_bytes)
        length = std::min<uint32_t>(wanted_,bulk_.chunk_bytes - (file_offset_ - cache_offset_));
    readHeader(frame_.data(),status,file_offset_,status == Status::Ok ? bulk_.total_bytes : 0,length);
    frame_size_ = ReadHeaderBytes;
    read_left_ = length;
    after_send_ = status == Status::Ok ? AfterSend::Read : AfterSend::Done;
}

void FileTransfer::queueList(Status status, std::string_view name, bool directory,
                             uint64_t modified_ms, uint32_t size) {
    if (status != Status::Ok) {
        list_total_ = list_index_;
        after_send_ = AfterSend::Done;
    }
    frame_size_ = listEntry(frame_.data(),status,list_index_,list_total_,name,directory,modified_ms,size);
    ++list_index_;
}

void FileTransfer::complete(BleRecorder& storage) {
    BleLogBrowseReply result;
    if (!storage.browseResult(result)) return;
    const auto kind = pending_;
    pending_ = Pending::None;
    if (!owns_storage_) return;
    const auto status = result.error == LogReadError::None ? Status::Ok : Status::Error;
    if (kind == Pending::Read) {
        queueRead(status);
    } else if (status == Status::Ok && result.count) {
        list_total_ = result.total;
        after_send_ = AfterSend::List;
        const auto& file = result.files[0];
        queueList(Status::Ok,file.name,false,file.modified_utc_ms,file.size_bytes);
    } else {
        queueList(status);
    }
}

void FileTransfer::send(FileTransferService& service, BleRecorder& storage, const uint8_t* bytes, uint32_t now) {
    const auto limit = service.notifyLimit(session_);
    if (!limit) return;
    if (frame_size_) {
        const auto size = std::min(limit,frame_size_ - frame_pos_);
        if (after_send_ == AfterSend::Read && read_left_) {
            uint8_t packet[NotifyBytes];
            const auto first = std::min<size_t>(read_left_,limit - size);
            std::memcpy(packet,frame_.data(),size);
            std::memcpy(packet + size,bytes + (file_offset_ - cache_offset_),first);
            if (!service.send(session_,packet,size + first)) return;
            file_offset_ += first;
            read_left_ -= first;
        } else if (!service.send(session_,frame_.data() + frame_pos_,size)) return;
        frame_pos_ += size;
        if (frame_pos_ == frame_size_) frame_pos_ = frame_size_ = 0;
    } else {
        const auto size = std::min<size_t>(limit,read_left_);
        if (!service.send(session_,bytes + (file_offset_ - cache_offset_),size)) return;
        file_offset_ += size;
        read_left_ -= size;
    }
    progress_ = now;
    if (!frame_size_ && !read_left_) advance(storage);
}

void FileTransfer::advance(BleRecorder& storage) {
    switch (after_send_) {
        case AfterSend::Root:
            if (list_index_ < list_total_) {
                queueList(Status::Ok,"export",true);
                return;
            }
            break;
        case AfterSend::List:
            if (list_index_ < list_total_) {
                BleLogBrowseRequest work{};
                work.kind = BleLogBrowseKind::TransferListNext;
                work.utc_offset_hours = utc_offset_hours_;
                if (!submit(storage,work,Pending::List)) queueList(Status::Error);
                return;
            }
            break;
        case AfterSend::Read:
            if (file_offset_ < bulk_.total_bytes) {
                waiting_read_ = true;
                return;
            }
            release(storage);
            return;
        case AfterSend::Done:
            release(storage);
            return;
    }
    after_send_ = AfterSend::Done;
    queueList(Status::Ok);
}

void FileTransfer::release(BleRecorder& storage) {
    if (owns_storage_) storage.cancelBrowse();
    owns_storage_ = waiting_read_ = false;
    frame_pos_ = frame_size_ = read_left_ = 0;
    after_send_ = AfterSend::Done;
}

} // namespace geoputer::ble
