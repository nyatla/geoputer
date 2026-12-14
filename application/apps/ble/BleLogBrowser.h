#pragma once

#include "BleLogBrowseTypes.h"
#include "../../task/storage/log/LogReader.h"

namespace geoputer {

// Storage owns the reader and its FIL. The logger keeps its own writer handle.
class BleLogBrowser {
public:
    explicit BleLogBrowser(uint8_t drive, StorageObserver* observer,
                           std::string_view root = config::LogDirectory,
                           std::string_view exports = config::ExportDirectory)
        : directory_(root), exports_(exports), observer_(observer), reader_(root,observer,&file_),
          bulk_(drive,&file_), drive_(drive) {
        reader_.setDrive(drive);
    }

    ~BleLogBrowser() { closeExportList(); closeTransferList(); }

    bool begin(const BleLogBrowseRequest& request, LogWriter& writer);
    bool step(LogWriter& writer, bool cancelled);
    LogReadError openFile(const BleLogBrowseRequest& request,LogWriter& writer);
    LogReadError openRange(FileReadPath path,uint32_t offset,uint32_t length,BleBulkTransfer& out,uint8_t* bytes);
    LogReadError readBulk(BleBulkTransfer& out,uint8_t* bytes);
    bool hasStream() const { return bulk_.opened() || transfer_list_open_; }
    void closeStream() { closeBulk(); closeTransferList(); }

    const BleLogBrowseReply& result() const { return reply_; }

private:
    LogReadError fileInfo(const LogDirectory& directory,const char* name,int8_t offset,BleLogFileInfo& info);
    void closeBulk();
    bool beginTransferList(const BleLogBrowseRequest& request, LogWriter& writer);
    bool stepTransferList(LogWriter& writer, bool cancelled);
    void closeTransferList();
    bool beginExportList(const BleLogBrowseRequest& request);
    bool stepExportList(bool cancelled);
    void closeExportList();

    LogDirectory directory_, exports_;
    StorageObserver* observer_;
    ReadFileSlot file_;
    LogReader reader_;
    ReadFile bulk_;
    uint32_t bulk_remaining_ = 0;
    DIR* export_list_ = nullptr;
    char export_cursor_[BleFileNameBytes]{};
    uint8_t export_limit_ = 0;
#ifdef ARDUINO_ARCH_ESP32
    FF_DIR transfer_list_{};
#else
    DIR* transfer_list_ = nullptr;
#endif
    char transfer_excluded_[LogNameBytes]{};
    uint32_t transfer_total_ = 0, transfer_remaining_ = 0;
    bool transfer_list_open_ = false, transfer_counting_ = false, transfer_exported_ = false;
    BleLogBrowseReply reply_{};
    int8_t utc_offset_hours_ = 0;
    uint8_t drive_;
};

} // namespace geoputer
