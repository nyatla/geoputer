#pragma once

#include "FileTransferService.h"
#include <variant>
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
#include "../common/CommandJsonWriter.h"
#endif

namespace geoputer { class BleRecorder; }

namespace geoputer::ble {

class FileTransfer {
public:
    void poll(FileTransferService& service, BleRecorder& storage, uint8_t* bytes,
              bool nus_busy, int8_t utc_offset_hours, uint32_t now);
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    bool hasDiagnostics() const { return timing_.ready; }
    void writeDiagnostics(CommandJsonWriter& json) const;
#endif
    bool storageBusy() const { return owns_storage_ || pending_ != Pending::None; }
    bool sending() const { return frame_size_ || read_left_ || pending_ != Pending::None; }
    bool readingFile() const { return owns_storage_ && (pending_ == Pending::Read || after_send_ == AfterSend::Read || uploading_); }
    bool binaryTransferActive() const {
        using file_transfer::Op;
        return readingFile() || (owns_storage_ && (mutation_op_ == Op::WriteData ||
                                                  (mutation_op_ == Op::Write && upload_total_)));
    }

private:
    enum class Pending : uint8_t { None, List, Read, Mutation };
    enum class AfterSend : uint8_t { Done, Root, List, Read, Upload };
    void execute(const file_transfer::Command& command, BleRecorder& storage,
                 uint8_t* bytes, bool nus_busy, int8_t utc_offset_hours);
    bool submit(BleRecorder& storage, BleLogBrowseRequest& work, Pending pending);
    void openFile(BleRecorder& storage, uint8_t* bytes);
    void queueRead(file_transfer::Status status);
    void queueList(file_transfer::Status status, std::string_view name = {}, bool directory = false,
                   uint64_t modified_ms = UINT64_MAX, uint32_t size = 0);
    void complete(FileTransferService& service, BleRecorder& storage, uint8_t* bytes);
    void mutate(const file_transfer::Command& command, BleRecorder& storage, uint8_t* bytes, bool nus_busy);
    void send(FileTransferService& service, BleRecorder& storage, const uint8_t* bytes, uint32_t now);
    void advance(BleRecorder& storage);
    void release(BleRecorder& storage);
    const BleBulkTransfer& bulk() const { return std::get<BleBulkTransfer>(result_); }

#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    struct ReadTiming {
        uint32_t start_ms = 0, storage_start_ms = 0, client_start_ms = 0;
        uint32_t first_ms = 0, storage_ms = 0, client_ms = 0, duration_ms = 0;
        uint32_t bytes = 0, notifications = 0, rejected = 0;
        uint32_t initial_length = 0, next_count = 0, next_min = 0, next_max = 0;
        uint32_t fills = 0;
        uint32_t last_response_us = 0, received_us = 0, handled_us = 0;
        uint64_t round_us = 0, poll_us = 0, reply_us = 0;
        uint32_t poll_max_us = 0, reply_max_us = 0, cache_hits = 0;
        uint16_t mtu = 0, first_interval = 0, last_interval = 0;
        bool cache_reply = false;
        bool active = false, complete = false, ready = false;
    } timing_;
    void finishReadTiming(bool waiting_for_read);
#endif

    // A file stream and a directory entry never share the same transfer.
    std::variant<BleBulkTransfer,BleTransferListEntry> result_{};
    BleFileMutation mutation_{};
    DatasetId dataset_{};
    ManagedFolder folder_ = ManagedFolder::Invalid;
    file_transfer::Op mutation_op_{};
    uint32_t upload_total_ = 0, upload_offset_ = 0;
    bool uploading_ = false, upload_open_reply_ = false;
    char file_name_[BleFileNameBytes]{};
    std::array<uint8_t,file_transfer::ListHeaderBytes + BleFileNameBytes> frame_{};
    uint32_t session_ = 0, connection_ = 0, progress_ = 0;
    uint32_t list_index_ = 0, list_total_ = 0;
    uint32_t file_offset_ = 0, wanted_ = 0, cache_offset_ = 0, read_left_ = 0;
    size_t frame_pos_ = 0, frame_size_ = 0;
    int8_t utc_offset_hours_ = 0;
    Pending pending_ = Pending::None;
    AfterSend after_send_ = AfterSend::Done;
    bool owns_storage_ = false, waiting_read_ = false, exported_ = false;
};

} // namespace geoputer::ble
