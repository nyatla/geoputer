#include "FileTransfer.h"
#include "BleRecorder.h"
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
#include "../../utils/SyncClientBase.h"
#include <esp_timer.h>
#endif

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
        if (sending() || uploading_) service.close(session_);
        service.grant(session_,nullptr,0);
        release(storage);
    }
    if (pending_ != Pending::None) {
        complete(service,storage,bytes);
        return;
    }
    if (!session_) return;
    if (frame_size_ || read_left_) {
        send(service,storage,bytes,now);
        return;
    }
    Command command;
    if (!service.receive(session_,command)) return;
    if (uploading_) service.grant(session_,nullptr,0);
    progress_ = now;
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    if (timing_.active && command.op == Op::ReadNext && waiting_read_ && command.length &&
        command.offset <= bulk().total_bytes) {
        timing_.received_us = service.receivedAtUs();
        timing_.handled_us = static_cast<uint32_t>(esp_timer_get_time());
        timing_.round_us += timing_.received_us - timing_.last_response_us;
    }
#endif
    execute(command,storage,bytes,nus_busy,utc_offset_hours);
}

void FileTransfer::execute(const Command& command, BleRecorder& storage,
                           uint8_t* bytes, bool nus_busy, int8_t utc_offset_hours) {
    if (command.op == Op::ReadNext) {
        if (!waiting_read_ || !command.length || command.offset > bulk().total_bytes) {
            release(storage);
            file_offset_ = command.offset;
            queueRead(Status::Error);
            return;
        }
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
        timing_.client_ms += taskTimeMs() - timing_.client_start_ms;
        if (!timing_.next_count) timing_.next_min = command.length;
        timing_.next_min = std::min(timing_.next_min,command.length);
        timing_.next_max = std::max(timing_.next_max,command.length);
        ++timing_.next_count;
#endif
        waiting_read_ = false;
        wanted_ = command.length;
        file_offset_ = command.offset;
        auto& transfer = std::get<BleBulkTransfer>(result_);
        const auto cache_end = cache_offset_ + transfer.chunk_bytes;
        if (file_offset_ == transfer.total_bytes ||
            (file_offset_ >= cache_offset_ && file_offset_ < cache_end)) {
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
            timing_.cache_reply = true;
#endif
            queueRead(Status::Ok);
        } else if (file_offset_ == cache_end) {
            BleLogBrowseRequest work{};
            work.kind = BleLogBrowseKind::BulkNext;
            work.bulk = &transfer;
            work.bytes = bytes;
            cache_offset_ = file_offset_;
            if (!submit(storage,work,Pending::Read)) queueRead(Status::Error);
        } else {
            openFile(storage,bytes);
        }
        return;
    }

    // Only the expected write chunk continues an upload.
    if (command.op != Op::WriteData) release(storage);
    const auto path = parsePath(command);
    if (command.op == Op::List) {
        list_index_ = list_total_ = 0;
        if (path.folder == ManagedFolder::Root || path.folder == ManagedFolder::Geoputer) {
            folder_ = path.folder;
            list_total_ = folder_ == ManagedFolder::Root ? 1 : 3;
            after_send_ = AfterSend::Root;
            queueList(Status::Ok,managedChild(folder_,0),true);
        } else if (!nus_busy && path.folder != ManagedFolder::Invalid && path.directory()) {
            utc_offset_hours_ = utc_offset_hours;
            BleLogBrowseRequest work{};
            work.kind = BleLogBrowseKind::TransferList;
            work.exported = path.folder == ManagedFolder::Export;
            work.folder = path.folder;
            work.dataset.assign(path.dataset);
            work.utc_offset_hours = utc_offset_hours_;
            if (!submit(storage,work,Pending::List)) queueList(Status::Error);
        } else queueList(Status::Error);
    } else if (command.op == Op::Read) {
        file_offset_ = command.offset;
        wanted_ = command.length;
        if (!nus_busy && path.folder != ManagedFolder::Invalid && !path.directory() && wanted_) {
            std::memcpy(file_name_,path.name.data(),path.name.size());
            file_name_[path.name.size()] = '\0';
            exported_ = path.folder == ManagedFolder::Export;
            folder_ = path.folder;
            dataset_.assign(path.dataset);
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
            timing_ = {};
            timing_.active = true;
            timing_.start_ms = taskTimeMs();
            timing_.initial_length = command.length;
#endif
            openFile(storage,bytes);
        } else queueRead(Status::Error);
    } else {
        mutate(command,storage,bytes,nus_busy);
    }
}

