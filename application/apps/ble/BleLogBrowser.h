#pragma once

#include "BleLogBrowseTypes.h"
#include "../../task/storage/log/LogReader.h"

namespace geoputer {

// The Storage task lends its read slot. The logger keeps its own writer handle.
class BleLogBrowser {
public:
    explicit BleLogBrowser(ReadFileSlot& file, uint8_t drive, StorageObserver* observer,
                           std::string_view root = config::LogDirectory,
                           std::string_view exports = config::ExportDirectory,
                           std::string_view datasets = config::DatasetRoot)
        : directory_(root), exports_(exports), datasets_(datasets), observer_(observer), reader_(root,observer,&file),
          bulk_(drive,&file), drive_(drive) {
        reader_.setDrive(drive);
    }

    ~BleLogBrowser() { closeStream(); }

    bool begin(const BleLogBrowseRequest& request, LogWriter& writer, LogReadError& error);
    bool step(const BleLogBrowseRequest& request, LogWriter& writer, bool cancelled, LogReadError& error);
    LogReadError readLogInfo(const BleLogBrowseRequest& request,LogWriter& writer);
    LogReadError openRecords(const BleLogBrowseRequest& request,LogWriter& writer);
    LogReadError openFile(const BleLogBrowseRequest& request,LogWriter& writer);
    LogReadError openRange(FileReadPath path,uint32_t offset,uint32_t length,BleBulkTransfer& out,uint8_t* bytes);
    LogReadError readBulk(BleBulkTransfer& out,uint8_t* bytes);
    bool hasStream() const { return bulk_.opened() || list_open_; }
    void closeStream() { closeBulk(); closeList(); }
    bool releaseReadSlot() { return !bulk_.opened() && reader_.releaseForReuse(); }

private:
    LogReadError fileInfo(const LogDirectory& directory,const char* name,int8_t offset,BleLogFileInfo& info);
    LogReadError openLog(const BleLogBrowseRequest& request,LogWriter& writer,BleLogMetadata& metadata);
    void closeBulk();
    bool beginTransferList(const BleLogBrowseRequest& request, LogWriter& writer, LogReadError& error);
    bool stepTransferList(LogWriter& writer, bool cancelled, BleTransferListEntry& reply, LogReadError& error);
    bool openList(std::string_view directory, LogReadError& error);
    TemporaryPath listPath(const BleLogBrowseRequest& request) const;
    void closeList();
    bool stepList(const BleLogBrowseRequest& request, LogWriter& writer, bool cancelled, LogReadError& error);

    LogDirectory directory_, exports_;
    std::string_view datasets_;
    StorageObserver* observer_;
    LogReader reader_;
    ReadFile bulk_;
    uint32_t bulk_remaining_ = 0;
#ifdef ARDUINO_ARCH_ESP32
    FF_DIR list_{};
#else
    DIR* list_ = nullptr;
#endif
    char transfer_excluded_[LogNameBytes]{};
    uint32_t transfer_total_ = 0, transfer_remaining_ = 0;
    bool list_open_ = false, transfer_counting_ = false, transfer_exported_ = false;
    ManagedFolder transfer_folder_ = ManagedFolder::Invalid;
    int8_t utc_offset_hours_ = 0;
    uint8_t drive_;
};

} // namespace geoputer
