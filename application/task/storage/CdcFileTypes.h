#pragma once

#include "ManagedFilePath.h"
#include <new>

namespace geoputer {

inline constexpr uint16_t CdcFileRange = 4096;
inline constexpr uint16_t CdcFileBufferBytes = 6 * 1024;
inline constexpr uint8_t CdcFilePageSize = 8;
inline constexpr uint32_t CdcFileNoIndex = UINT32_MAX;

enum class CdcFileError : uint8_t { None, Busy, NoCard, Invalid, NotFound, Active, Range, Io, Cancelled };

struct CdcFileRequest {
    std::string_view path;
    uint32_t offset, length, index, session;
    bool list;
};

struct CdcFileRefill {
    uint32_t session;
    uint16_t offset;
};

struct CdcFileChunkResult {
    uint16_t size;
    CdcFileError error;
};

struct CdcFileEntry {
    char name[ManagedNameBytes];
    uint32_t size, index;
    bool directory;
};

// Occupies the map reservation while Storage prepares it and CDC sends it.
struct CdcFileReply {
    struct Range { uint8_t bytes[CdcFileBufferBytes]; };
    struct List { CdcFileEntry entries[CdcFilePageSize]; };
    union {
        Range data;
        List list;
    };

    explicit CdcFileReply(bool listing = false) {
        if (listing) ::new (static_cast<void*>(&list)) List;
        else ::new (static_cast<void*>(&data)) Range;
    }
    uint32_t next = CdcFileNoIndex;
    uint32_t total = 0;
    uint16_t size = 0;
    bool eof = false;
};

struct CdcFileResult {
    CdcFileReply* data;
    CdcFileError error;
};

} // namespace geoputer
