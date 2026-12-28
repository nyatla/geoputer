#include "apps/ble/NusRequests.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace geoputer;
using namespace geoputer::ble;
std::string input, output;
CommandTransport::Session connection = 1;
BleLinkInfo link{};
bool stall = false;
size_t write_limit = 17;
bool track_binary = false;
std::vector<size_t> binary_writes;

class TestTransport final : public CommandTransport {
public:
    bool revoke_after_read = false;
    Session session() override { return connection; }
    uint16_t maxWriteSize(Session session) override {
        if (session != connection) return 0;
        return link.notify_payload ? link.notify_payload : 20;
    }
    size_t read(Session, uint8_t* bytes, size_t capacity) override {
        const auto length = std::min({capacity, input.size(), size_t(37)});
        std::memcpy(bytes, input.data(), length);
        input.erase(0, length);
        if (length && std::exchange(revoke_after_read,false)) close(connection);
        return length;
    }
    size_t write(Session, const uint8_t* bytes, size_t count) override {
        if (stall) return 0;
        count = std::min({count, write_limit, size_t(maxWriteSize(connection))});
        if (track_binary) {
            const auto header_end = output.find('\n');
            if (header_end != std::string::npos && output.size() < header_end + 1 + 260)
                binary_writes.push_back(count);
        }
        output.append(reinterpret_cast<const char*>(bytes), count);
        return count;
    }
    void close(Session) override { connection = 0; input.clear(); }
};

} // namespace

