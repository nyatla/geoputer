#pragma once

#include "../common/CommandJsonWriter.h"
#include "NusRequestParser.h"
#include "BleLinkInfo.h"
#include "../common/CommandTransport.h"
#include "BleLogTypes.h"
#include "BleLogBrowseTypes.h"
#include "../../Settings.h"
#include "../../task/gps/GpsTypes.h"
#include "../../task/ui/UiPrimitives.h"
#include <variant>

namespace geoputer::ble {

using NusJsonWriter = CommandJsonWriter;

struct NusState {
    const Settings& settings;
    const GpsSnapshot& gps;
    BatteryStatus battery;
    uint64_t clock_utc_ms;
    uint32_t now;
    uint32_t clock_revision;
    const BleLogView* log = nullptr;
    void* log_owner = nullptr;
    LogControlResult (*log_set)(void*, LogTarget, uint32_t, bool, bool) = nullptr;
    bool (*browse)(void*, const BleLogBrowseRequest&) = nullptr;
    bool (*browse_result)(void*, LogReadError&) = nullptr;
    void (*cancel_browse)(void*) = nullptr;
    bool geo = false;
    void (*reboot)(void*) = nullptr;
    bool rect = false;
    bool file_transfer_busy = false;
    bool files_write = false;
    BleLinkInfo (*ble_link_info)(void*, CommandTransport::Session) = nullptr;
};

class NusRequests {
public:
    static constexpr uint32_t MinIntervalMs = 1000;
    void poll(CommandTransport& transport, const NusState& state);
    bool storageBusy() const { return browse_session_ || transferring() || upload_open_ || upload_.active; }
    uint8_t* transferBytes() { return rect_band_.bytes(); }
    bool transferring() const { return rect_.width != 0 || bulk_kind_ != BulkKind::None; }
    bool readingFile() const {
        return upload_open_ || upload_.active || bulk_kind_ == BulkKind::File || bulk_kind_ == BulkKind::Records ||
               response_ == Response::FileDone || response_ == Response::RecordsDone;
    }

private:
    void acceptRequest(CommandTransport& transport, NusRequestParser::Result result, const NusState& state);
    void execute(NusRequestParser::Result result, std::string_view id, const NusState& state);
    void mutate(const NusRequestParser::Request& request, const NusState& state);
    void receiveUpload(CommandTransport& transport, const NusState& state);
    void submitMutation(std::string_view id, const NusState& state);
    void notify(const NusState& state);
    void pollBrowse(CommandTransport& transport,const NusState& state);
    enum class BulkKind : uint8_t { None, File, Block, Records };
    bool requestBulk(const NusState& state,BleLogBrowseRequest& work);
    void bulkReply(CommandTransport& transport,const NusState& state,LogReadError error);
    void sendBulk(CommandTransport& transport,const NusState& state);
    void finishBulk();
    void writeBulkHeader(NusJsonWriter& json) const;
    const char* requestRectBand(const NusState& state);
    void rectReply(CommandTransport& transport,LogReadError error);
    void sendRect(CommandTransport& transport);
    void failRect(CommandTransport& transport,const char* reason);
    bool beginGeo(const NusState& state,BleLogBrowseKind kind,int32_t latitude=0,int32_t longitude=0);
    bool beginGeo(const NusState& state,BleLogBrowseRequest& work);
    bool beginBatchItem(const NusState& state);
    void pollPlace(const NusState& state,bool schedule);
    enum class Response : uint8_t {
        None, Error, Info, Config, Live, Notification, LogControl, Reboot, Unsubscribe,
        LogPoint, LogList, Dataset, Lookup, BatchItem, BatchDone, RectHeader, RectDone,
        FileHeader, FileDone, BlockHeader, BlockDone, LogInfo, RecordsDone, Mutation, Upload
    };
    struct LiveSnapshot {
        GpsSnapshot gps;
        BleLogView log;
        BatteryStatus battery;
        uint64_t clock_utc_ms;
        uint32_t now;
        int8_t utc_offset_hours;
    };
    bool sending() const { return response_ != Response::None; }
    void startResponse(Response kind, std::string_view id, uint32_t value = 0);
    void startLiveResponse(Response kind, std::string_view id, const NusState& state, uint8_t topics);
    void replyError(std::string_view id, int code, const char* message, const char* reason = nullptr);
    void writeResponse(NusJsonWriter& json) const;
    void writeResult(NusJsonWriter& json) const;
    void writeInfo(NusJsonWriter& json) const;
    void writeTopics(NusJsonWriter& json, const LiveSnapshot& state, uint8_t topics) const;
    void writePlace(NusJsonWriter& json, const BleGeoReply& reply, const char* status,
                    uint32_t fix = 0, bool has_fix = false, bool include_context = true) const;
    void writeLogPoint(NusJsonWriter& json, const BleLogBrowseReply& reply) const;
    void writeLogList(NusJsonWriter& json, const BleLogBrowseReply& reply) const;
    void writeRectHeader(NusJsonWriter& json) const;
    void rememberSystem(const NusState& state);
    bool systemChanged(const NusState& state) const;
    void rememberLogger(const BleLogView& log);
    bool loggerChanged(const BleLogView& log) const;
    void sendResponse(CommandTransport& transport, uint32_t now);

