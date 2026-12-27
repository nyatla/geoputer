#pragma once

#include "BleLogBrowseTypes.h"
#include "../../task/storage/ReadFile.h"
#include "../../task/storage/ManagedDatasetFiles.h"
#include <optional>

namespace geoputer {

class BleFileMutationSession {
public:
    BleFileMutationSession(ReadFileSlot& slot, uint8_t drive, const DatasetId& selected)
        : slot_(slot), drive_(drive), selected_(selected) {}

    bool uploading() const { return files_ && files_->writing(); }

    void abort() {
        if (!files_) return;
        if (files_->writing()) files_->abort();
        release();
    }

    LogReadError execute(const BleFileMutation& job, bool (*cancelled)(void*), void* context) {
        using Op = BleFileMutation::Operation;
        if (job.operation == Op::Cancel) {
            abort();
            return LogReadError::None;
        }
        const bool append = job.operation == Op::Append || (job.operation == Op::Write && job.offset);
        if (append && !uploading()) return LogReadError::Changed;
        if (!append) {
            abort();
            files_.emplace(slot_.borrowNative());
            files_->attach(drive_);
            files_->protectDataset(selected_.c_str());
        }
        const auto outcome = run(job, cancelled, context);
        if (outcome != LogReadError::None || !files_->writing()) abort();
        return outcome;
    }

private:
    LogReadError run(const BleFileMutation& job, bool (*cancelled)(void*), void* context) {
        using Op = BleFileMutation::Operation;
        if (cancelled(context)) return LogReadError::Cancelled;
        auto& files = *files_;
        switch (job.operation) {
            case Op::Mkdir:
                return changeDatasetFiles(files,DatasetFileChange::Mkdir,job.path,"",cancelled,context);
            case Op::Remove:
                return changeDatasetFiles(files,DatasetFileChange::Remove,job.path,"",cancelled,context);
            case Op::Move:
                return changeDatasetFiles(files,DatasetFileChange::Move,job.path,job.target,cancelled,context);
            case Op::Begin:
            case Op::Write: {
                const auto arg = managedPath(job.path);
                if (arg.folder != ManagedFolder::Dataset || !files.writeAllowed(job.path)) return LogReadError::Active;
                if (!job.offset) {
                    if (arg.directory()) return LogReadError::InvalidName;
                    const auto parent = TemporaryPath({ManagedDatasets,"/",arg.dataset});
                    FILINFO info{};
                    if (files.stat(parent.c_str(),info) != FR_OK || !(info.fattrib & AM_DIR)) return LogReadError::NotFound;
                    if (!files.beginWrite(job.path, job.total, true)) return LogReadError::Io;
                }
                if (job.operation == Op::Write && (files.target() != job.path || files.expected() != job.total))
                    return LogReadError::Changed;
                break;
            }
            case Op::Append:
            case Op::Cancel:
                break;
        }
        if (job.offset != files.written() || (job.size && !job.bytes)) return LogReadError::Range;
        if (job.size && !files.write(job.bytes, job.size)) return LogReadError::Io;
        if (files.written() != files.expected()) return LogReadError::None;
        if (cancelled(context)) return LogReadError::Cancelled;
        return files.finish() ? LogReadError::None : LogReadError::Io;
    }

    void release() {
        files_.reset();
        slot_.returnNative();
    }

    ReadFileSlot& slot_;
    uint8_t drive_;
    const DatasetId& selected_;
    std::optional<wifi::Files> files_;
};

} // namespace geoputer
