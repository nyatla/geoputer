#pragma once

#include "CommandJsonWriter.h"
#include "../ble/BleLogTypes.h"
#include "../../DatasetId.h"
#include "../../Settings.h"
#include "../../task/storage/log/LogFormat.h"
#include "../../task/ui/UiPrimitives.h"
#include <cmath>
#include <string_view>

namespace geoputer {

inline constexpr uint8_t GpsTopic = 1, SystemTopic = 2, LoggerTopic = 4, PlaceTopic = 8;

inline void skipReferenceSpace(std::string_view& text) {
    const auto next = text.find_first_not_of(" \t\r");
    text.remove_prefix(next == text.npos ? text.size() : next);
}

inline uint8_t readReferenceTopics(std::string_view text) {
    if (text.size() < 2 || text.front() != '[' || text.back() != ']') return 0;
    text.remove_prefix(1);
    text.remove_suffix(1);
    uint8_t topics = 0;
    while (!text.empty()) {
        skipReferenceSpace(text);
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
        skipReferenceSpace(text);
        if (text.empty()) break;
        if (text.front() != ',') return 0;
        text.remove_prefix(1);
    }
    return topics;
}

struct ReferenceLiveState {
    GpsSnapshot gps;
    BleLogView log;
    BatteryStatus battery;
    uint64_t clock_utc_ms;
    uint32_t now;
    int8_t utc_offset_hours;
};

struct ReferenceConfig {
    unsigned log_ms, flush_ms;
    int offset_minutes;
    bool gps_clock;
};

struct CdcReferenceSnapshot {
    ReferenceLiveState live{};
    ReferenceConfig settings{};
    DatasetId dataset{};
    uint32_t dataset_revision = 0;
    uint64_t revision = 0;
};

inline ReferenceConfig referenceConfig(const Settings& settings) {
    return {unsigned(LogIntervals[settings.log_interval]) * 1000,
            unsigned(FlushIntervals[settings.flush_interval]) * 1000,
            settings.utc_offset_hours * 60, settings.clock_mode == SystemClockMode::Gps};
}

inline void writeReferenceConfig(CommandJsonWriter& json, const ReferenceConfig& cfg) {
    json.key("values");
    json.object();
    json.field("logging",cfg.log_ms);
    json.field("flush",cfg.flush_ms);
    json.field("sync",cfg.gps_clock ? "gps" : "manual");
    json.field("timezone",cfg.offset_minutes);
    json.end();
}

inline bool hasFix(const GpsSnapshot& gps) { return gps.reception == GpsReception::Fix && gps.fix.valid; }

inline const char* receptionName(GpsReception reception) {
    switch (reception) {
        case GpsReception::Waiting: return "waiting";
        case GpsReception::NoData: return "no_data";
        case GpsReception::NoFix: return "no_fix";
        case GpsReception::Fix: return "fix";
        case GpsReception::Unavailable: return "unavailable";
    }
    return "unavailable";
}
inline const char* cardName(CardState card) {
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

inline const char* loggerName(const BleLogView& log) {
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

inline const char* logFault(LogError error) {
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


inline void writeDatasetRef(CommandJsonWriter& json,const DatasetId& id,uint32_t rev) {
    json.object();
    json.field("id",id.view());
    json.field("rev",rev);
    json.end();
}

inline void writeScaled(CommandJsonWriter& json,const char* key,double value,double scale,bool known) {
    const auto rounded = std::round(value * scale);
    json.key(key);
    if (known && std::isfinite(rounded) && rounded >= INT32_MIN && rounded <= INT32_MAX)
        json.value(static_cast<int32_t>(rounded));
    else json.null();
}

inline void writeReferenceTopics(CommandJsonWriter& json,const ReferenceLiveState& state,uint8_t topics,
                                 const char* mode,const DatasetId& dataset={},uint32_t revision=0,bool controls=true) {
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
        json.field("mode",mode);
        json.numberOrNull("clock",state.clock_utc_ms,state.clock_utc_ms != UINT64_MAX);
        json.field("timezone",state.utc_offset_hours * 60);
        json.field("sd",cardName(state.log.card));
        json.numberOrNull("battery",state.battery.percent,state.battery.percent >= 0 && state.battery.percent <= 100);
        json.key("charging");
        if (state.battery.charge_known) json.value(state.battery.charging);
        else json.null();
        json.key("dataset");
        if (revision) writeDatasetRef(json,dataset,revision);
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
        for (unsigned i=0; i<4; ++i) if (controls && log.allowed(actions[i])) json.value(names[i]);
        json.end();
        json.end();
    }
}

inline void writeLogPoint(CommandJsonWriter& json,const uint8_t* record) {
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

} // namespace geoputer
