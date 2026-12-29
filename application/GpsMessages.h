#pragma once

#include <cstdint>
#include "utils/MessageTypes.h"
#include <type_traits>
#include "task/ui/GpsUiTypes.h"
#include "task/storage/CdcFileTypes.h"

namespace geoputer {

struct ScreenshotWrite;


struct SyncReturn {
    MessageKind request_kind;
    OperationStatus status;
    // Active member is selected by source and request_kind in prepareSyncReturn.
    // BeginMapFrame/BeginPlaceSearch return a UI back lease; Storage returns its snapshot.
    union {
        UiSnapshot content;
        GpsSnapshot gps;
        StorageSnapshot storage;
        map::BufferLease map_buffer;
        StartupFile* startup_file;
        CdcFileResult cdc_file;
    };
};

struct UiContentChanged {
    uint32_t revision;
    uint32_t screen_generation;
};

// The envelope and queue counts are common; payload storage is direction-specific.

template <typename Payload>
struct Message : MessageHeader { Payload payload; };

union UiRequestPayload {
    SetUiScreen screen;
    UpdateUiContent update;
    map::FrameInfo map;
    PlaceRequest place;
    DatasetCompletion dataset;
    IndexProgress dataset_progress;
    alarm::AudioCommand audio;
};
union StorageRequestPayload {
    ScreenshotWrite* screenshot;
    CdcFileRequest cdc_file;
    CdcDetailRequest cdc_detail;
    uint32_t cdc_session;
    uint32_t cdc_loan;
    CdcFileRefill cdc_refill;
    CdcUploadRequest cdc_upload;
    CdcUploadPiece cdc_upload_piece;
    CdcUploadCancel cdc_upload_cancel;
    CdcFileMutation cdc_mutation;
    StartupFile* startup_file;
    StorageCommand storage_command;
    ManualClockInput clock_hint;
    int8_t clock_offset_hours;
    PlaceRequest place_request;
    LogCommand log;
    LogReadRequest log_read;
    ExportRequest export_request;
    DatasetRequest dataset;
    map::Request map;
};
union AppNotificationPayload {
    map::FrameInfo map;
    IndexProgress index_progress;
    LogStatisticsProgress log_progress;
    UiContentChanged changed;
    CdcFileChunkResult cdc_chunk;
    GpsSnapshot gps;
    StorageCompletion storage_completion;
    RgCacheSnapshot rg;
    SdAccessSnapshot sd;
    ExportSnapshot export_job;
    alarm::Observation alarm_region;
};
struct ReturnPayload { SyncReturn result; };

using UiRequest = Message<UiRequestPayload>;
using StorageRequest = Message<StorageRequestPayload>;
// Current GPS commands have no arguments.
struct GpsRequest : MessageHeader {};
using AppNotification = Message<AppNotificationPayload>;
using ReturnMessage = Message<ReturnPayload>;

static_assert(std::is_trivially_copyable<UiRequest>::value &&
              std::is_trivially_copyable<StorageRequest>::value &&
              std::is_trivially_copyable<GpsRequest>::value &&
              std::is_trivially_copyable<AppNotification>::value &&
              std::is_trivially_copyable<ReturnMessage>::value,
              "Task messages must be safe to copy through FreeRTOS queues");
static_assert(sizeof(GpsRequest) == sizeof(MessageHeader), "GPS requests have no payload");
static_assert(sizeof(UiRequestPayload) == sizeof(PlaceRequest),
              "UI content must fit in the existing request payload");

}  // namespace geoputer
