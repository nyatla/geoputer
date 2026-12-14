#pragma once

#include "../../task/storage/log/LogReadTypes.h"
#include "../../task/storage/log/LogFormat.h"
#include "../../Settings.h"
#include <array>

namespace geoputer {

inline constexpr unsigned BleLogPageSize = 3;
inline constexpr unsigned BleFileNameBytes = ExportNameBytes;
inline constexpr uint32_t BleFileRangeMaxBytes = UINT32_MAX;
inline constexpr uint32_t BleBlockMaxBytes = UINT32_MAX;

inline bool validBleFileName(std::string_view name) {
    if (name.empty() || name.size() >= BleFileNameBytes || name.front() == '.' ||
        name.find("..") != name.npos) return false;
    for (const char ch : name) {
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.')) return false;
    }
    return true;
}

struct BleGeoReply {
    DatasetId dataset{};
    char language[config::DatasetLanguageBytes]{};
    uint32_t revision = 0;
    uint32_t code = 0;
    enum class Error : uint8_t { Unavailable, TooLarge, Stale, NotFound, None } error = Error::Unavailable;
    uint8_t count = 0;
    // Dataset reply: title followed by dictionary IDs. Place reply: hierarchy names.
    char text[config::WordBookHierarchyBytes];
    char lines[2][config::PlaceCachedLineBytes];
};

inline constexpr unsigned BleRectMaxSide = 512;
inline constexpr unsigned BleRectCells = 8 * 1024 / sizeof(uint32_t);
inline constexpr unsigned BleRectChunkBytes = 252;
inline constexpr uint16_t BleBulkChunkBytes = BleRectCells * sizeof(uint32_t);

struct BleRectRequest {
    int32_t latitude = 0, longitude = 0;
    uint16_t width = 0, height = 0, y = 0;
};

struct BleRectBand {
    DatasetId dataset{};
    uint32_t rev = 0;
    int64_t latitude_e9 = 0, longitude_e9 = 0;
    uint32_t east_e9 = 0, south_e9 = 0;
    uint16_t width = 0, height = 0;
    bool available = false;
    // Storage writes while the request is pending. TX reads only after completion.
    std::array<uint32_t,BleRectCells> cells;

    // When no rectangle is active, the same object representation holds SD bytes.
    uint8_t* bytes() { return reinterpret_cast<uint8_t*>(cells.data()); }
};

struct BleBlockInfo {
    DatasetId dataset{};
    uint32_t rev = 0;
    int64_t latitude_e9 = 0, longitude_e9 = 0;
    uint32_t east_e9 = 0, south_e9 = 0;
    uint32_t width = 0, height = 0, square_unit = 0;
    uint32_t chunk_index = 0, block_index = 0;
};

struct BleBulkTransfer {
    BleBlockInfo block{};
    uint32_t total_bytes = 0;
    uint16_t chunk_bytes = 0;
    bool eof = false;
};

enum class BleLogBrowseKind : uint8_t { List, Point, GeoDataset, GeoPoint, GeoRegion, FileRead, GeoBlock, BulkNext, GeoLivePoint, FileStream, TransferList, TransferListNext };

struct BleRegionRequest {
    DatasetId dataset{};
    uint32_t revision = 0;
    uint32_t code = 0;
};

struct BleLogBrowseRequest {
    uint32_t session = 0; // NUS subscription generation, or zero for file transfer.
    uint32_t connection = 0; // Authenticated BLE connection generation.
    BleRectBand* band = nullptr;
    BleRectRequest rect{};
    BleGeoReply* geo = nullptr; // Borrowed until the Storage completion is consumed.
    int32_t latitude = 0, longitude = 0;
    BleRegionRequest region{};
    UiLanguage title_language = UiLanguage::Japanese;
    char name[BleFileNameBytes]{};
    uint64_t version = 0;
    uint32_t index = 0, length = 0; // Offset for FileRead, record index for Point.
    bool exported = false;
    // Borrowed until completion, as for tile and geo.
    BleBulkTransfer* bulk = nullptr;
    uint8_t* bytes = nullptr;
    int8_t utc_offset_hours = 0;
    uint8_t limit = BleLogPageSize;
    BleLogBrowseKind kind = BleLogBrowseKind::List;
};

struct BleLogFileInfo {
    char name[BleFileNameBytes]{};
    uint64_t modified_utc_ms = UINT64_MAX;
    uint64_t version = 0;
    uint32_t size_bytes = 0;
    bool readable = false;
};

struct BleLogBrowseReply {
    BleLogFileInfo files[BleLogPageSize]{};
    uint8_t record[LogRecordBytes]{};
    LogReadError error = LogReadError::None;
    uint8_t count = 0;
    bool has_older = false;
    uint32_t total = 0; // Entry count for the Adafruit directory stream.
};

} // namespace geoputer