    struct Subscription {
        uint32_t interval = 0, gps_at = 0, clock_revision = 0, log_revision = 0, log_id = 0, dropped = 0;
        BatteryStatus battery{};
        uint32_t place_revision = 0, dataset_revision = 0;
        CardState card = CardState::Unknown, logger_card = CardState::Unknown;
        RecordingState recording = RecordingState::Stopped;
        LogError log_error = LogError::None;
        int8_t utc_offset_hours = 0;
        uint8_t topics = 0;
        bool fix = false;
        bool log_pending = false, stopping = false;
    } subscription_;
    static constexpr unsigned MaxLookupPoints = 16;
    enum class Browse { Log, Geo, Batch, Live, DatasetState, Rect, Bulk, Mutation };
    Browse browse_kind_ = Browse::Log;
    BleGeoReply geo_reply_{}, live_place_{};
    DatasetId dataset_{};
    uint32_t dataset_revision_ = 0, place_revision_ = 0, place_fix_ = 0, lookup_fix_ = 0, place_attempt_ms_ = 0;
    const char* place_status_ = "unavailable";
    bool dataset_known_ = false, dataset_unavailable_ = false, dataset_requested_ = false,
         place_requested_ = false, place_sampled_ = false, reboot_pending_ = false;
    std::string_view batch_;
    bool batch_regions_ = false;
    unsigned batch_index_ = 0;
    uint32_t batch_revision_ = 0;
    DatasetId batch_dataset_{};
    char batch_wordbook_[config::DatasetLanguageBytes]{};
    BleRectRequest rect_{};
    BleRectBand rect_band_{};
    DatasetId rect_dataset_{};
    uint32_t rect_rev_ = 0, rect_code_ = 0;
    size_t rect_cell_ = 0;
    uint16_t rect_run_ = 0;
    bool rect_started_ = false, rect_rle_ = true, rect_ready_ = false, rect_end_ = false;
    BleBulkTransfer bulk_{};
    BulkKind bulk_kind_ = BulkKind::None;
    uint32_t bulk_sent_ = 0, file_progress_at_ = 0;
    uint16_t bulk_pos_ = 0;
    bool bulk_started_ = false;
    NusRequestParser parser_;
    CommandTransport::Session session_ = 0, browse_session_ = 0;
    uint32_t subscription_id_ = 0;
    uint64_t state_rev_ = 0;
    std::array<uint8_t, 512> input_{};
    size_t input_offset_ = 0;
    size_t input_size_ = 0;
    // A text record and its following binary payload take turns using this packet.
    std::array<uint8_t,255> packet_{};
    size_t packet_pos_ = 0, packet_size_ = 0;
    NusJsonWriter::Cursor json_cursor_{};
    bool json_complete_ = false;
    Response response_ = Response::None;
    std::string_view response_id_;
    uint32_t response_value_ = 0;
    int response_error_ = 0;
    const char* error_message_ = nullptr;
    const char* error_reason_ = nullptr;
    struct ConfigValues {
        unsigned log_ms, flush_ms;
        int offset_minutes;
        bool gps_clock;
    };
    // The current response retains its data until its LF is sent.
    std::variant<LiveSnapshot,ConfigValues,BleLinkInfo> response_data_{};
    // Storage writes here while live notifications can still use response_data_.
    BleLogBrowseReply log_reply_{};
    BleFileMutation mutation_{};
    struct {
        uint16_t remaining = 0;
        int16_t low = -1;
        bool active = false;
    } upload_;
    bool upload_open_ = false, upload_open_reply_ = false;
};

} // namespace geoputer::ble