int main() {
    TestTransport transport;
    NusRequests requests;
    auto settings = defaultSettings();
    GpsSnapshot gps{};
    gps.reception = GpsReception::NoFix;
    NusState state{settings,gps,{65,false,true},1781654400000ULL,100,0};
    const auto pump = [&] { for (unsigned i=0; i<1024; ++i) requests.poll(transport,state); };
    const auto check = [&](const char* label, std::string text = {}) {
        input += text;
        pump();
        std::printf("%s\t%s\n",label,std::exchange(output,{}).c_str());
    };

    check("info", "/sys.info\r\n");
    state.ble_link_info = [](void*, CommandTransport::Session session) {
        return session == connection ? link : BleLinkInfo{};
    };
    link = {247,24,0,400,244,2,1};
    check("large_mtu", "/sys.info\n");
    link = {23,18,2,300,20};
    check("default_mtu", R"({"jsonrpc":"2.0","id":8,"method":"sys.info"})" "\n");
    link = {517,24,0,400,512};
    check("mtu_above_buffer", "/sys.info\n");
    link = {23,18,2,300,20};
    settings.log_interval = 2;
    settings.clock_mode = SystemClockMode::Manual;
    check("settings", R"({"jsonrpc":"2.0","id":"cfg","method":"cfg.get"})" "\n");
    check("state", "/live.get\n");
    check("unsupported", R"({"jsonrpc":"2.0","id":9,"method":"live.get","params":{"topics":["place"]}})" "\n");
    check("invalid_params", R"({"jsonrpc":"2.0","id":9,"method":"live.sub","params":{"topics":["gps"],"interval":4294967296}})" "\n");
    check("invalid_json", "{\n");
    check("unknown", "/example.unknown\n");
    check("removed_image", R"({"jsonrpc":"2.0","id":11,"method":"geo.image"})" "\n");
    check("old_parameter", R"({"jsonrpc":"2.0","id":12,"method":"live.sub","params":{"min_interval_ms":1000}})" "\n");
    check("logger_unsupported", "/log.get\n");
    check("subscribe", R"({"jsonrpc":"2.0","id":1,"method":"live.sub","params":{"topics":["gps","system"],"interval":5}})" "\n");
    check("busy", R"({"jsonrpc":"2.0","id":2,"method":"live.sub","params":{"topics":["gps"]}})" "\n");

    gps.reception=GpsReception::Fix;
    gps.fix.valid=true;
    gps.fix.latitude=35.68;
    gps.fix.longitude=140.02;
    gps.fix.speed_kmh=36;
    gps.fix.fields=GpsSpeed|GpsTime;
    gps.fix.utc_epoch_ms=1781654400123ULL;
    gps.sample_seq=42;
    gps.received=true;
    gps.received_at_ms=state.now;
    state.now+=10;
    check("first_fix");
    state.clock_utc_ms+=100;
    check("clock_ticks");
    state.battery={64,true,true};
    ++state.clock_revision;
    check("system_changed");
    state.now+=999;
    check("too_soon");
    ++state.now;
    check("periodic");
    const std::string long_id(7900,'x');
    stall=true;
    input=R"({"jsonrpc":"2.0","id":")"+long_id+R"(","method":"live.get","params":{"topics":["gps"]}})"+"\n";
    pump();
    gps.reception=GpsReception::NoFix;
    stall=false;
    check("queued_and_loss");
    check("unsubscribe", R"({"jsonrpc":"2.0","id":3,"method":"live.unsub","params":{"subscription":1}})" "\n");
    check("unsub_twice", R"({"jsonrpc":"2.0","id":3,"method":"live.unsub","params":{"subscription":1}})" "\n");
    check("unsub_unknown", R"({"jsonrpc":"2.0","id":3,"method":"live.unsub","params":{"subscription":99}})" "\n");

    check("subscribe_again", R"({"jsonrpc":"2.0","id":3,"method":"live.sub","params":{"topics":["system"]}})" "\n");
    connection=0;
    check("disconnect");
    connection=2;
    state.now+=2000;
    check("reconnect");
    check("oversize", std::string(8193,'z')+"\n");
    if (connection) return 1;
    connection=3;
    BleLogView logger{};
    state.log=&logger;
    state.log_owner=&logger;
    state.log_set=[](void* owner, LogTarget target, uint32_t session, bool supplied, bool clock_available) {
        auto& view=*static_cast<BleLogView*>(owner);
        const auto decision=decideLogTarget(view,target,session,supplied,clock_available);
        if (decision.change) {
            switch (decision.action) {
                case LogAction::Start: ++view.session_id; [[fallthrough]];
                case LogAction::Resume: view.recording.state=RecordingState::Starting; break;
                case LogAction::Pause: view.recording.state=RecordingState::Paused; break;
                case LogAction::Stop: view.stopping=true; break;
            }
        }
        return LogControlResult{decision.error,view.session_id};
    };
    check("log_unavailable",R"({"jsonrpc":"2.0","id":9,"method":"log.set","params":{"state":"recording"}})" "\n");
    logger.card=CardState::Mounted;
    check("waiting_for_lf",R"({"jsonrpc":"2.0","id":9,"method":"log.set","params":{"state":"recording"}})");
    transport.revoke_after_read = true;
    check("revoked_before_execute","\n");
    if (connection || logger.session_id || logger.recording.state != RecordingState::Stopped) return 1;
    connection=30;
    check("logger_capability","/sys.info\n");
    check("log_sub",R"({"jsonrpc":"2.0","id":10,"method":"live.sub","params":{"topics":["logger","system","gps"]}})" "\n");
    check("log_start",R"({"jsonrpc":"2.0","id":11,"method":"log.set","params":{"state":"recording"}})" "\n");
    check("log_repeated",R"({"jsonrpc":"2.0","id":12,"method":"log.set","params":{"state":"recording","session":1}})" "\n");
    check("log_stale",R"({"jsonrpc":"2.0","id":13,"method":"log.set","params":{"state":"paused","session":2}})" "\n");
    check("log_pause",R"({"jsonrpc":"2.0","id":14,"method":"log.set","params":{"state":"paused","session":1}})" "\n");
    check("log_resume",R"({"jsonrpc":"2.0","id":15,"method":"log.set","params":{"state":"recording","session":1}})" "\n");
    check("log_stop",R"({"jsonrpc":"2.0","id":16,"method":"log.set","params":{"state":"stopped","session":1}})" "\n");
    check("log_busy",R"({"jsonrpc":"2.0","id":17,"method":"log.set","params":{"state":"recording"}})" "\n");
    logger.stopping=false;
    logger.recording.state=RecordingState::Stopped;
    check("log_closed","/log.get\n");
    check("log_stale_restart",R"({"jsonrpc":"2.0","id":18,"method":"log.set","params":{"state":"recording","session":1}})" "\n");
    connection=4;
    struct Browser {
        BleLogBrowseRequest request;
        BleLogBrowseReply reply;
        LogReadError error = LogReadError::None;
        bool requested=false, ready=false, cancelled=false;
        unsigned reboots=0;
        void finish(LogReadError result = LogReadError::None) {
            if (request.log) *request.log = reply;
            error = result;
            ready = true;
        }
    } browser;
    state.log_owner=&browser;
    state.log_set=nullptr;
    state.browse=[](void* owner,const BleLogBrowseRequest& request) {
        auto& job=*static_cast<Browser*>(owner);
        if (job.requested) return false;
        job.request=request;job.requested=true;
        return true;
    };
    state.browse_result=[](void* owner,LogReadError& error) {
        auto& job=*static_cast<Browser*>(owner);
        if (!job.ready) return false;
        job.requested=job.ready=false;
        error=job.error;
        return true;
    };
    state.cancel_browse=[](void* owner) { static_cast<Browser*>(owner)->cancelled=true; };

    check("browse_capability","/sys.info\n");
    check("invalid_limit",R"({"jsonrpc":"2.0","id":20,"method":"fs.list","params":{"directory":"logs","limit":4}})" "\n");
    check("invalid_live_param",R"({"jsonrpc":"2.0","id":20,"method":"live.get","params":{"index":0}})" "\n");
    check("not_public",R"({"jsonrpc":"2.0","id":20,"method":"log.point","params":{"file":"../log.gps.dat","version":"0000000000000000","index":0}})" "\n");
    logger.card=CardState::NoCard;
    const auto list=R"({"jsonrpc":"2.0","id":21,"method":"fs.list","params":{"directory":"logs","cursor":null}})" "\n";
    check("list_no_card",list);
    logger.card=CardState::Mounted;
    check("archive_sub",R"({"jsonrpc":"2.0","id":22,"method":"live.sub","params":{"topics":["gps"]}})" "\n");
    check("list_pending",list);
    if (!browser.requested || browser.request.limit!=BleLogPageSize || browser.request.name[0]) return 1;
    state.now+=1000;
    browser.reply.count=BleLogPageSize;
    browser.reply.has_older=true;
    for (unsigned i=0;i<BleLogPageSize;++i) {
        auto& file=browser.reply.files[i];
        std::snprintf(file.name,sizeof(file.name),"%039u.gps.dat",i);
        file.size_bytes=i==2?1:544;
        file.version=(uint64_t(file.size_bytes)<<32) | i;
        file.modified_utc_ms=i==0?1781654402000ULL:UINT64_MAX;
        file.readable=i==0;
    }
    if (!browser.request.log) return 1;
    *browser.request.log = browser.reply;
    check("list_notify"); // A live snapshot must not overwrite the borrowed page.
    browser.ready=true;
    check("list_result");
    check("point_pending",R"({"jsonrpc":"2.0","id":"point","method":"log.point","params":{"file":"one.gps.dat","version":"0000022075a872ad","index":42}})" "\n");
    if (!browser.requested || browser.request.kind!=BleLogBrowseKind::Point || browser.request.index!=42 ||
        browser.request.version!=0x0000022075a872adULL || std::strcmp(browser.request.name,"one.gps.dat")) return 1;
    browser.reply={};
    GpsFix archived{};
    archived.valid=true; archived.latitude=-12.5;archived.longitude=45.25;archived.fields=GpsTime|GpsAltitude|GpsSpeed;
    archived.utc_epoch_ms=1781654402000ULL;archived.altitude_m=-123.456f;archived.speed_kmh=36;
    if (!encodeLogRecord(archived,browser.reply.record)) return 1;
    browser.finish();
    check("point_result");
    check("point_busy_pending",R"({"jsonrpc":"2.0","id":24,"method":"log.point","params":{"file":"one.gps.dat","version":"0000022075a872ad","index":0}})" "\n");
    browser.finish(LogReadError::Active);
    check("point_busy");
    check("next_page_pending",R"({"jsonrpc":"2.0","id":25,"method":"fs.list","params":{"directory":"logs","cursor":"two.gps.dat","limit":1}})" "\n");
    if (!browser.requested || browser.request.limit!=1 || std::strcmp(browser.request.name,"two.gps.dat")) return 1;
    connection=0;
    check("archive_disconnected");
    if (!browser.cancelled) return 1;
    connection=5;
    browser.reply={};browser.finish();
    check("archive_reconnected","/sys.info\n");

    state.geo=true;
    state.reboot=[](void* owner) { ++static_cast<Browser*>(owner)->reboots; };
    check("geo_info","/sys.info\n");
    check("rect_unsupported",R"({"jsonrpc":"2.0","id":38,"method":"geo.rect"})" "\n");
    check("export_pending",R"({"jsonrpc":"2.0","id":39,"method":"fs.list","params":{"directory":"export"}})" "\n");
    if (!browser.requested || !browser.request.exported || browser.request.kind!=BleLogBrowseKind::List) return 1;
    browser.reply={};
    browser.reply.count=1;
    auto& exported=browser.reply.files[0];
    std::strcpy(exported.name,"track.gpx");
    exported.readable=true;
    exported.size_bytes=8192;
    exported.version=uint64_t(8192)<<32;
    browser.reply.has_older=true;
    browser.finish();
    check("export_listing");
    auto completeGeo=[&](uint32_t code,bool dataset=false,const char* language="ja") {
        if (!browser.requested || !browser.request.geo) throw std::runtime_error("missing Geo request");
        auto& position=*browser.request.geo;
        position.dataset.assign("test-map");
        std::strcpy(position.language,language);
        position.revision=3;
        position.error=BleGeoReply::Error::None;
        position.code=code;
        if (dataset) {
            const char values[]="地域\"A\"\0ja\0en";
            std::memcpy(position.text,values,sizeof(values));
            position.count=2;
        } else if (code) {
            const char values[]="千葉県\0習志野市";
            std::memcpy(position.text,values,sizeof(values));
            position.count=2;
            std::strcpy(position.lines[0],"千葉県");
            std::strcpy(position.lines[1],"習志野市");
        } else position.count=0;
        browser.reply={};browser.finish();
    };
    check("geo_dataset_pending",R"({"jsonrpc":"2.0","id":30,"method":"geo.dataset"})" "\n");
    completeGeo(0,true);
    check("geo_dataset");
    check("bad_coordinates",R"({"jsonrpc":"2.0","id":31,"method":"geo.lookup","params":{"lat":900000001,"lon":0}})" "\n");
    check("geo_lookup_pending",R"({"jsonrpc":"2.0","id":32,"method":"geo.lookup","params":{"lon":123,"lat":-456}})" "\n");
    if (browser.request.kind!=BleLogBrowseKind::GeoPoint ||
        browser.request.latitude!=-456 || browser.request.longitude!=123) return 1;
    completeGeo(25);
    check("geo_lookup");

    check("long_place_pending",R"({"jsonrpc":"2.0","id":41,"method":"geo.lookup","params":{"lon":123,"lat":-456}})" "\n");
    completeGeo(25);
    auto& long_place = *browser.request.geo;
    const char escape_pattern[]{'\x01','"','\\','\n'};
    for (size_t i=0; i<sizeof(long_place.text)-1; ++i)
        long_place.text[i] = escape_pattern[i % sizeof(escape_pattern)];
    long_place.text[sizeof(long_place.text)-1] = '\0';
    long_place.count = 1;
    requests.poll(transport,state);
    if (output.empty() || output.find('\n') != std::string::npos) return 1;
    stall = true;
    const auto sent = output.size();
    pump();
    if (output.size() != sent) return 1;
    stall = false;
    check("long_place_streamed","/sys.info\n");
    check("geo_batch_pending",R"({"jsonrpc":"2.0","id":33,"method":"geo.batch","params":{"points":[{"lat":0,"lon":0},{"lon":1800000000,"lat":-900000000}]}})" "\n");
    completeGeo(0);
    check("geo_batch_first");
    if (browser.request.kind!=BleLogBrowseKind::GeoPoint ||
        browser.request.latitude!=-900000000 || browser.request.longitude!=1800000000) return 1;
    completeGeo(25);
    check("geo_batch_last");
    check("geo_batch_dictionary_pending",R"({"jsonrpc":"2.0","id":40,"method":"geo.batch","params":{"points":[{"lat":0,"lon":0},{"lat":0,"lon":0}]}})" "\n");
    completeGeo(25);
    check("geo_batch_dictionary_first");
    completeGeo(25,false,"en");
    check("geo_batch_dictionary_changed");

    check("geo_names_pending",R"({"jsonrpc":"2.0","id":53,"method":"geo.names","params":{"codes":[25, 0,4294967295, 25 ],"dataset":{"rev":3,"id":"test-map"}}})" "\n");
    DatasetId expected{};
    expected.assign("test-map");
    const auto checkRegion = [&](uint32_t code) {
        const auto& request = browser.request;
        if (!browser.requested || request.kind != BleLogBrowseKind::GeoRegion ||
            request.region.code != code || request.region.dataset != expected || request.region.revision != 3)
            throw std::runtime_error("wrong region request");
    };
    checkRegion(25);
    completeGeo(25);
    check("geo_names_first");
    checkRegion(0);
    completeGeo(0);
    check("geo_names_zero");
    checkRegion(UINT32_MAX);
    completeGeo(UINT32_MAX);
    browser.request.geo->error=BleGeoReply::Error::NotFound;
    browser.request.geo->count=0;
    check("geo_names_not_found");
    checkRegion(25);
    completeGeo(25);
    check("geo_names_done");

    check("geo_names_bad_dataset",R"({"jsonrpc":"2.0","id":54,"method":"geo.names","params":{"dataset":{"id":"test-map","rev":3,"other":1},"codes":[25]}})" "\n");
    check("geo_names_empty",R"({"jsonrpc":"2.0","id":55,"method":"geo.names","params":{"dataset":{"id":"test-map","rev":3},"codes":[ ]}})" "\n");
    check("geo_names_bad_region",R"({"jsonrpc":"2.0","id":56,"method":"geo.names","params":{"dataset":{"id":"test-map","rev":3},"codes":[25,-1]}})" "\n");
    check("geo_names_limit",R"({"jsonrpc":"2.0","id":57,"method":"geo.names","params":{"dataset":{"id":"test-map","rev":3},"codes":[1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17]}})" "\n");
    check("geo_other_with_dataset",R"({"jsonrpc":"2.0","id":58,"method":"geo.lookup","params":{"dataset":{},"lat":0,"lon":0}})" "\n");
    check("geo_names_stale_pending",R"({"jsonrpc":"2.0","id":59,"method":"geo.names","params":{"dataset":{"id":"test-map","rev":4},"codes":[0]}})" "\n");
    if (browser.request.region.revision != 4) return 1;
    completeGeo(0);
    browser.request.geo->error=BleGeoReply::Error::Stale;
    check("geo_names_stale");
    check("geo_names_removed_pending",R"({"jsonrpc":"2.0","id":60,"method":"geo.names","params":{"dataset":{"id":"test-map","rev":3},"codes":[25,25]}})" "\n");
    completeGeo(25);
    check("geo_names_before_removal");
    browser.finish(LogReadError::NoCard);
    logger.card=CardState::NoCard;
    check("geo_names_removed");
    logger.card=CardState::Mounted;

    const auto single_region=R"({"jsonrpc":"2.0","id":61,"method":"geo.names","params":{"dataset":{"id":"test-map","rev":3},"codes":[25]}})" "\n";
    check("geo_names_old_pending",single_region);
    checkRegion(25);
    connection=6;
    check("geo_names_resume_wait",std::string(single_region)+"/sys.info\n");
    browser.finish(LogReadError::Cancelled);
    check("geo_names_old_completion");
    checkRegion(25);
    completeGeo(25);
    check("geo_names_reconnected");

    check("geo_names_selected",R"({"jsonrpc":"2.0","id":62,"method":"geo.names","params":{"codes":[25,25]}})" "\n");
    if (!browser.requested || browser.request.region.dataset || browser.request.region.revision ||
        browser.request.region.code != 25) return 1;
    completeGeo(25);
    check("geo_names_selected_first");
    checkRegion(25);
    completeGeo(25);
    check("geo_names_selected_done");

    gps.reception=GpsReception::Fix;
    check("place_subscribe",R"({"jsonrpc":"2.0","id":34,"method":"live.sub","params":{"topics":["place"]}})" "\n");
    if (browser.request.kind!=BleLogBrowseKind::GeoLivePoint) return 1;
    completeGeo(25);
    check("place_notification");
    input += R"({"jsonrpc":"2.0","id":42,"method":"live.get","params":{"topics":["system","place"]}})" "\n";
    for (unsigned i=0; i<10 && output.empty(); ++i) requests.poll(transport,state);
    if (output.empty() || output.find('\n') != std::string::npos) return 1;
    logger.card=CardState::NoCard;
    check("state_and_place_lost");
    check("geo_unavailable",R"({"jsonrpc":"2.0","id":35,"method":"geo.dataset"})" "\n");
    logger.recording.state=RecordingState::Recording;
    const auto reboot=R"({"jsonrpc":"2.0","id":36,"method":"sys.reboot"})" "\n";
    check("reboot_busy",reboot);
    logger.recording.state=RecordingState::Stopped;
    stall=true;
    check("reboot_pending",reboot);
    if (browser.reboots) return 1;
    stall=false;
    check("reboot_response");
    if (browser.reboots != 1) return 1;

    connection=7;
    state.rect=true;
    logger.card=CardState::Mounted;
    check("rect_caps","/sys.info\n");
    check("rect_limit",R"({"jsonrpc":"2.0","id":45,"method":"geo.rect","params":{"lat":0,"lon":0,"width":513,"height":1}})" "\n");
    const auto wire = [&](const char* label) {
        std::printf("%s\t{\"hex\":\"",label);
        for (auto value:output) std::printf("%02x",static_cast<unsigned char>(value));
        std::printf("\"}\n");
        output.clear();
    };
    const auto band = [&](unsigned y,unsigned width,unsigned height,uint32_t code) {
        if (!browser.requested || !browser.request.band || browser.request.rect.y != y ||
            browser.request.rect.width != width) throw std::runtime_error("wrong rectangle request");
        auto& value=*browser.request.band;
        value.dataset.assign("test-map");
        value.rev=3;
        value.width=width;
        value.height=height;
        value.east_e9=value.south_e9=100000;
        value.available=true;
        std::fill_n(value.cells.begin(),width*height,code);
        browser.reply={};
        browser.finish();
        pump();
    };
    check("rect_start",R"({"jsonrpc":"2.0","id":46,"method":"geo.rect","params":{"lat":0,"lon":0,"width":512,"height":133}})" "\n");
    if (!requests.binaryTransferActive()) return 1;
    for (unsigned y=0; y<132; y+=4) band(y,512,4,7);
    band(132,512,1,10);
    if (requests.binaryTransferActive()) return 1;
    wire("rect_wire");

    link = {255,24,0,400,252};
    write_limit = 252;
    check("rect_mtu_255_start", R"({"jsonrpc":"2.0","id":47,"method":"geo.rect","params":{"lat":0,"lon":0,"width":64,"height":1,"encoding":"raw"}})" "\n");
    track_binary = true;
    band(0,64,1,7);
    if (binary_writes.empty() || binary_writes.front()!=252) return 1;
    wire("rect_mtu_255_wire");
    track_binary = false;

    check("rect_cut_pending", R"({"jsonrpc":"2.0","id":48,"method":"geo.rect","params":{"lat":0,"lon":0,"width":512,"height":5}})" "\n");
    band(0,512,4,7);
    browser.finish(LogReadError::NoCard);
    pump();
    if (connection) return 1;
    wire("rect_cut_wire");
    connection=8;
    check("rect_reconnect","/sys.info\n");
    // The Storage loan survives until the old band replies. A new GATT
    // connection must neither reuse it nor schedule another band for it.
    check("rect_disconnect_pending", R"({"jsonrpc":"2.0","id":49,"method":"geo.rect","params":{"lat":0,"lon":0,"width":512,"height":5}})" "\n");
    if (!browser.requested || browser.request.session != connection) return 1;
    browser.cancelled = false;
    connection = 0;
    check("rect_disconnected");
    if (!browser.cancelled || !browser.requested) return 1;
    connection = 9;
    check("rect_connect_while_draining","/sys.info\n");
    band(0,512,4,7);
    if (browser.requested || !output.empty()) return 1;

    state.geo=false; // Keep background place lookups out of the transfer fixture.
    write_limit=17;
    link={23,18,2,300,20};
    const auto file_read=R"({"jsonrpc":"2.0","id":50,"method":"fs.read","params":{"file":"export/track.gpx","version":"0000200000000000","offset":2,"length":16382}})" "\n";
    check("file_pending",file_read);
    if (!requests.readingFile()) return 1;
    if (!browser.requested || browser.request.kind!=BleLogBrowseKind::FileRead ||
        !browser.request.exported || std::strcmp(browser.request.name,"track.gpx") ||
        browser.request.index!=2 || browser.request.length!=16382) return 1;
    browser.request.bulk->total_bytes=16382;
    browser.request.bulk->eof=true;
    const auto fill = [&](uint16_t count,uint8_t byte) {
        browser.request.bulk->chunk_bytes=count;
        std::fill_n(browser.request.bytes,count,byte);
        browser.reply={};
        browser.finish();
        pump();
    };
    fill(BleBulkChunkBytes,0x0a);
    if (!browser.requested || browser.request.kind!=BleLogBrowseKind::BulkNext) return 1;
    fill(16382-BleBulkChunkBytes,0x23);
    wire("file_wire");
    if (requests.readingFile()) return 1;

    check("file_eof_pending",file_read);
    *browser.request.bulk={};
    browser.request.bulk->eof=true;
    browser.reply={};browser.finish();
    check("file_eof");
    check("file_error_pending",file_read);
    browser.finish(LogReadError::Changed);
    check("file_error");
    check("file_path_refused",R"({"jsonrpc":"2.0","id":51,"method":"fs.read","params":{"file":"export/../a.gpx","version":"0000000000000000","offset":0,"length":1}})" "\n");

    const auto log_info=R"({"jsonrpc":"2.0","id":70,"method":"log.info","params":{"file":"a.gps.dat","version":"0000200000000000"}})" "\n";
    const auto records=R"({"jsonrpc":"2.0","id":71,"method":"log.record","params":{"file":"a.gps.dat","version":"0000200000000000","index":3,"count":260}})" "\n";
    check("log_info_pending",log_info);
    if (!browser.requested || browser.request.kind!=BleLogBrowseKind::LogInfo ||
        !browser.request.bytes || !browser.request.log || requests.readingFile()) return 1;
    browser.reply.metadata={1781654400123ULL,262,1};
    browser.finish();
    check("log_info");
    check("log_info_unknown_pending",log_info);
    browser.reply.metadata.started=UINT64_MAX;
    browser.finish();
    check("log_info_unknown");
    check("log_info_invalid",R"({"jsonrpc":"2.0","id":70,"method":"log.info","params":{"file":"a.gps.dat","version":"0000200000000000","count":1}})" "\n");
    check("log_record_invalid",R"({"jsonrpc":"2.0","id":71,"method":"log.record","params":{"file":"a.gps.dat","version":"0000200000000000","index":0,"count":0}})" "\n");
    check("log_record_pending",records);
    if (!browser.requested || browser.request.kind!=BleLogBrowseKind::LogRecords ||
        browser.request.index!=3 || browser.request.length!=260 || !requests.readingFile()) return 1;
    browser.request.bulk->total_bytes=259*LogRecordBytes;
    browser.request.bulk->eof=true;
    fill(BleBulkChunkBytes,0x17);
    if (!browser.requested || browser.request.kind!=BleLogBrowseKind::BulkNext) return 1;
    fill(3*LogRecordBytes,0x37);
    wire("log_record_wire");

    check("log_record_eof_pending",records);
    *browser.request.bulk={};
    browser.request.bulk->eof=true;
    browser.finish();
    check("log_record_eof");
    check("log_record_range_pending",records);
    browser.finish(LogReadError::Range);
    check("log_record_range");

    const auto block_read=R"({"jsonrpc":"2.0","id":52,"method":"geo.block","params":{"lat":123,"lon":456}})" "\n";
    check("block_pending",block_read);
    if (requests.readingFile()) return 1;
    if (!browser.requested || browser.request.kind!=BleLogBrowseKind::GeoBlock ||
        browser.request.latitude!=123 || browser.request.longitude!=456) return 1;
    auto& bulk=*browser.request.bulk;
    bulk={};
    bulk.total_bytes=12;
    bulk.block.dataset.assign("test-map");
    bulk.block.rev=3;
    bulk.block.latitude_e9=1100;bulk.block.longitude_e9=-1700;
    bulk.block.east_e9=bulk.block.south_e9=100;
    bulk.block.width=512;bulk.block.height=1024;bulk.block.square_unit=128;
    bulk.block.chunk_index=13;bulk.block.block_index=9;
    fill(12,0x88);
    wire("block_wire");
    check("block_outside_pending",block_read);
    bulk.total_bytes=0;
    browser.reply={};browser.finish();
    check("block_outside");
    check("block_overlap_pending",block_read);
    browser.finish(LogReadError::Unsupported);
    check("block_overlap");

    check("file_break_pending",file_read);
    bulk.total_bytes=16382;
    fill(BleBulkChunkBytes,0x0a);
    if (!browser.requested || browser.request.kind!=BleLogBrowseKind::BulkNext) return 1;
    browser.cancelled=false;
    browser.finish(LogReadError::Io);
    pump();
    if (connection || !browser.cancelled) return 1;
    wire("file_cut_off");
    connection=9;
    check("file_reconnect","/sys.info\n");

    check("file_stall_pending",file_read);
    bulk.total_bytes=16382;
    stall=true;
    fill(BleBulkChunkBytes,0x0a);
    state.now+=14'999;
    pump();
    if (!connection || !requests.readingFile()) return 1;
    state.now+=1;
    pump();
    if (connection || requests.readingFile()) return 1;
    stall=false;
    connection=10;
    state.files_write=true;
    check("manage_capability","/sys.info\n");
    check("manage_list_wait",R"({"jsonrpc":"2.0","id":61,"method":"fs.list","params":{"directory":"/geoputer/dataset"}})" "\n");
    if (!browser.requested || browser.request.folder != ManagedFolder::Datasets) return 1;
    browser.reply={};
    browser.reply.count=1;
    browser.reply.files[0].directory=true;
    std::strcpy(browser.reply.files[0].name,"new-map");
    browser.finish();
    check("manage_list");
    const auto writeHeader = [](unsigned offset,unsigned total,std::string_view binary=R"({"mode":"single"})") {
        return R"({"jsonrpc":"2.0","id":62,"method":"fs.write","params":{"path":"/geoputer/dataset/new-map/map.glc","offset":)"
            + std::to_string(offset) + R"(,"total":)" + std::to_string(total) + R"(,"binary":)"
            + std::string(binary) + "}}\n";
    };
    const auto chunk = [](std::string_view bytes) {
        const char size[] = {char(bytes.size() & 255),char(bytes.size() >> 8)};
        return std::string(size,sizeof(size)) + std::string(bytes);
    };
    const auto end = chunk("");
    const std::string pixels{"a\0\n\xff",4};
    const auto body = chunk(pixels) + end;
    const auto write = writeHeader(0,8);
    state.file_transfer_busy=true;
    check("manage_busy_partial",write + body.substr(0,1));
    if (browser.requested || !requests.storageBusy() || requests.binaryTransferActive()) return 1;
    check("manage_busy",body.substr(1) + "/sys.info\n");
    if (browser.requested || requests.storageBusy()) return 1;
    state.file_transfer_busy=false;

    check("manage_legacy",R"({"jsonrpc":"2.0","id":62,"method":"fs.write","params":{"path":"/geoputer/dataset/new-map/map.glc","offset":0,"total":6,"data":"YWJj"}})" "\n");
    check("manage_format",writeHeader(0,8,R"({"mode":"single","format":"chunk_u16le;grid"})") + body + "/sys.info\n");
    check("manage_oversize",writeHeader(0,4096) + chunk(std::string(1024,'a')) + chunk(std::string(1025,'b')) + end);
    check("manage_past_total",writeHeader(0,3) + body);
    check("manage_missing_data",write + end);
    if (browser.requested) return 1;

    check("manage_write_partial",write + chunk(std::string_view(pixels).substr(0,1)) +
          chunk(std::string_view(pixels).substr(1)) + end.substr(0,1));
    if (browser.requested || !requests.storageBusy() || !requests.binaryTransferActive()) return 1;
    check("manage_write_wait",end.substr(1));
    if (!browser.requested || !browser.request.mutation || browser.request.mutation->size!=pixels.size() ||
        std::memcmp(browser.request.mutation->bytes,pixels.data(),pixels.size())) return 1;
    *browser.request.upload_open=true;
    browser.finish();
    check("manage_write");
    if (!requests.storageBusy() || !requests.binaryTransferActive()) return 1;
    check("manage_write_final_wait",writeHeader(4,8,R"({"mode":"single","format":"chunk_u16le;file"})") + body);
    if (!browser.requested || browser.request.mutation->offset!=4 ||
        browser.request.mutation->size!=pixels.size()) return 1;
    *browser.request.upload_open=false;
    browser.finish();
    stall=true;
    pump();
    if (!requests.binaryTransferActive()) return 1;
    stall=false;
    check("manage_write_final");
    if (requests.binaryTransferActive()) return 1;
    check("manage_empty_wait",writeHeader(0,0) + end);
    if (!browser.requested || browser.request.mutation->size!=0) return 1;
    *browser.request.upload_open=false;
    browser.finish();
    check("manage_empty");
    check("manage_max_wait",writeHeader(0,2048) + chunk(std::string(2048,'m')) + end);
    if (!browser.requested || browser.request.mutation->size!=2048 ||
        browser.request.mutation->bytes[2047]!='m') return 1;
    *browser.request.upload_open=false;
    browser.finish();
    check("manage_max");

    check("manage_stall_pending",write + body);
    if (!browser.requested) return 1;
    *browser.request.upload_open=true;
    browser.finish();
    check("manage_stall_started");
    check("manage_stall_partial",writeHeader(4,8) + body.substr(0,4));
    if (browser.requested || !requests.readingFile()) return 1;
    browser.cancelled=false;
    state.now+=15'000;
    check("manage_stall");
    if (connection || !browser.cancelled || requests.storageBusy()) return 1;
    connection=11;
    check("manage_reconnect","/sys.info\n");
    check("manage_unknown_framing",writeHeader(0,8,R"({"mode":"single","format":"unknown;file"})") + body);
    if (connection || browser.requested) return 1;
    connection=12;
    check("manage_cancel_start",write + body);
    if (!browser.requested) return 1;
    *browser.request.upload_open=true;
    browser.finish();
    check("manage_cancel_ready");
    check("manage_cancel_wait",R"({"jsonrpc":"2.0","id":63,"method":"fs.cancel"})" "\n");
    if (!browser.requested || browser.request.mutation->operation != BleFileMutation::Operation::Cancel) return 1;
    *browser.request.upload_open=false;
    browser.finish();
    check("manage_cancel");
    if (requests.storageBusy()) return 1;
    check("manage_remove_wait",R"({"jsonrpc":"2.0","id":64,"method":"fs.remove","params":{"path":"/geoputer/dataset"}})" "\n");
    if (!browser.requested) return 1;
    browser.finish(LogReadError::Active);
    check("manage_protected");

    // A BLE subscriber that stops accepting geometry packets must release the transfer UI.
    input=R"({"jsonrpc":"2.0","id":65,"method":"geo.rect","params":{"lat":0,"lon":0,"width":64,"height":1}})" "\n";
    pump();
    stall=true;
    band(0,64,1,7);
    if (!requests.binaryTransferActive() || !connection) return 1;
    state.now+=15'000;
    pump();
    if (connection || requests.binaryTransferActive()) return 1;
}