void FileTransfer::mutate(const Command& command, BleRecorder& storage, uint8_t* bytes, bool nus_busy) {
    using Operation = BleFileMutation::Operation;
    const auto reject = [&](Status status) {
        release(storage);
        frame_size_ = mutationReply(frame_.data(),command,status,command.offset);
    };
    if (command.path_truncated || nus_busy) return reject(Status::Error);
    const auto copy = [](std::string_view from, char (&to)[ManagedPathBytes]) {
        if (!from.empty() && from.back() == '/') from.remove_suffix(1);
        if (from.empty() || from.size() >= sizeof(to) || from.find('\0') != from.npos) return false;
        std::memcpy(to,from.data(),from.size());
        to[from.size()] = '\0';
        return true;
    };
    mutation_ = {};
    mutation_op_ = command.op;
    if (command.op == Op::WriteData) {
        if (!uploading_ || command.offset != upload_offset_ || !command.length ||
            command.length > upload_total_ - upload_offset_) return reject(Status::Error);
        mutation_.operation = Operation::Append;
        mutation_.bytes = bytes;
        mutation_.size = command.length;
        mutation_.offset = command.offset;
    } else {
        if (parsePath(command).folder != ManagedFolder::Dataset) return reject(Status::ReadOnly);
        if (!copy(command.pathView(),mutation_.path)) return reject(Status::Error);
        switch (command.op) {
            case Op::Mkdir: mutation_.operation = Operation::Mkdir; break;
            case Op::Delete: mutation_.operation = Operation::Remove; break;
            case Op::Move:
                if (managedPath(command.destination()).folder != ManagedFolder::Dataset) return reject(Status::ReadOnly);
                if (!copy(command.destination(),mutation_.target)) return reject(Status::Error);
                mutation_.operation = Operation::Move;
                break;
            case Op::Write:
                if (command.offset) return reject(Status::Error);
                upload_offset_ = 0;
                upload_total_ = mutation_.total = command.length;
                mutation_.operation = Operation::Begin;
                break;
            default: return reject(Status::Error);
        }
    }
    BleLogBrowseRequest work{};
    work.kind = BleLogBrowseKind::Mutation;
    work.mutation = &mutation_;
    work.upload_open = &upload_open_reply_;
    if (!submit(storage,work,Pending::Mutation)) reject(Status::Error);
}

bool FileTransfer::submit(BleRecorder& storage, BleLogBrowseRequest& work, Pending pending) {
    work.connection = connection_;
    if (pending == Pending::List) work.transfer_entry = &result_.emplace<BleTransferListEntry>();
    if (!connection_ || !storage.browse(work)) return false;
    owns_storage_ = true;
    pending_ = pending;
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    if (pending == Pending::Read) {
        ++timing_.fills;
        timing_.storage_start_ms = taskTimeMs();
    }
#endif
    return true;
}

void FileTransfer::openFile(BleRecorder& storage, uint8_t* bytes) {
    BleLogBrowseRequest work{};
    work.kind = BleLogBrowseKind::FileStream;
    std::memcpy(work.name,file_name_,sizeof(work.name));
    work.exported = exported_;
    work.folder = folder_;
    work.dataset = dataset_;
    work.index = cache_offset_ = file_offset_;
    work.length = UINT32_MAX;
    work.bulk = &result_.emplace<BleBulkTransfer>();
    work.bytes = bytes;
    if (!submit(storage,work,Pending::Read)) queueRead(Status::Error);
}

