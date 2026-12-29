#pragma once

#include "ManagedFilePath.h"
#include "dataset/DatasetMetadata.h"
#include "galuchat/WordBookWorkspace.h"
#include "log/LogFormat.h"
#include <new>

namespace geoputer {

inline constexpr uint16_t CdcFileRange = 4096;
inline constexpr uint16_t CdcFileBufferBytes = 6 * 1024;
inline constexpr uint8_t CdcFilePageSize = 8;
inline constexpr uint32_t CdcFileNoIndex = UINT32_MAX;
inline constexpr uint16_t CdcUploadCancelMarker = UINT16_MAX;
inline constexpr char CdcUploadCancelFormat[] = "chunk_u16le;file;cancel";

enum class CdcFileError : uint8_t {
    None, Busy, NoCard, Invalid, NotFound, Active, Range, Io, Cancelled, DatasetUnavailable,
    Stale, Unsupported, Limit, SizeLimit, ReadOnly
};

struct CdcFileMutation {
    std::string_view path, target;
    uint32_t session;
    DatasetFileChange change;
};

inline constexpr unsigned CdcLookupLimit = 16;
inline constexpr unsigned CdcGridMaxSide = 512;
enum class CdcDetail : uint8_t { None, LogInfo, LogPoint, LogRecords, Lookup, Batch, Names, Grid, Block };

struct CdcDetailRequest {
    CdcDetail kind;
    uint32_t session;
    std::string_view input; // Log path or the contents of a JSON array.
    std::string_view dataset;
    uint64_t version;
    uint32_t index, count, revision;
    int32_t latitude, longitude;
    uint16_t width, height;
    bool rle;
};

struct CdcFileRequest {
    std::string_view path;
    uint32_t offset, length, index, session;
    bool list;
};

struct CdcUploadRequest {
    std::string_view path;
    uint32_t total, session;
};

struct CdcUploadPiece {
    uint32_t session;
    uint16_t size;
    bool final;
    bool second;
    uint32_t loan;
};

struct CdcUploadCancel {
    uint32_t session, loan;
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
    uint64_t version;
    uint32_t size, index;
    bool directory;
};

struct CdcPlaceReply {
    char text[config::WordBookHierarchyBytes];
    char lines[2][config::PlaceCachedLineBytes];
    uint32_t code;
    uint8_t depth;
    bool missing;
};

struct CdcPlaces {
    struct Item { int32_t latitude, longitude; uint32_t code; };
    Item items[CdcLookupLimit];
    CdcPlaceReply place;
    WordBookWorkspace names;
    uint8_t scratch[config::IndexReadBufferBytes];
    uint8_t count, index;
    char language[config::DatasetLanguageBytes];
};

struct CdcGridData {
    uint8_t bytes[CdcFileRange];
    std::array<uint32_t,CdcFileRange/sizeof(uint32_t)> cells;
    uint8_t scratch[config::IndexReadBufferBytes];
    int64_t west, north;
    uint16_t row;
};

struct CdcGridInfo {
    DatasetId dataset;
    int64_t north, west;
    uint32_t east, south, width, height, revision;
    uint32_t chunk, number, square;
};

struct CdcLogInfo {
    uint64_t started;
    uint32_t records;
    uint16_t format;
};

struct CdcDatasetReply {
    DatasetId id{};
    uint32_t revision = 0;
    char title[config::DatasetLineBytes]{};
    char wordbook[config::DatasetLanguageBytes]{};
    DatasetLanguages available;
};

// Occupies the map reservation while Storage prepares it and CDC sends it.
struct CdcFileReply {
    struct Range { alignas(void*) uint8_t bytes[CdcFileBufferBytes + CdcFileRange]; };
    struct List { CdcFileEntry entries[CdcFilePageSize]; };
    union {
        Range data;
        List list;
        CdcDatasetReply dataset;
        CdcPlaces places;
        CdcGridData grid;
    };

    static_assert(sizeof(CdcDatasetReply) <= sizeof(Range));

    explicit CdcFileReply(bool listing = false) {
        if (listing) ::new (static_cast<void*>(&list)) List;
        else ::new (static_cast<void*>(&data)) Range;
    }
    uint32_t next = CdcFileNoIndex;
    uint32_t total = 0;
    uint16_t size = 0;
    bool eof = false;
    bool log_list = false, rle = false;
    CdcDetail detail = CdcDetail::None;
    union {
        CdcGridInfo grid_info;
        CdcLogInfo log_info;
    };
};

struct CdcFileResult {
    CdcFileReply* data;
    CdcFileError error;
};

} // namespace geoputer
