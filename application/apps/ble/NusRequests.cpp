#include "NusRequests.h"

#include "../common/CommandProtocol.h"
#include "../../task/storage/log/LogFormat.h"
#include "../../task/storage/StoragePath.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <tuple>

namespace geoputer::ble {
namespace {
using Result = NusRequestParser::Result;
constexpr uint8_t GpsTopic = 1, SystemTopic = 2, LoggerTopic = 4, PlaceTopic = 8;
constexpr uint32_t InfoLogger = 1, InfoBrowse = 2, InfoGeo = 4, InfoReboot = 8, InfoRect = 16, InfoWrite = 32;
constexpr uint32_t UploadChunkBytes = 2048;
static_assert(UploadChunkBytes <= BleBulkChunkBytes);
constexpr uint32_t InitialSubscription = 16;

void skipSpace(std::string_view& text) {
    const auto next = text.find_first_not_of(" \t\r");
    text.remove_prefix(next == text.npos ? text.size() : next);
}

bool coordinate(std::string_view token, uint32_t limit, int32_t& output) {
    const bool negative = !token.empty() && token.front() == '-';
    if (negative) token.remove_prefix(1);
    uint32_t magnitude = 0;
    if (token.empty()) return false;
    for (const char ch : token) {
        if (ch < '0' || ch > '9' || magnitude > (limit - (ch-'0'))/10) return false;
        magnitude = magnitude*10 + (ch-'0');
    }
    output = negative ? -static_cast<int32_t>(magnitude) : static_cast<int32_t>(magnitude);
    return true;
}

// The outer parser has already validated JSON grammar and duplicate keys.
bool nextPoint(std::string_view& points,int32_t& lat,int32_t& lon) {
    const auto end = points.find('}');
    if (end == points.npos) return false;
    auto point = points.substr(0,end);
    skipSpace(point);
    if (point.empty() || point.front() != '{') return false;
    point.remove_prefix(1);
    bool have_lat = false, have_lon = false;
    for (unsigned i=0; i<2; ++i) {
        skipSpace(point);
        const auto colon = point.find(':');
        if (colon == point.npos) return false;
        const auto key = point.substr(0,colon);
        const auto key_end = key.find_last_not_of(" \t\r");
        point.remove_prefix(colon+1);
        skipSpace(point);
        const auto comma = point.find(',');
        if ((i == 0) != (comma != point.npos)) return false;
        auto value = point.substr(0,comma);
        const auto value_end = value.find_last_not_of(" \t\r");
        value = value.substr(0,value_end == value.npos ? 0 : value_end+1);
        if (key.substr(0,key_end+1) == "\"lat\"" && !have_lat)
            have_lat = coordinate(value,900000000,lat);
        else if (key.substr(0,key_end+1) == "\"lon\"" && !have_lon)
            have_lon = coordinate(value,1800000000,lon);
        else return false;
        if (i == 0) point.remove_prefix(comma+1);
    }
    points.remove_prefix(end+1);
    skipSpace(points);
    if (!points.empty()) {
        if (points.front() != ',') return false;
        points.remove_prefix(1);
    }
    return have_lat && have_lon;
}

uint8_t readTopics(std::string_view text) {
    if (text.size() < 2 || text.front() != '[' || text.back() != ']') return 0;
    text.remove_prefix(1);
    text.remove_suffix(1);
    uint8_t topics = 0;
    while (!text.empty()) {
        skipSpace(text);
        uint8_t topic;
        if (text.substr(0,5) == "\"gps\"") {
            text.remove_prefix(5);
            topic = GpsTopic;
        } else if (text.substr(0,8) == "\"system\"") {
            text.remove_prefix(8);
            topic = SystemTopic;
        } else if (text.substr(0,8) == "\"logger\"") {
            text.remove_prefix(8);
            topic = LoggerTopic;
        } else if (text.substr(0,7) == "\"place\"") {
            text.remove_prefix(7);
            topic = PlaceTopic;
        } else return 0;
        topics |= topic;
        skipSpace(text);
        if (text.empty()) break;
        if (text.front() != ',') return 0;
        text.remove_prefix(1);
    }
    return topics;
}

bool readUint32(std::string_view token, uint32_t& output) {
    if (token.empty()) return false;
    uint32_t value = 0;
    for (const auto ch : token) {
        if (ch < '0' || ch > '9' || value > (UINT32_MAX - (ch - '0')) / 10) return false;
        value = value * 10 + (ch - '0');
    }
    output = value;
    return true;
}

bool readDatasetRef(const NusRequestParser::Request::Parameters::Dataset& token,DatasetId& id,uint32_t& rev) {
    if (token.id.size() < 3 || token.id.front() != '"' || token.id.back() != '"') return false;
    const auto name = token.id.substr(1,token.id.size()-2);
    return id.assign(name) && readUint32(token.rev,rev) && rev;
}

bool nextRegion(std::string_view& regions,uint32_t& code) {
    skipSpace(regions);
    const auto comma = regions.find(',');
    auto token = regions.substr(0,comma);
    const auto end = token.find_last_not_of(" \t\r");
    if (end == token.npos || !readUint32(token.substr(0,end+1),code)) return false;
    regions.remove_prefix(comma == regions.npos ? regions.size() : comma+1);
    return true;
}

bool readName(std::string_view token,char (&name)[BleFileNameBytes],bool* exported=nullptr) {
    if (token.size() < 3 || token.front() != '"' || token.back() != '"') return false;
    token.remove_prefix(1);
    token.remove_suffix(1);
    if (exported && token.substr(0,7) == "export/") {
        *exported = true;
        token.remove_prefix(7);
    }
    if (!validBleFileName(token)) return false;
    std::memcpy(name,token.data(),token.size());
    name[token.size()] = '\0';
    return true;
}

bool stringToken(std::string_view token, std::string_view& value) {
    if (token.size() < 2 || token.front() != '"' || token.back() != '"') return false;
    value = token.substr(1,token.size() - 2);
    return value.find('\\') == value.npos;
}

bool readManagedPath(std::string_view token, BleLogBrowseRequest& work, bool directory) {
    std::string_view path;
    if (!stringToken(token,path)) return false;
    const auto parsed = managedPath(path);
    if (parsed.folder == ManagedFolder::Invalid || parsed.directory() != directory) return false;
    work.folder = parsed.folder;
    work.exported = parsed.folder == ManagedFolder::Export;
    work.dataset.assign(parsed.dataset);
    if (!parsed.name.empty()) {
        std::memcpy(work.name,parsed.name.data(),parsed.name.size());
        work.name[parsed.name.size()] = '\0';
    }
    return true;
}

bool readFileVersion(std::string_view token, uint64_t& version) {
    if (token.size() != 18 || token.front() != '"' || token.back() != '"') return false;
    for (const auto ch : token.substr(1,16)) {
        if (ch >= '0' && ch <= '9') version = (version << 4) | unsigned(ch - '0');
        else if (ch >= 'a' && ch <= 'f') version = (version << 4) | unsigned(ch - 'a' + 10);
        else return false;
    }
    return true;
}

const char* browseError(LogReadError error) {
    switch (error) {
        case LogReadError::None: return nullptr;
        case LogReadError::NoCard: return "unavailable";
        case LogReadError::Active: return "busy";
        case LogReadError::NotFound: return "not_found";
        case LogReadError::Changed: return "stale_state";
        case LogReadError::InvalidName:
        case LogReadError::Range: return "invalid_params";
        default: return "io_error";
    }
}

bool hasFix(const GpsSnapshot& gps) { return gps.reception == GpsReception::Fix && gps.fix.valid; }

const char* receptionName(GpsReception reception) {
    switch (reception) {
        case GpsReception::Waiting: return "waiting";
        case GpsReception::NoData: return "no_data";
        case GpsReception::NoFix: return "no_fix";
        case GpsReception::Fix: return "fix";
        case GpsReception::Unavailable: return "unavailable";
    }
    return "unavailable";
}
const char* cardName(CardState card) {
    switch (card) {
        case CardState::Unknown: return "unknown";
        case CardState::NoCard: return "no_card";
        case CardState::Mounted: return "mounted";
        case CardState::Unmounted: return "unmounted";
        case CardState::Unsupported: return "unsupported";
        case CardState::Failed: return "failed";
        case CardState::NeedsSetup: return "needs_setup";
    }
    return "unknown";
}

const char* loggerName(const BleLogView& log) {
    if (log.stopping) return "stopping";
    if (log.control_pending && log.recording.state == RecordingState::Stopped) return "starting";
    switch (log.recording.state) {
        case RecordingState::Stopped: return "stopped";
        case RecordingState::Starting: return "starting";
        case RecordingState::Recording: return "recording";
        case RecordingState::Paused: return "paused";
    }
    return "stopped";
}

const char* logFault(LogError error) {
    switch (error) {
        case LogError::None: return nullptr;
        case LogError::Io: return "io_error";
        case LogError::BufferFull: return "buffer_full";
        case LogError::Capacity: return "capacity";
        case LogError::Busy: return "busy";
        case LogError::Invalid: return "invalid_state";
        case LogError::SessionExists: return "session_exists";
    }
    return "io_error";
}

}

void NusRequests::poll(CommandTransport& transport, const NusState& state) {
    const auto current = transport.session();
    if (current != session_) {
        if ((browse_session_ && browse_session_ == session_) || bulk_kind_ != BulkKind::None || upload_open_)
            state.cancel_browse(state.log_owner);
        session_ = current;
        parser_.reset();
        input_offset_ = input_size_ = 0;
        response_ = Response::None;
        subscription_ = {};
        subscription_id_ = 0;
        batch_ = {};
        batch_index_ = 0;
        rect_.width = 0;
        bulk_kind_ = BulkKind::None;
        upload_open_ = false;
        upload_ = {};
        place_requested_ = place_sampled_ = reboot_pending_ = false;
        dataset_known_ = dataset_unavailable_ = dataset_requested_ = false;
        place_status_ = "unavailable";
        state_rev_ = 0;
    }
    if (browse_session_ && !sending()) {
        pollBrowse(transport,state);
        if (transport.session() != session_) return;
    }
    if (!session_) return;
    if (readingFile() && state.now - file_progress_at_ >= 15'000) {
        transport.close(session_);
        return;
    }
    if (upload_.active) {
        receiveUpload(transport,state);
        return;
    }
    if (state.geo && !sending()) pollPlace(state,false);

    if (transferring()) {
        if (sending()) sendResponse(transport,state.now);
        else if (bulk_kind_ != BulkKind::None) {
            if (!browse_session_ && bulk_started_) sendBulk(transport,state);
        } else if (!browse_session_) {
            if (rect_ready_ || rect_.y == rect_.height || packet_pos_ != packet_size_) sendRect(transport);
            else if (const auto* reason = requestRectBand(state)) failRect(transport,reason);
        }
        return;
    }

    if (!sending()) {
        if (!browse_session_ && batch_index_ && batch_.empty()) {
            startResponse(Response::BatchDone,parser_.request().id,batch_index_);
            batch_index_ = 0;
        }
        if (browse_session_ == 0 && !batch_.empty()) {
            if (!state.log || state.log->card != CardState::Mounted) {
                batch_ = {};
                batch_index_ = 0;
                replyError(parser_.request().id,-32010,"dataset unavailable","dataset_unavailable");
            } else if (!beginBatchItem(state)) {
                batch_ = {};
                batch_index_ = 0;
                replyError(parser_.request().id,-32010,"busy","busy");
            } else browse_kind_ = Browse::Batch;
        }
        if (!sending() && batch_.empty() && browse_session_ != session_ && input_offset_ == input_size_) {
            input_offset_ = 0;
            input_size_ = transport.read(session_, input_.data(), input_.size());
        }
        while (!sending() && batch_.empty() && browse_session_ != session_ && input_offset_ < input_size_) {
            const auto result = parser_.feed(static_cast<char>(input_[input_offset_++]));
            if (result == Result::TooLong) {
                transport.close(session_);
                return;
            }
            if (result != Result::Waiting && result != Result::Empty) {
                // Input can already be buffered when the transport revokes this session.
                if (transport.session() != session_) return;
                acceptRequest(transport, result, state);
                if (upload_.active || transport.session() != session_) return;
                break;
            }
        }
        if (!sending()) notify(state);
    }
    if (sending()) sendResponse(transport,state.now);
    if (!sending() && reboot_pending_) {
        reboot_pending_ = false;
        state.reboot(state.log_owner);
        return;
    }
    if (state.geo && !sending() && input_offset_ == input_size_) pollPlace(state,true);
}

void NusRequests::acceptRequest(CommandTransport& transport, Result result, const NusState& state) {
    const auto& request = parser_.request();
    const auto id = (result == Result::Ready || result == Result::InvalidParams) && !request.id.empty()
        ? request.id : std::string_view("null");
    const auto& binary = request.parameters.binary;
    if (binary.present) {
        if (result == Result::ParseError) return transport.close(session_);
        if (binary.mode.empty()) return replyError(id,-32602, "Invalid params");
        std::string_view format = "chunk_u16le;file";
        if (binary.mode != "\"single\"" ||
            (!binary.format.empty() && !stringToken(binary.format,format)) ||
            format.substr(0,format.find(';')) != "chunk_u16le")
            return transport.close(session_);
        upload_.active = true;
        file_progress_at_ = state.now;
        if (format != "chunk_u16le;file") return replyError(id,-32010,"unsupported","unsupported");
        if (binary.other || request.method != "fs.write") return replyError(id,-32602,"Invalid params");
    }

    execute(result,id,state);
}

void NusRequests::execute(Result result, std::string_view id, const NusState& state) {
    const auto& request = parser_.request();
    const auto error = [&](int code, const char* message, const char* reason = nullptr) {
        replyError(id,code,message,reason);
    };
    switch (result) {
        case Result::ParseError: return error(-32700, "Parse error");
        case Result::InvalidRequest: return error(-32600, "Invalid Request");
        case Result::InvalidParams: return error(-32602, "Invalid params");
        default: break;
    }
    const auto& params = request.parameters;
    const auto invalid = [&] { error(-32602, "Invalid params"); };
    if (request.method != "geo.names" && !params.regionEmpty()) return invalid();
    const bool mutation = !request.slash && (request.method == "fs.mkdir" || request.method == "fs.remove" ||
        request.method == "fs.move" || request.method == "fs.write" || request.method == "fs.cancel");
    if (mutation) return mutate(request,state);
    if (upload_open_) return error(-32010,"upload in progress","busy");
    if (request.method == "sys.info" || (!request.slash && request.method == "cfg.get")) {
        if (!params.empty()) return invalid();
        if (request.method == "sys.info") {
            response_data_ = state.ble_link_info ? state.ble_link_info(state.log_owner,session_) : BleLinkInfo{};
            const bool browsing = state.browse && state.browse_result && state.cancel_browse;
            return startResponse(Response::Info,id,(state.log_set ? InfoLogger : 0) |
                (browsing ? InfoBrowse : 0) | (state.geo ? InfoGeo : 0) |
                (state.reboot ? InfoReboot : 0) | (state.rect ? InfoRect : 0) |
                (state.files_write && browsing ? InfoWrite : 0));
        }
        const auto& settings = state.settings;
        response_data_ = ConfigValues{unsigned(LogIntervals[settings.log_interval]) * 1000,
            unsigned(FlushIntervals[settings.flush_interval]) * 1000, settings.utc_offset_hours * 60,
            settings.clock_mode == SystemClockMode::Gps};
        return startResponse(Response::Config,id);
    } else if (request.method == "live.get" || (!request.slash && request.method == "live.sub") ||
               (request.method == "log.get" && state.log)) {
        const bool subscribe = request.method == "live.sub";
        const bool logger_only = request.method == "log.get";
        const uint8_t available = GpsTopic | SystemTopic | (state.log ? LoggerTopic : 0) | (state.geo ? PlaceTopic : 0);
        const uint8_t topics = logger_only ? LoggerTopic :
            params.topics.empty() && !subscribe ? available : readTopics(params.topics);
        uint32_t interval = MinIntervalMs;
        if (!topics || (topics & ~available) || (logger_only && !params.empty()) || params.other || !params.file.empty() || !params.geoEmpty() ||
            !params.subscription.empty() || !params.target.empty() || !params.session.empty() ||
            (!params.interval.empty() && (!subscribe || !readUint32(params.interval, interval)))) return invalid();
        if (subscribe && (subscription_.topics || subscription_id_ == UINT32_MAX)) return error(-32010,"busy","busy");
        if (topics & (SystemTopic | PlaceTopic)) dataset_requested_ = state.geo;
        if (topics & PlaceTopic) {
            place_requested_ = true;
            pollPlace(state,false);
        }
        if (subscribe) {
            subscription_.topics = topics;
            subscription_.interval = std::max(interval, MinIntervalMs);
            subscription_.gps_at = state.now;
            subscription_.fix = hasFix(state.gps);
            subscription_.place_revision = place_revision_;
            rememberSystem(state);
            if (state.log) rememberLogger(*state.log);
            ++subscription_id_;
        }
        ++state_rev_;
        startLiveResponse(Response::Live,id,state,topics);
        if (subscribe) response_value_ |= InitialSubscription;
        return;
    } else if (!request.slash && request.method == "log.set" && state.log_set) {
        LogTarget target;
        if (params.target == "\"recording\"") target = LogTarget::Recording;
        else if (params.target == "\"paused\"") target = LogTarget::Paused;
        else if (params.target == "\"stopped\"") target = LogTarget::Stopped;
        else return invalid();
        uint32_t session = 0;
        const bool supplied = !params.session.empty();
        if (params.other || !params.file.empty() || !params.geoEmpty() || !params.topics.empty() || !params.interval.empty() || !params.subscription.empty() ||
            (supplied && !readUint32(params.session,session))) return invalid();
        const auto control = state.log_set(state.log_owner,target,session,supplied,state.clock_utc_ms != UINT64_MAX);
        switch (control.error) {
            case LogControlError::Busy: return error(-32010,"busy","busy");
            case LogControlError::Unavailable: return error(-32010,"unavailable","unavailable");
            case LogControlError::Stale: return error(-32010,"stale state","stale_state");
            case LogControlError::Invalid: return error(-32010,"invalid state","invalid_state");
            case LogControlError::None: break;
        }
        return startResponse(Response::LogControl,id,control.session_id);
    } else if (!request.slash && request.method == "sys.reboot" && state.reboot) {
        if (!params.empty()) return invalid();
        if (!state.log || !state.log->stopped() || browse_session_) return error(-32010,"busy","busy");
        reboot_pending_ = true;
        return startResponse(Response::Reboot,id);
    } else if (!request.slash && state.rect && request.method == "geo.rect") {
        uint32_t width, height;
        int32_t latitude, longitude;
        if (params.other || !params.file.empty() || !params.liveControlEmpty() || !params.points.empty() ||
            !readUint32(params.width,width) || !readUint32(params.height,height) || !width || !height ||
            !coordinate(params.latitude,900000000,latitude) || !coordinate(params.longitude,1800000000,longitude)) return invalid();
        if (width > BleRectMaxSide || height > BleRectMaxSide)
            return error(-32010,"limit exceeded","limit_exceeded");
        if (params.encoding.empty() || params.encoding == "\"rle\"") rect_rle_ = true;
        else if (params.encoding == "\"raw\"") rect_rle_ = false;
        else {
            if (params.encoding.front() != '"') return invalid();
            return error(-32010,"unsupported","unsupported");
        }
        rect_ = {latitude,longitude,static_cast<uint16_t>(width),static_cast<uint16_t>(height),0};
        rect_started_ = rect_ready_ = rect_end_ = false;
        rect_run_ = 0;
        if (const auto* reason = requestRectBand(state)) {
            rect_.width = 0;
            error(-32010,reason,reason);
        }
        return;
    } else if (!request.slash && state.rect && request.method == "geo.block") {
        BleLogBrowseRequest work;
        if (params.other || !params.file.empty() || !params.liveControlEmpty() || !params.rectEmpty() ||
            !params.points.empty() || !coordinate(params.latitude,900000000,work.latitude) ||
            !coordinate(params.longitude,1800000000,work.longitude)) return invalid();
        if (!state.log || state.log->card != CardState::Mounted)
            return error(-32010,"dataset unavailable","dataset_unavailable");
        work.kind = BleLogBrowseKind::GeoBlock;
        if (!requestBulk(state,work)) return error(-32010,"busy","busy");
        bulk_kind_ = BulkKind::Block;
        return;
    } else if (!request.slash && state.geo && request.method == "geo.names") {
        DatasetId id{};
        uint32_t rev = 0;
        auto regions = params.codes;
        if (params.other || !params.file.empty() || !params.liveControlEmpty() || !params.geoEmpty() ||
            (params.dataset.present && !readDatasetRef(params.dataset,id,rev)) || regions.size() < 2 ||
            regions.front() != '[' || regions.back() != ']') return invalid();
        regions.remove_prefix(1);
        regions.remove_suffix(1);
        auto remaining = regions;
        skipSpace(remaining);
        if (remaining.empty()) return invalid();
        unsigned count = 0;
        while (!remaining.empty()) {
            uint32_t code;
            if (!nextRegion(remaining,code)) return invalid();
            if (++count > MaxLookupPoints) return error(-32010,"limit exceeded","limit_exceeded");
        }
        if (!state.log || state.log->card != CardState::Mounted)
            return error(-32010,"dataset unavailable","dataset_unavailable");
        batch_ = regions;
        batch_regions_ = true;
        batch_index_ = 0;
        batch_dataset_ = id;
        batch_revision_ = rev;
        return;
    } else if (!request.slash && state.geo && (request.method == "geo.dataset" ||
               request.method == "geo.lookup" || request.method == "geo.batch")) {
        const bool dataset = request.method == "geo.dataset";
        const bool batch = request.method == "geo.batch";
        int32_t lat = 0,lon = 0;
        if (params.other || !params.file.empty() || !params.liveControlEmpty() || !params.rectEmpty()) return invalid();
        if (dataset && !params.geoEmpty()) return invalid();
        if (!dataset && !batch && (!params.points.empty() || !coordinate(params.latitude,900000000,lat) ||
                                   !coordinate(params.longitude,1800000000,lon))) return invalid();
        if (batch) {
            if (!params.latitude.empty() || !params.longitude.empty() || params.points.size()<2 ||
                params.points.front()!='[' || params.points.back()!=']') return invalid();
            auto points = params.points.substr(1,params.points.size()-2);
            skipSpace(points);
            unsigned count = 0;
            while (!points.empty()) {
                if (!nextPoint(points,lat,lon)) return invalid();
                skipSpace(points);
                if (++count > MaxLookupPoints) return error(-32010,"too many points","invalid_params");
            }
            if (!count) return invalid();
        }
        if (!state.log || state.log->card != CardState::Mounted)
            return error(-32010,"dataset unavailable","dataset_unavailable");
        if (batch) {
            batch_ = params.points.substr(1,params.points.size()-2);
            batch_regions_ = false;
            batch_index_ = batch_revision_ = 0;
        } else {
            if (!beginGeo(state,dataset ? BleLogBrowseKind::GeoDataset : BleLogBrowseKind::GeoPoint,lat,lon))
                return error(-32010,"busy","busy");
            browse_kind_ = Browse::Geo;
        }
        return;
    } else if (!request.slash && (request.method == "fs.list" || request.method == "log.point" ||
               request.method == "fs.read" || request.method == "log.info" || request.method == "log.record") &&
               state.browse && state.browse_result && state.cancel_browse) {
        if (params.other || !params.geoEmpty() || !params.liveControlEmpty()) return invalid();
        const auto& file = params.file;
        if (!file.mutationEmpty()) return invalid();
        BleLogBrowseRequest work;
        work.utc_offset_hours = state.settings.utc_offset_hours;
        if (request.method == "fs.list") {
            if (!file.id.empty() || !file.version.empty() || !file.index.empty() ||
                !file.offset.empty() || !file.length.empty() || !file.count.empty()) return invalid();
            const bool legacy = file.directory == "\"logs\"" || file.directory == "\"export\"";
            if (legacy) work.exported = file.directory == "\"export\"";
            else if (!readManagedPath(file.directory,work,true)) return invalid();
            if (!file.cursor.empty() && file.cursor != "null") {
                std::string_view cursor;
                if (!stringToken(file.cursor,cursor) || !managedName(cursor)) return invalid();
                std::memcpy(work.name,cursor.data(),cursor.size());
            }
            uint32_t limit = BleLogPageSize;
            if (!file.limit.empty() && !readUint32(file.limit,limit)) return invalid();
            if (!limit || limit > BleLogPageSize) return error(-32010,"invalid params","invalid_params");
            work.limit = static_cast<uint8_t>(limit);
        } else {
            if (!file.directory.empty() || !file.cursor.empty() || !file.limit.empty() ||
                !readFileVersion(file.version,work.version)) return invalid();
            if (request.method == "fs.read") {
                if (!file.index.empty() || !file.count.empty() ||
                    !(readManagedPath(file.id,work,false) || readName(file.id,work.name,&work.exported)) ||
                    !readUint32(file.offset,work.index) || !readUint32(file.length,work.length) ||
                    !work.length) return invalid();
                work.kind = BleLogBrowseKind::FileRead;
            } else {
                if (!file.offset.empty() || !file.length.empty()) return invalid();
                if (readManagedPath(file.id,work,false)) {
                    if (work.folder != ManagedFolder::Logs) return invalid();
                } else if (!readName(file.id,work.name)) return invalid();
                if (request.method == "log.info") {
                    if (!file.index.empty() || !file.count.empty()) return invalid();
                    work.kind = BleLogBrowseKind::LogInfo;
                    work.bytes = rect_band_.bytes();
                } else {
                    if (!readUint32(file.index,work.index)) return invalid();
                    if (request.method == "log.record") {
                        if (!readUint32(file.count,work.length) || !work.length) return invalid();
                        work.kind = BleLogBrowseKind::LogRecords;
                    } else {
                        if (!file.count.empty()) return invalid();
                        work.kind = BleLogBrowseKind::Point;
                    }
                }
            }
        }
        if (!state.log || state.log->card != CardState::Mounted) return error(-32010,"unavailable","unavailable");
        if (work.kind == BleLogBrowseKind::FileRead || work.kind == BleLogBrowseKind::LogRecords) {
            if (!requestBulk(state,work)) return error(-32010,"busy","busy");
            bulk_kind_ = work.kind == BleLogBrowseKind::LogRecords ? BulkKind::Records : BulkKind::File;
            file_progress_at_ = state.now;
            return;
        }
        work.session = session_;
        work.log = &log_reply_;
        if (browse_session_ || !state.browse(state.log_owner,work)) return error(-32010,"busy","busy");
        browse_session_ = session_;
        browse_kind_ = Browse::Log;
        return;
    } else if (!request.slash && request.method == "live.unsub") {
        uint32_t id_to_remove = 0;
        if (params.other || !params.file.empty() || !params.geoEmpty() || !params.topics.empty() || !params.interval.empty() ||
            !params.target.empty() || !params.session.empty() || !readUint32(params.subscription, id_to_remove)) return invalid();
        if (!id_to_remove || id_to_remove > subscription_id_) return error(-32010,"invalid params","invalid_params");
        const bool removed = id_to_remove == subscription_id_ && subscription_.topics;
        if (removed) subscription_ = {};
        return startResponse(Response::Unsubscribe,id,removed);
    } else if (request.method == "log.get" || (!request.slash && (request.method == "geo.rect" || request.method == "geo.block" ||
               request.method == "fs.read" ||
               request.method == "geo.dataset" || request.method == "geo.lookup" || request.method == "geo.names" ||
               request.method == "geo.batch" || request.method == "fs.list" ||
               request.method == "log.point" || request.method == "log.info" || request.method == "log.record" ||
               request.method == "log.set" || request.method == "sys.reboot"))) {
        return error(-32010,"unsupported","unsupported");
    } else return error(-32601, "Method not found");
}

void NusRequests::mutate(const NusRequestParser::Request& request, const NusState& state) {
    const auto invalid = [&] { replyError(request.id,-32602,"Invalid params"); };
    const auto& params = request.parameters;
    const auto& file = params.file;
    if (!state.files_write || !state.browse || !state.browse_result || !state.cancel_browse)
        return replyError(request.id,-32010,"unsupported","unsupported");
    if (browse_session_ || state.file_transfer_busy)
        return replyError(request.id,-32010,"busy","busy");
    if (!state.log || state.log->card != CardState::Mounted)
        return replyError(request.id,-32010,"unavailable","unavailable");
    if (params.other || !params.geoEmpty() || !params.liveControlEmpty() ||
        !file.directory.empty() || !file.cursor.empty() || !file.limit.empty() || !file.id.empty() ||
        !file.version.empty() || !file.index.empty() || !file.length.empty() || !file.count.empty()) return invalid();

    using Op = BleFileMutation::Operation;
    const auto method = request.method;
    if (upload_open_ && method != "fs.write" && method != "fs.cancel")
        return replyError(request.id,-32010,"upload in progress","busy");

    const auto copyPath = [](std::string_view token, char (&out)[ManagedPathBytes]) {
        std::string_view path;
        if (!stringToken(token,path) || path.empty() || path.size() >= sizeof(out) || path.find('\0') != path.npos) return false;
        if (path.size() > 1 && path.back() == '/') path.remove_suffix(1);
        std::memcpy(out,path.data(),path.size());
        out[path.size()] = '\0';
        return true;
    };
    mutation_ = {};
    if (method == "fs.cancel") {
        if (!file.empty()) return invalid();
        mutation_.operation = Op::Cancel;
    } else {
        if (!copyPath(file.path,mutation_.path)) return invalid();
        if (method == "fs.write") {
            if (!upload_.active || !file.to.empty() || !readUint32(file.offset,mutation_.offset) || !readUint32(file.total,mutation_.total) ||
                mutation_.offset > mutation_.total) return invalid();
            mutation_.operation = Op::Write;
            mutation_.bytes = transferBytes();
            return; // The binary terminator must arrive before Storage receives the write.
        } else {
            if (!file.total.empty() || !file.offset.empty()) return invalid();
            if (method == "fs.move") {
                if (!copyPath(file.to,mutation_.target)) return invalid();
                mutation_.operation = Op::Move;
            } else {
                if (!file.to.empty()) return invalid();
                mutation_.operation = method == "fs.mkdir" ? Op::Mkdir : Op::Remove;
            }
        }
    }
    submitMutation(request.id,state);
}

void NusRequests::receiveUpload(CommandTransport& transport, const NusState& state) {
    if (input_offset_ == input_size_) {
        input_offset_ = 0;
        input_size_ = transport.read(session_, input_.data(), input_.size());
    }
    const auto id = parser_.request().id;
    while (input_offset_ < input_size_) {
        file_progress_at_ = state.now;
        if (upload_.remaining) {
            const auto count = std::min<size_t>(upload_.remaining,input_size_ - input_offset_);
            // A rejected request still consumes its binary stream without using the shared work area.
            if (!sending()) {
                std::memcpy(transferBytes() + mutation_.size,input_.data() + input_offset_,count);
                mutation_.size += count;
            }
            input_offset_ += count;
            upload_.remaining -= count;
            continue;
        }
        const auto byte = input_[input_offset_++];
        if (upload_.low < 0) {
            upload_.low = byte;
            continue;
        }
        upload_.remaining = uint16_t(upload_.low | (uint16_t(byte) << 8));
        upload_.low = -1;
        if (!upload_.remaining) {
            upload_ = {};
            if (sending()) return;
            if (!mutation_.size && mutation_.total) return replyError(id,-32602,"Invalid params");
            if (state.file_transfer_busy) return replyError(id,-32010,"busy","busy");
            return submitMutation(id,state);
        }
        if (!sending() && (mutation_.size + upload_.remaining > UploadChunkBytes ||
                           mutation_.size + upload_.remaining > mutation_.total - mutation_.offset))
            replyError(id,-32602,"Invalid params");
    }
}

void NusRequests::submitMutation(std::string_view id, const NusState& state) {
    BleLogBrowseRequest work{};
    work.session = session_;
    work.kind = BleLogBrowseKind::Mutation;
    work.mutation = &mutation_;
    work.upload_open = &upload_open_reply_;
    if (!state.browse(state.log_owner,work)) return replyError(id,-32010,"busy","busy");
    browse_session_ = session_;
    browse_kind_ = Browse::Mutation;
    file_progress_at_ = state.now;
}

void NusRequests::pollBrowse(CommandTransport& transport,const NusState& state) {
    LogReadError error;
    if (!state.browse_result(state.log_owner,error)) return;
    const auto origin = browse_session_;
    browse_session_ = 0;
    if (origin != session_) return;
    if (browse_kind_ == Browse::Rect) return rectReply(transport,error);
    if (browse_kind_ == Browse::Bulk) return bulkReply(transport,state,error);
    if (browse_kind_ == Browse::Mutation) {
        const auto id = parser_.request().id;
        upload_open_ = error == LogReadError::None && upload_open_reply_;
        if (error == LogReadError::Active) return replyError(id,-32010,"path is read only","read_only");
        if (const auto* reason = browseError(error)) return replyError(id,-32010,reason,reason);
        if (mutation_.operation == BleFileMutation::Operation::Write)
            return startResponse(Response::Upload,id,mutation_.offset + mutation_.size);
        return startResponse(Response::Mutation,id);
    }

    if (browse_kind_ != Browse::Log) {
        using GeoError = BleGeoReply::Error;
        if (error != LogReadError::None) geo_reply_.error = BleGeoReply::Error::Unavailable;
        const bool valid = geo_reply_.error == GeoError::None || geo_reply_.error == GeoError::NotFound;
        const bool dataset_valid = valid || geo_reply_.error == GeoError::Stale;
        const bool batch = browse_kind_ == Browse::Batch;
        const auto previous_revision = dataset_revision_;
        dataset_known_ = true;
        if (geo_reply_.error != GeoError::TooLarge) {
            dataset_ = dataset_valid ? geo_reply_.dataset : DatasetId{};
            dataset_revision_ = dataset_valid ? geo_reply_.revision : 0;
            dataset_unavailable_ = !dataset_valid;
        }
        if (browse_kind_ != Browse::Live &&
            ((dataset_valid && previous_revision != dataset_revision_) || geo_reply_.error == GeoError::Unavailable)) {
            const char* status = dataset_valid && hasFix(state.gps) ? "pending" : "unavailable";
            if (std::string_view(place_status_) != status) ++place_revision_;
            place_status_ = status;
            place_sampled_ = false;
        }
        if (browse_kind_ == Browse::DatasetState) return;
        if (browse_kind_ == Browse::Live) {
            if (!place_sampled_ || !hasFix(state.gps) || !state.log || state.log->card != CardState::Mounted) return;
            const char* status = valid ? (geo_reply_.code ? "ok" : "out_of_coverage") : "unavailable";
            if (std::string_view(place_status_) != status || (valid &&
                (live_place_.code != geo_reply_.code || live_place_.dataset != geo_reply_.dataset ||
                 live_place_.revision != geo_reply_.revision ||
                 std::strcmp(live_place_.language,geo_reply_.language)))) ++place_revision_;
            place_requested_ = false;
            live_place_ = geo_reply_;
            place_fix_ = lookup_fix_;
            place_status_ = status;
            return;
        }

        const auto& request = parser_.request();
        if (batch && (geo_reply_.error == GeoError::Stale ||
            (valid && batch_index_ && (batch_dataset_ != geo_reply_.dataset ||
                batch_revision_ != geo_reply_.revision || std::strcmp(batch_wordbook_,geo_reply_.language))))) {
            batch_ = {};
            batch_index_ = 0;
            return replyError(request.id,-32010,"stale state","stale_state");
        }
        if (!valid) {
            batch_ = {};
            batch_index_ = 0;
            if (geo_reply_.error == GeoError::TooLarge)
                return replyError(request.id,-32010,"place names exceed reply capacity","size_limit");
            return replyError(request.id,-32010,"dataset unavailable","dataset_unavailable");
        }
        if (batch) {
            if (!batch_index_) {
                batch_dataset_ = geo_reply_.dataset;
                batch_revision_ = geo_reply_.revision;
                std::memcpy(batch_wordbook_,geo_reply_.language,sizeof(batch_wordbook_));
            }
            return startResponse(Response::BatchItem,request.id,batch_index_++);
        }
        return startResponse(request.method == "geo.dataset" ? Response::Dataset : Response::Lookup,request.id);
    }

    const auto& request = parser_.request();
    if (const auto* reason = browseError(error)) return replyError(request.id,-32010,reason,reason);
    if (request.method == "log.info") return startResponse(Response::LogInfo,request.id);
    startResponse(request.method == "log.point" ? Response::LogPoint : Response::LogList,request.id);
}

void NusRequests::failRect(CommandTransport& transport,const char* reason) {
    rect_.width = 0;
    if (rect_started_) transport.close(session_);
    else replyError(parser_.request().id,-32010,reason,reason);
}

const char* NusRequests::requestRectBand(const NusState& state) {
    if (!state.log || state.log->card != CardState::Mounted) return "dataset_unavailable";
    if (browse_session_) return "busy";
    BleLogBrowseRequest work;
    work.band = &rect_band_;
    work.rect = rect_;
    work.session = session_;
    if (!state.browse(state.log_owner,work)) return "busy";
    browse_session_ = session_;
    browse_kind_ = Browse::Rect;
    return nullptr;
}

void NusRequests::rectReply(CommandTransport& transport,LogReadError error) {
    if (error != LogReadError::None || !rect_band_.available ||
        rect_band_.width != rect_.width || !rect_band_.height ||
        rect_band_.height > rect_.height-rect_.y ||
        size_t(rect_band_.width)*rect_band_.height > rect_band_.cells.size()) {
        dataset_ = {};
        dataset_revision_ = 0;
        dataset_known_ = dataset_unavailable_ = true;
        place_sampled_ = false;
        place_status_ = "unavailable";
        ++place_revision_;
        return failRect(transport,"dataset_unavailable");
    }
    if (rect_started_ && (rect_dataset_ != rect_band_.dataset || rect_rev_ != rect_band_.rev))
        return failRect(transport,"stale_state");
    rect_cell_ = 0;
    rect_ready_ = true;
    if (rect_started_) return;
    rect_started_ = true;
    rect_dataset_ = rect_band_.dataset;
    rect_rev_ = rect_band_.rev;
    startResponse(Response::RectHeader,parser_.request().id);
}

void NusRequests::sendRect(CommandTransport& transport) {
    if (packet_pos_ == packet_size_) {
        if (rect_end_) {
            startResponse(Response::RectDone,parser_.request().id,uint32_t(rect_.width)*rect_.height);
            rect_.width = 0;
            return;
        }
        static_assert(BleRectChunkBytes + 2 <= std::tuple_size_v<decltype(packet_)>);
        constexpr size_t end = BleRectChunkBytes + 2;
        packet_pos_ = 0;
        packet_size_ = 2;
        const auto put = [&](uint32_t value,unsigned size) {
            for (unsigned i=0; i<size; ++i) packet_[packet_size_++] = value>>(i*8);
        };
        const auto flush_run = [&] {
            put(rect_run_,2);
            put(rect_code_,4);
            rect_run_ = 0;
        };
        if (rect_ready_) {
            const size_t cells = size_t(rect_band_.width)*rect_band_.height;
            while (rect_cell_ < cells && packet_size_ + (rect_rle_ ? 6 : 4) <= end) {
                const auto code = rect_band_.cells[rect_cell_];
                if (!rect_rle_) put(code,4);
                else {
                    if (rect_run_ && (rect_code_ != code || rect_run_ == UINT16_MAX)) flush_run();
                    rect_code_ = code;
                    ++rect_run_;
                }
                ++rect_cell_;
            }
            if (rect_cell_ == cells) {
                rect_.y += rect_band_.height;
                rect_ready_ = false;
            }
        }
        // Keep an open run across bands. The final count is independent of the SD and NUS boundaries.
        if (rect_.y == rect_.height && rect_run_ && packet_size_ + 6 <= end) flush_run();
        const auto payload = packet_size_ - 2;
        if (!payload && rect_.y < rect_.height) {
            packet_size_ = 0;
            return;
        }
        packet_[0] = static_cast<uint8_t>(payload);
        packet_[1] = static_cast<uint8_t>(payload >> 8);
        rect_end_ = !payload;
    }
    packet_pos_ += transport.write(session_,packet_.data()+packet_pos_,packet_size_-packet_pos_);
}

bool NusRequests::requestBulk(const NusState& state,BleLogBrowseRequest& work) {
    if (browse_session_) return false;
    work.bulk = &bulk_;
    work.bytes = rect_band_.bytes();
    work.session = session_;
    if (!state.browse(state.log_owner,work)) return false;
    browse_session_ = session_;
    browse_kind_ = Browse::Bulk;
    if (work.kind != BleLogBrowseKind::BulkNext) {
        bulk_started_ = false;
        bulk_sent_ = 0;
    }
    return true;
}

void NusRequests::bulkReply(CommandTransport& transport,const NusState& state,LogReadError error) {
    const bool block = bulk_kind_ == BulkKind::Block;
    const auto id = parser_.request().id;
    if (error != LogReadError::None) {
        if (bulk_started_) {
            state.cancel_browse(state.log_owner);
            transport.close(session_);
            return;
        }
        bulk_kind_ = BulkKind::None;
        const auto* reason = block
            ? (error == LogReadError::Unsupported ? "unsupported" : "dataset_unavailable")
            : browseError(error);
        return replyError(id,-32010,reason,reason);
    }
    bulk_pos_ = 0;
    if (bulk_started_) return;
    if (!bulk_.total_bytes) return finishBulk();
    bulk_started_ = true;
    startResponse(block ? Response::BlockHeader : Response::FileHeader,id);
}

void NusRequests::finishBulk() {
    auto response = Response::FileDone;
    if (bulk_kind_ == BulkKind::Block) response = Response::BlockDone;
    if (bulk_kind_ == BulkKind::Records) response = Response::RecordsDone;
    bulk_kind_ = BulkKind::None;
    startResponse(response,parser_.request().id);
}

void NusRequests::sendBulk(CommandTransport& transport,const NusState& state) {
    if (packet_pos_ == packet_size_) {
        const size_t data_end = 2 + bulk_.chunk_bytes;
        const bool last = bulk_sent_ + bulk_.chunk_bytes == bulk_.total_bytes;
        const size_t end = data_end + (last ? 2 : 0);
        if (bulk_pos_ == end) {
            bulk_sent_ += bulk_.chunk_bytes;
            if (last) return finishBulk();
            BleLogBrowseRequest work;
            work.kind = BleLogBrowseKind::BulkNext;
            if (!requestBulk(state,work)) {
                state.cancel_browse(state.log_owner);
                transport.close(session_);
            }
            return;
        }
        const auto limit = std::min<size_t>(packet_.size(),transport.maxWriteSize(session_));
        if (!limit) return;
        packet_pos_ = packet_size_ = 0;
        while (packet_size_ < limit && bulk_pos_ < end) {
            if (bulk_pos_ < 2) {
                packet_[packet_size_++] = bulk_.chunk_bytes >> (bulk_pos_++ * 8);
            } else if (bulk_pos_ < data_end) {
                const auto count = std::min(limit - packet_size_,data_end - bulk_pos_);
                std::memcpy(packet_.data()+packet_size_,rect_band_.bytes()+bulk_pos_-2,count);
                packet_size_ += count;
                bulk_pos_ += count;
            } else {
                packet_[packet_size_++] = 0;
                ++bulk_pos_;
            }
        }
    }
    const auto sent = transport.write(session_,packet_.data()+packet_pos_,packet_size_-packet_pos_);
    packet_pos_ += sent;
    if (sent && readingFile()) file_progress_at_ = state.now;
}

bool NusRequests::beginGeo(const NusState& state,BleLogBrowseKind kind,int32_t latitude,int32_t longitude) {
    BleLogBrowseRequest work;
    work.kind = kind;
    work.latitude = latitude;
    work.longitude = longitude;
    return beginGeo(state,work);
}

bool NusRequests::beginBatchItem(const NusState& state) {
    if (!batch_regions_) {
        int32_t lat,lon;
        return nextPoint(batch_,lat,lon) && beginGeo(state,BleLogBrowseKind::GeoPoint,lat,lon);
    }
    uint32_t code;
    if (!nextRegion(batch_,code)) return false;
    BleLogBrowseRequest work;
    work.kind = BleLogBrowseKind::GeoRegion;
    work.region = {batch_dataset_,batch_revision_,code};
    return beginGeo(state,work);
}

bool NusRequests::beginGeo(const NusState& state,BleLogBrowseRequest& work) {
    if (browse_session_) return false;
    work.geo = &geo_reply_;
    work.title_language = state.settings.language;
    work.session = session_;
    if (!state.browse(state.log_owner,work)) return false;
    browse_session_ = session_;
    return true;
}

void NusRequests::pollPlace(const NusState& state,bool schedule) {
    const auto card = state.log ? state.log->card : CardState::Unknown;
    const bool mounted = card == CardState::Mounted;
    const bool was_unavailable = dataset_unavailable_;
    const bool fix = hasFix(state.gps);
    if (!mounted) {
        dataset_ = {};
        dataset_revision_ = 0;
        dataset_known_ = false;
        dataset_unavailable_ = card != CardState::Unknown;
    } else if (!dataset_known_) dataset_unavailable_ = false;
    const char* status = !mounted || !fix ? "unavailable"
                         : !place_sampled_ && (!dataset_known_ || dataset_revision_) ? "pending" : place_status_;
    if (!fix || !mounted) place_sampled_ = false;
    if ((!fix || !mounted || !place_sampled_) && (std::string_view(place_status_) != status || was_unavailable != dataset_unavailable_)) {
        place_status_ = status;
        ++place_revision_;
    }
    if (!schedule || !mounted || transferring() || upload_open_ || browse_session_ || !batch_.empty() || batch_index_ || sending()) return;
    if (!fix || (!place_requested_ && !(subscription_.topics & PlaceTopic))) {
        if (dataset_requested_ && !dataset_known_ && beginGeo(state,BleLogBrowseKind::GeoDataset))
            browse_kind_ = Browse::DatasetState;
        return;
    }
    if (place_sampled_ && (lookup_fix_ == state.gps.sample_seq || state.now-place_attempt_ms_ < MinIntervalMs)) return;
    if (!std::isfinite(state.gps.fix.latitude) || !std::isfinite(state.gps.fix.longitude)) return;
    const auto lat = std::llround(state.gps.fix.latitude*1e7);
    const auto lon = std::llround(state.gps.fix.longitude*1e7);
    if (lat < -900000000 || lat > 900000000 || lon < -1800000000 || lon > 1800000000) return;
    if (beginGeo(state,BleLogBrowseKind::GeoLivePoint,lat,lon)) {
        browse_kind_ = Browse::Live;
        lookup_fix_ = state.gps.sample_seq;
        place_attempt_ms_ = state.now;
        place_sampled_ = true;
    }
}

void NusRequests::notify(const NusState& state) {
    const auto& gps = state.gps;
    const bool fix = hasFix(gps);
    const bool system_updated = (subscription_.topics & SystemTopic) && systemChanged(state);
    const bool gps_updated = (subscription_.topics & GpsTopic) &&
        (fix != subscription_.fix || state.now - subscription_.gps_at >= subscription_.interval);
    const bool logger_updated = (subscription_.topics & LoggerTopic) && state.log && loggerChanged(*state.log);
    const bool place_updated = (subscription_.topics & PlaceTopic) && place_revision_ != subscription_.place_revision;
    if (!system_updated && !gps_updated && !logger_updated && !place_updated) return;

    const bool send_gps = gps_updated && ((!system_updated && !logger_updated) || fix != subscription_.fix);
    const bool send_place = place_updated && !send_gps && !system_updated && !logger_updated;
    if (send_place) subscription_.place_revision = place_revision_;
    if (send_gps) {
        subscription_.fix = fix;
        subscription_.gps_at = state.now;
    } else {
        if (system_updated) rememberSystem(state);
        if (logger_updated) rememberLogger(*state.log);
    }

    ++state_rev_;
    startLiveResponse(Response::Notification,{},state,
        send_gps ? GpsTopic : send_place ? PlaceTopic : (system_updated ? SystemTopic : 0) | (logger_updated ? LoggerTopic : 0));
}

bool NusRequests::systemChanged(const NusState& state) const {
    const auto& old = subscription_.battery;
    const auto& current = state.battery;
    return subscription_.utc_offset_hours != state.settings.utc_offset_hours ||
        subscription_.clock_revision != state.clock_revision ||
        subscription_.dataset_revision != dataset_revision_ || subscription_.card != (state.log ? state.log->card : CardState::Unknown) || old.percent != current.percent ||
        old.charge_known != current.charge_known || (current.charge_known && old.charging != current.charging);
}

void NusRequests::rememberSystem(const NusState& state) {
    subscription_.battery = state.battery;
    subscription_.utc_offset_hours = state.settings.utc_offset_hours;
    subscription_.dataset_revision = dataset_revision_;
    subscription_.clock_revision = state.clock_revision;
    subscription_.card = state.log ? state.log->card : CardState::Unknown;
}

bool NusRequests::loggerChanged(const BleLogView& log) const {
    return subscription_.recording != log.recording.state ||
           subscription_.logger_card != log.card ||
           subscription_.log_revision != log.log.revision || subscription_.log_id != log.session_id ||
           subscription_.log_error != log.error || subscription_.dropped != log.recording.dropped ||
           subscription_.log_pending != log.control_pending || subscription_.stopping != log.stopping;
}

void NusRequests::rememberLogger(const BleLogView& log) {
    subscription_.recording = log.recording.state;
    subscription_.logger_card = log.card;
    subscription_.log_revision = log.log.revision;
    subscription_.log_id = log.session_id;
    subscription_.log_error = log.error;
    subscription_.dropped = log.recording.dropped;
    subscription_.log_pending = log.control_pending;
    subscription_.stopping = log.stopping;
}

namespace {

void writeDatasetRef(NusJsonWriter& json,const DatasetId& id,uint32_t rev) {
    json.object();
    json.field("id",id.view());
    json.field("rev",rev);
    json.end();
}

void writeStrings(NusJsonWriter& json,const char* text,unsigned count) {
    json.array();
    for (unsigned i=0; i<count; ++i) {
        const std::string_view name(text);
        json.value(name);
        text += name.size()+1;
    }
    json.end();
}

void writeScaled(NusJsonWriter& json,const char* key,double value,double scale,bool known) {
    const auto rounded = std::round(value * scale);
    json.key(key);
    if (known && std::isfinite(rounded) && rounded >= INT32_MIN && rounded <= INT32_MAX)
        json.value(static_cast<int32_t>(rounded));
    else json.null();
}

} // namespace

void NusRequests::writePlace(NusJsonWriter& json,const BleGeoReply& reply,const char* status,
                             uint32_t fix,bool has_fix,bool include_context) const {
    json.object();
    json.field("status",status);
    json.numberOrNull("sequence",fix,has_fix);
    const std::string_view name(status);
    if (name == "ok" || name == "out_of_coverage" || name == "not_found") {
        if (include_context) {
            json.key("dataset");
            writeDatasetRef(json,reply.dataset,reply.revision);
            json.field("wordbook",reply.language);
        }
        json.field("code",reply.code);
        json.key("names");
        writeStrings(json,reply.text,reply.count);
        if (name == "ok") {
            json.key("lines");
            json.array();
            json.value(reply.lines[0]);
            json.value(reply.lines[1]);
            json.end();
        }
    } else if (name == "unavailable" && dataset_unavailable_) {
        json.field("reason","dataset_unavailable");
    }
    json.end();
}

void NusRequests::writeTopics(NusJsonWriter& json,const LiveSnapshot& state,uint8_t topics) const {
    if (topics & GpsTopic) {
        const auto& gps = state.gps;
        const auto& sample = gps.fix;
        const bool fix = hasFix(gps);
        json.key("gps");
        json.object();
        json.field("fix",fix);
        json.numberOrNull("sequence",gps.sample_seq,fix);
        json.field("reception",receptionName(gps.reception));
        json.numberOrNull("age",state.now - gps.received_at_ms,gps.received);
        writeScaled(json,"lat",sample.latitude,1e7,fix);
        writeScaled(json,"lon",sample.longitude,1e7,fix);
        json.numberOrNull("timestamp",sample.utc_epoch_ms,(sample.fields & GpsTime) && sample.utc_epoch_ms != UINT64_MAX);
        writeScaled(json,"speed",sample.speed_kmh,10000.0/36.0,fix && (sample.fields & GpsSpeed));
        writeScaled(json,"heading",sample.course_deg,100,fix && (sample.fields & GpsCourse));
        writeScaled(json,"altitude",sample.altitude_m,1000,fix && (sample.fields & GpsAltitude));
        json.numberOrNull("satellites",sample.satellites,sample.fields & GpsSatellites);
        writeScaled(json,"hdop",sample.hdop,100,sample.fields & GpsHdop);
        json.end();
    }
    if (topics & SystemTopic) {
        json.key("system");
        json.object();
        json.field("mode","ble_remote");
        json.numberOrNull("clock",state.clock_utc_ms,state.clock_utc_ms != UINT64_MAX);
        json.field("timezone",state.utc_offset_hours * 60);
        json.field("sd",cardName(state.log.card));
        json.numberOrNull("battery",state.battery.percent,state.battery.percent >= 0 && state.battery.percent <= 100);
        json.key("charging");
        if (state.battery.charge_known) json.value(state.battery.charging);
        else json.null();
        json.key("dataset");
        if (dataset_revision_) writeDatasetRef(json,dataset_,dataset_revision_);
        else json.null();
        json.end();
    }
    if (topics & LoggerTopic) {
        const auto& log = state.log;
        json.key("logger");
        json.object();
        json.field("state",loggerName(log));
        json.numberOrNull("session",log.session_id,log.session_id != 0);
        json.numberOrNull("started",log.started_utc_ms,log.started_utc_ms != UINT64_MAX);
        json.field("elapsed",log.recording.elapsed_ms);
        json.field("saved",log.log.saved);
        json.field("buffered",log.log.buffered);
        json.field("capacity",LogBufferCount);
        json.field("dropped",log.recording.dropped);
        json.key("filename");
        if (log.log.name[0] && !(log.control_pending && log.recording.state == RecordingState::Stopped))
            json.value(log.log.name);
        else json.null();
        json.key("fault");
        if (const auto* error = logFault(log.error == LogError::None ? log.log.error : log.error)) json.value(error);
        else json.null();
        json.key("actions");
        json.array();
        constexpr const char* names[]{"start","pause","resume","stop"};
        constexpr LogAction actions[]{LogAction::Start,LogAction::Pause,LogAction::Resume,LogAction::Stop};
        for (unsigned i=0; i<4; ++i) if (log.allowed(actions[i])) json.value(names[i]);
        json.end();
        json.end();
    }
    if (topics & PlaceTopic) {
        json.key("place");
        const std::string_view status(place_status_);
        writePlace(json,live_place_,place_status_,place_fix_,status=="ok" || status=="out_of_coverage");
    }
}

void NusRequests::writeLogPoint(NusJsonWriter& json,const BleLogBrowseReply& reply) const {
    const auto* record = reply.record;
    const auto flags = record[27];
    json.object();
    json.key("point");
    json.object();
    json.numberOrNull("time",logGet(record,8),flags & GpsTime);
    json.field("lat",static_cast<int32_t>(logGet(record+8,4)));
    json.field("lon",static_cast<int32_t>(logGet(record+12,4)));
    json.numberOrNull("altitude",static_cast<int32_t>(logGet(record+16,4)),flags & GpsAltitude);
    json.numberOrNull("speed",logGet(record+20,2) * 10,flags & GpsSpeed);
    json.numberOrNull("heading",logGet(record+22,2),flags & GpsCourse);
    json.numberOrNull("hdop",logGet(record+24,2),flags & GpsHdop);
    json.numberOrNull("satellites",record[26],flags & GpsSatellites);
    json.end();
    json.end();
}

void NusRequests::writeLogList(NusJsonWriter& json,const BleLogBrowseReply& reply) const {
    const auto token = parser_.request().parameters.file.directory;
    std::string_view path;
    stringToken(token,path);
    const bool absolute = !path.empty() && path.front() == '/';
    const bool exported = path == "export";
    if (absolute && path.size() > 1 && path.back() == '/') path.remove_suffix(1);
    json.object();
    json.key("files");
    json.array();
    for (unsigned i=0; i<reply.count; ++i) {
        const auto& file = reply.files[i];
        json.object();
        if (absolute) {
            const auto full = TemporaryPath({path,path == "/" ? "" : "/",file.name});
            json.field("id",full.view());
            json.field("directory",file.directory);
        } else if (exported) {
            constexpr std::string_view prefix = "export/";
            char id[prefix.size() + BleFileNameBytes];
            const std::string_view name(file.name);
            std::memcpy(id,prefix.data(),prefix.size());
            std::memcpy(id+prefix.size(),name.data(),name.size());
            json.field("id",std::string_view(id,prefix.size()+name.size()));
        } else json.field("id",file.name);
        json.field("name",file.name);
        json.field("size",file.size_bytes);
        if (path == "logs" || path == ManagedLogs) {
            const bool count_known = file.size_bytes >= LogHeaderBytes;
            json.numberOrNull("records",count_known ? (file.size_bytes - LogHeaderBytes) / LogRecordBytes : 0,count_known);
        }
        json.numberOrNull("modified",file.modified_utc_ms,file.modified_utc_ms != UINT64_MAX);
        char version[16];
        constexpr char hex[] = "0123456789abcdef";
        for (unsigned digit=0; digit<sizeof(version); ++digit)
            version[digit] = hex[(file.version >> (60 - digit*4)) & 15];
        json.field("version",std::string_view(version,sizeof(version)));
        json.field("readable",file.readable);
        json.end();
    }
    json.end();
    json.key("continuation");
    if (reply.has_older && reply.count) json.value(reply.files[reply.count-1].name);
    else json.null();
    json.end();
}

void NusRequests::writeRectHeader(NusJsonWriter& json) const {
    json.object();
    json.field("index",0);
    json.key("grid");
    json.object();
    json.field("north",rect_band_.latitude_e9);
    json.field("west",rect_band_.longitude_e9);
    json.field("east",rect_band_.east_e9);
    json.field("south",rect_band_.south_e9);
    json.field("width",rect_.width);
    json.field("height",rect_.height);
    json.key("dataset");
    writeDatasetRef(json,rect_dataset_,rect_rev_);
    json.end();
    json.key("binary");
    json.object();
    json.field("mode","single");
    if (rect_rle_) json.field("format","chunk_u16le;rle;grid");
    json.end();
    json.end();
}

void NusRequests::writeBulkHeader(NusJsonWriter& json) const {
    json.object();
    json.field("index",0);
    if (response_ == Response::BlockHeader) {
        const auto& block = bulk_.block;
        json.key("grid");
        json.object();
        json.field("north",block.latitude_e9);
        json.field("west",block.longitude_e9);
        json.field("east",block.east_e9);
        json.field("south",block.south_e9);
        json.field("width",block.width);
        json.field("height",block.height);
        json.key("dataset");
        writeDatasetRef(json,block.dataset,block.rev);
        json.end();
        json.key("block");
        json.object();
        json.field("chunk",block.chunk_index);
        json.field("number",block.block_index);
        json.field("square",block.square_unit);
        json.end();
    }
    json.key("binary");
    json.object();
    json.field("mode","single");
    json.end();
    json.end();
}

void NusRequests::writeInfo(NusJsonWriter& json) const {
    const auto capabilities = response_value_;
    json.object();
    writeCommandInfo(json,"ble_remote");
    const auto& link = std::get<BleLinkInfo>(response_data_);
    if (link.mtu) {
        json.key("ble");
        json.object();
        json.field("mtu",link.mtu);
        json.field("payload",std::min<size_t>(link.notify_payload,packet_.size()));
        json.field("period",uint32_t(link.interval) * 1250);
        json.field("latency",link.latency);
        json.field("timeout",uint32_t(link.timeout) * 10);
        if (link.tx_phy && link.rx_phy) {
            json.field("txphy",link.tx_phy);
            json.field("rxphy",link.rx_phy);
        }
        json.end();
    }
    json.key("capabilities");
    json.array();
    json.value("live");
    json.value("settings_read");
    if (capabilities & InfoLogger) json.value("logger");
    if (capabilities & InfoBrowse) {
        json.value("log_points");
        json.value("log_records");
        json.value("files_read");
    }
    if (capabilities & InfoWrite) json.value("files_write");
    if (capabilities & InfoGeo) {
        json.value("geo_lookup");
        json.value("geo_names");
    }
    if (capabilities & InfoReboot) json.value("reboot");
    if (capabilities & InfoRect) {
        json.value("geo_rect");
        json.value("geo_block");
    }
    json.end();
    json.key("limits");
    json.object();
    json.field("request",NusRequestParser::MaxRequestBytes);
    json.field("interval",MinIntervalMs);
    if (capabilities & InfoWrite) json.field("upload",UploadChunkBytes);
    if (capabilities & InfoGeo) json.field("lookups",MaxLookupPoints);
    if (capabilities & InfoBrowse) {
        json.field("entries",BleLogPageSize);
        json.field("range",BleFileRangeMaxBytes);
    }
    if (capabilities & InfoBrowse) json.field("segment",BleBulkChunkBytes);
    else if (capabilities & InfoRect) json.field("segment",BleRectChunkBytes);
    json.end();
    if (capabilities & InfoRect) {
        json.key("map");
        json.object();
        json.key("rect");
        json.object();
        json.field("columns",BleRectMaxSide);
        json.field("rows",BleRectMaxSide);
        json.field("area",BleRectMaxSide*BleRectMaxSide);
        json.key("encodings");
        json.array();
        json.value("raw");
        json.value("rle");
        json.end();
        json.end();
        json.key("block");
        json.object();
        json.field("maximum",BleBlockMaxBytes);
        json.end();
        json.end();
    }
    json.end();
}

void NusRequests::writeResult(NusJsonWriter& json) const {
    switch (response_) {
        case Response::Info: return writeInfo(json);
        case Response::LogPoint: return writeLogPoint(json,log_reply_);
        case Response::LogList: return writeLogList(json,log_reply_);
        default: break;
    }

    json.object();
    switch (response_) {
        case Response::Config: {
            const auto& cfg = std::get<ConfigValues>(response_data_);
            json.key("values");
            json.object();
            json.field("logging",cfg.log_ms);
            json.field("flush",cfg.flush_ms);
            json.field("sync",cfg.gps_clock ? "gps" : "manual");
            json.field("timezone",cfg.offset_minutes);
            json.end();
            break;
        }
        case Response::Live:
            if (response_value_ & InitialSubscription) {
                json.field("subscription",subscription_id_);
                json.field("interval",subscription_.interval);
            }
            json.field("revision",state_rev_);
            json.key("state");
            json.object();
            writeTopics(json,std::get<LiveSnapshot>(response_data_),response_value_);
            json.end();
            break;
        case Response::Mutation:
            json.field("ok",true);
            break;
        case Response::Upload:
            json.field("offset",response_value_);
            json.field("complete",!upload_open_);
            break;
        case Response::LogControl:
            json.field("accepted",true);
            json.numberOrNull("session",response_value_,response_value_ != 0);
            break;
        case Response::Reboot:
            json.field("accepted",true);
            break;
        case Response::Unsubscribe:
            json.field("unsubscribed",response_value_ != 0);
            break;
        case Response::Dataset: {
            const std::string_view title(geo_reply_.text);
            json.field("id",geo_reply_.dataset.view());
            json.field("rev",geo_reply_.revision);
            json.field("wordbook",geo_reply_.language);
            json.field("title",title);
            json.key("wordbooks");
            writeStrings(json,geo_reply_.text+title.size()+1,geo_reply_.count);
            break;
        }
        case Response::Lookup:
            json.key("place");
            writePlace(json,geo_reply_,geo_reply_.code ? "ok" : "out_of_coverage");
            break;
        case Response::BatchDone:
            json.field("count",response_value_);
            json.field("wordbook",batch_wordbook_);
            break;
        case Response::LogInfo:
            json.field("format",log_reply_.metadata.format);
            json.field("records",log_reply_.metadata.records);
            json.numberOrNull("started",log_reply_.metadata.started,log_reply_.metadata.started != UINT64_MAX);
            break;
        case Response::FileDone:
            json.field("bytes",bulk_sent_);
            json.field("eof",bulk_.eof);
            break;
        case Response::RecordsDone:
            json.field("count",bulk_sent_/LogRecordBytes);
            json.field("eof",bulk_.eof);
            break;
        case Response::BlockDone:
            json.field("status",bulk_sent_ ? "ok" : "out_of_coverage");
            json.field("bytes",bulk_sent_);
            json.key("dataset");
            writeDatasetRef(json,bulk_.block.dataset,bulk_.block.rev);
            break;
        case Response::RectDone:
            json.field("cells",response_value_);
            break;
        default:
            assert(false);
            break;
    }
    json.end();
}

void NusRequests::writeResponse(NusJsonWriter& json) const {
    json.object();
    if (response_ == Response::Notification) {
        json.field("event",response_value_ == GpsTopic ? "live.gps" :
            response_value_ == PlaceTopic ? "live.place" : "live.state");
        json.field("subscription",subscription_id_);
        json.key("data");
        json.object();
        json.field("revision",state_rev_);
        writeTopics(json,std::get<LiveSnapshot>(response_data_),response_value_);
        json.end();
    } else {
        const bool bulk_header = response_ == Response::FileHeader || response_ == Response::BlockHeader;
        const bool partial = response_ == Response::BatchItem || response_ == Response::RectHeader || bulk_header;
        if (!partial) json.field("jsonrpc","2.0");
        json.key("id");
        // Parser ownership is retained until the last packet is sent.
        json.encoded(response_id_);
        if (json.full()) return;
        if (response_ == Response::Error) {
            json.key("error");
            json.object();
            json.field("code",response_error_);
            json.field("message",error_message_);
            if (error_reason_) {
                json.key("data");
                json.object();
                json.field("reason",error_reason_);
                json.end();
            }
            json.end();
        } else if (partial) {
            json.key("params");
            if (response_ == Response::RectHeader) writeRectHeader(json);
            else if (bulk_header) writeBulkHeader(json);
            else {
                json.object();
                json.field("index",response_value_);
                json.key("place");
                const auto* status = geo_reply_.error == BleGeoReply::Error::NotFound
                    ? "not_found" : geo_reply_.code ? "ok" : "out_of_coverage";
                writePlace(json,geo_reply_,status,0,false,false);
                json.end();
            }
        } else {
            json.key("result");
            writeResult(json);
        }
    }
    json.end();
    json.newline();
}

void NusRequests::startResponse(Response kind,std::string_view id,uint32_t value) {
    response_ = kind;
    response_id_ = id;
    response_value_ = value;
    json_cursor_ = {};
    json_complete_ = false;
    packet_pos_ = packet_size_ = 0;
}

void NusRequests::startLiveResponse(Response kind,std::string_view id,const NusState& state,uint8_t topics) {
    auto& snapshot = response_data_.emplace<LiveSnapshot>();
    snapshot.gps = state.gps;
    if (state.log) snapshot.log = *state.log;
    snapshot.battery = state.battery;
    snapshot.clock_utc_ms = state.clock_utc_ms;
    snapshot.now = state.now;
    snapshot.utc_offset_hours = state.settings.utc_offset_hours;
    // Dataset and place fields remain stable while a response is pending.
    startResponse(kind,id,topics);
}

void NusRequests::replyError(std::string_view id,int code,const char* message,const char* reason) {
    error_message_ = message;
    error_reason_ = reason;
    response_error_ = code;
    startResponse(Response::Error,id);
}

void NusRequests::sendResponse(CommandTransport& transport, uint32_t now) {
    if (packet_pos_ == packet_size_) {
        const auto limit = std::min<size_t>(packet_.size(),transport.maxWriteSize(session_));
        if (!limit) return;
        NusJsonWriter json(packet_.data(),limit,json_cursor_);
        writeResponse(json);
        packet_pos_ = 0;
        packet_size_ = json.size();
        json_complete_ = json.complete();
    }
    const auto sent = transport.write(session_,packet_.data()+packet_pos_,packet_size_-packet_pos_);
    packet_pos_ += sent;
    if (sent && readingFile()) file_progress_at_ = now;
    if (json_complete_ && packet_pos_ == packet_size_) response_ = Response::None;
}

} // namespace geoputer::ble