void FileTransfer::queueRead(Status status) {
    uint32_t length = 0;
    const auto total = status == Status::Ok ? bulk().total_bytes : 0;
    if (file_offset_ < total)
        length = std::min<uint32_t>(wanted_,bulk().chunk_bytes - (file_offset_ - cache_offset_));
    readHeader(frame_.data(),status,file_offset_,total,length);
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

void FileTransfer::complete(FileTransferService& service, BleRecorder& storage, uint8_t* bytes) {
    LogReadError error;
    if (!storage.browseResult(error)) return;
    const auto kind = pending_;
    pending_ = Pending::None;
    if (!owns_storage_) return;
    const auto status = error == LogReadError::None ? Status::Ok : Status::Error;
    if (kind == Pending::Mutation) {
        Command command{};
        command.op = mutation_op_;
        if (status == Status::Ok) upload_offset_ = mutation_.offset + mutation_.size;
        uploading_ = status == Status::Ok && upload_open_reply_;
        const auto free = uploading_ ? std::min<uint32_t>(upload_total_ - upload_offset_,BleBulkChunkBytes) : 0;
        service.grant(session_,uploading_ ? bytes : nullptr,free);
        frame_size_ = mutationReply(frame_.data(),command,
                                     error == LogReadError::Active ? Status::ReadOnly : status,upload_offset_,free);
        after_send_ = uploading_ ? AfterSend::Upload : AfterSend::Done;
    } else if (kind == Pending::Read) {
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
        timing_.storage_ms += taskTimeMs() - timing_.storage_start_ms;
#endif
        queueRead(status);
    } else {
        const auto& entry = std::get<BleTransferListEntry>(result_);
        if (status == Status::Ok && entry.name[0]) {
            list_total_ = entry.total;
            after_send_ = AfterSend::List;
            queueList(Status::Ok,entry.name,entry.directory,entry.modified_utc_ms,entry.size_bytes);
        } else queueList(status);
    }
}

void FileTransfer::send(FileTransferService& service, BleRecorder& storage, const uint8_t* bytes, uint32_t now) {
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    const auto limit = service.notifyLimit(session_,&timing_.mtu);
    const auto before = read_left_;
#else
    const auto limit = service.notifyLimit(session_);
#endif
    if (!limit) return;
    const auto send = [&](const uint8_t* data,size_t size) {
        const bool accepted = service.send(session_,data,size);
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
        if (timing_.active && !accepted) ++timing_.rejected;
#endif
        return accepted;
    };
    if (frame_size_) {
        const auto size = std::min(limit,frame_size_ - frame_pos_);
        if (after_send_ == AfterSend::Read && read_left_) {
            uint8_t packet[NotifyBytes];
            const auto first = std::min<size_t>(read_left_,limit - size);
            std::memcpy(packet,frame_.data(),size);
            std::memcpy(packet + size,bytes + (file_offset_ - cache_offset_),first);
            if (!send(packet,size + first)) return;
            file_offset_ += first;
            read_left_ -= first;
        } else if (!send(frame_.data() + frame_pos_,size)) return;
        frame_pos_ += size;
        if (frame_pos_ == frame_size_) frame_pos_ = frame_size_ = 0;
    } else {
        const auto size = std::min<size_t>(limit,read_left_);
        if (!send(bytes + (file_offset_ - cache_offset_),size)) return;
        file_offset_ += size;
        read_left_ -= size;
    }
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    if (timing_.active) {
        const auto queued_at = static_cast<uint32_t>(esp_timer_get_time());
        if (!timing_.notifications) {
            timing_.first_ms = now - timing_.start_ms;
            timing_.first_interval = service.connectionInterval(session_);
        }
        if (timing_.cache_reply) {
            const auto poll_us = timing_.handled_us - timing_.received_us;
            const auto reply_us = queued_at - timing_.handled_us;
            timing_.poll_us += poll_us;
            timing_.reply_us += reply_us;
            timing_.poll_max_us = std::max(timing_.poll_max_us,poll_us);
            timing_.reply_max_us = std::max(timing_.reply_max_us,reply_us);
            ++timing_.cache_hits;
            timing_.cache_reply = false;
        }
        if (!frame_size_ && !read_left_) {
            timing_.last_response_us = queued_at;
            if (after_send_ == AfterSend::Read && file_offset_ == bulk().total_bytes)
                timing_.last_interval = service.connectionInterval(session_);
        }
        ++timing_.notifications;
        timing_.bytes += before - read_left_;
    }
#endif
    progress_ = now;
    if (!frame_size_ && !read_left_) advance(storage);
}

void FileTransfer::advance(BleRecorder& storage) {
    switch (after_send_) {
        case AfterSend::Root:
            if (list_index_ < list_total_) {
                queueList(Status::Ok,managedChild(folder_,list_index_),true);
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
            if (file_offset_ < bulk().total_bytes) {
                waiting_read_ = true;
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
                timing_.client_start_ms = taskTimeMs();
#endif
                return;
            }
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
            timing_.complete = true;
#endif
            release(storage);
            return;
        case AfterSend::Upload: return;
        case AfterSend::Done:
            release(storage);
            return;
    }
    after_send_ = AfterSend::Done;
    queueList(Status::Ok);
}

void FileTransfer::release(BleRecorder& storage) {
    if (owns_storage_) storage.cancelBrowse();
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    if (timing_.active) finishReadTiming(waiting_read_);
#endif
    owns_storage_ = waiting_read_ = uploading_ = false;
    mutation_op_ = {};
    frame_pos_ = frame_size_ = read_left_ = 0;
    after_send_ = AfterSend::Done;
}

#ifdef GEOPUTER_FILE_TRANSFER_TIMING
void FileTransfer::finishReadTiming(bool waiting_for_read) {
    const auto now = taskTimeMs();
    if (waiting_for_read) timing_.client_ms += now - timing_.client_start_ms;
    if (pending_ == Pending::Read) timing_.storage_ms += now - timing_.storage_start_ms;
    timing_.duration_ms = now - timing_.start_ms;
    timing_.active = false;
    timing_.ready = true;
}

void FileTransfer::writeDiagnostics(CommandJsonWriter& json) const {
    json.textField("[AFT] complete=", unsigned(timing_.complete));
    json.textField(" bytes=", timing_.bytes);
    json.textField(" total_ms=", timing_.duration_ms);
    json.textField(" first_ms=", timing_.first_ms);
    json.textField(" mtu=", timing_.mtu);
    json.textField(" notify=", timing_.notifications);
    json.textField(" rejected=", timing_.rejected);
    json.textField(" initial_length=", timing_.initial_length);
    json.textField(" next=", timing_.next_count);
    json.textField(" next_min=", timing_.next_min);
    json.textField(" next_max=", timing_.next_max);
    json.textField(" client_ms=", timing_.client_ms);
    json.textField(" fills=", timing_.fills);
    json.textField(" storage_ms=", timing_.storage_ms);
    json.textField(" interval_start_us=", unsigned(timing_.first_interval) * 1250);
    json.textField(" interval_end_us=", unsigned(timing_.last_interval) * 1250);
    json.textField(" round_us=", timing_.round_us);
    json.textField(" cache_hits=", timing_.cache_hits);
    json.textField(" poll_us=", timing_.poll_us);
    json.textField(" poll_max_us=", timing_.poll_max_us);
    json.textField(" reply_us=", timing_.reply_us);
    json.textField(" reply_max_us=", timing_.reply_max_us);
}
#endif

} // namespace geoputer::ble
