#pragma once

#include "ManagedFilePath.h"
#include "log/LogReadTypes.h"
#include "../../wifi/WifiFiles.h"

namespace geoputer {

inline LogReadError changeDatasetFiles(wifi::Files& files, DatasetFileChange change,
                                       const char* path, const char* to,
                                       bool (*cancelled)(void*), void* context) {
    const auto source = managedPath(path);
    if (source.folder != ManagedFolder::Dataset || !files.writeAllowed(path))
        return LogReadError::Active;

    bool ok;
    switch (change) {
        case DatasetFileChange::Mkdir:
            ok = source.directory() && files.mkdir(path,true);
            break;
        case DatasetFileChange::Remove:
            ok = files.remove(path,cancelled,context);
            break;
        case DatasetFileChange::Move: {
            const auto target = managedPath(to);
            if (target.folder != ManagedFolder::Dataset || !files.writeAllowed(to))
                return LogReadError::Active;
            if (source.directory() != target.directory()) return LogReadError::InvalidName;
            ok = files.move(path,to);
            break;
        }
        default: return LogReadError::InvalidName;
    }
    return ok ? LogReadError::None : LogReadError::Io;
}

} // namespace geoputer
