#pragma once

#include "FileTransferService.h"

namespace geoputer { class BleRecorder; }

namespace geoputer::ble {

class FileTransfer {
public:
    void poll(FileTransferService& service, BleRecorder& storage, uint8_t* bytes,
              bool nus_busy, int8_t utc_offset_hours, uint32_t now);
    bool storageBusy() const { return owns_storage_ || pending_ != Pending::None; }
    bool sending() const { return frame_size_ || read_left_ || pending_ != Pending::None; }

private:
    enum class Pending : uint8_t { None, List, Read };
    enum class AfterSend : uint8_t { Done, Root, List, Read };
    void execute(const file_transfer::Command& command, BleRecorder& storage,
                 uint8_t* bytes, bool nus_busy, int8_t utc_offset_hours);
    bool submit(BleRecorder& storage, BleLogBrowseRequest& work, Pending pending);
    void openFile(BleRecorder& storage, uint8_t* bytes);
    void queueRead(file_transfer::Status status);
    void queueList(file_transfer::Status status, std::string_view name = {}, bool directory = false,
                   uint64_t modified_ms = UINT64_MAX, uint32_t size = 0);
    void complete(BleRecorder& storage);
    void send(FileTransferService& service, BleRecorder& storage, const uint8_t* bytes, uint32_t now);
    void advance(BleRecorder& storage);
    void release(BleRecorder& storage);

    BleBulkTransfer bulk_{};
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
