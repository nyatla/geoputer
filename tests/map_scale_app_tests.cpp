// Compile the production MapView.cpp; hardware and synchronous peers are adapters.
#include <HardwareSerial.h>
#include "GpsApplication.h"
#include "support/ConsoleStub.h"
#include "support/CdcTransportStub.h"
#include <vector>
#include <stdexcept>
#include <cstring>
#include <cstdio>
using namespace geoputer;
namespace {
UiFrameBuffer frame;
ReadFileSlot backend_file;MapBuildJob backend(backend_file);map::CodeImageBuffer session_pixels{};map::MapSession session(session_pixels);
std::vector<MessageKind> commands;
bool reject_cancel=false,reject_request=false,reject_discard=false;
void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
MapSourceResult source(const map::Request& request) {
    MapSourceResult out(session_pixels);out.info.request=request;
    check(map::planViewport(request.latitude,request.longitude,10000,10000,96*1024,out.plan)==map::Error::None,"fixture viewport");
    out.info.width=240;out.info.height=101;out.info.region=11;
    out.info.meters_per_pixel=out.plan.meters_per_pixel*request.scale;
    out.reserve(size_t(out.plan.source.width)*out.plan.source.height);
    std::fill_n(out.pixels,out.view().count,11u);return out;
}
void acknowledgeScale(GpsApplication& app) {
    auto& ui=app.ui_.model_;
    check(ui.updateContent({DisplayMode::View,app.generation_,app.data_,0,ActionResult::None})==OperationStatus::Ok,"publish selected scale");
}
void finish(GpsApplication& app) {
    if(backend.reading())backend.loaded(source(backend.info().request));
    for(unsigned step=0;step<256 && !backend.complete();++step)backend.step();
    check(backend.complete(),"map worker did not complete the requested frame");
    app.completeMap(backend.info());
}
void deliver(GpsApplication& app) {
    for(unsigned i=0;i<20 && app.gpsState().map_request_.token;++i)app.processMap();
    check(!app.gpsState().map_request_.token && !backend.occupied(),"finished map was not released");
}
}
namespace geoputer {
CommandTransport::Session CdcCommandTransport::session() { return 0; }
CommandTransport::Session CdcCommandTransport::currentSession() const { return 0; }
size_t CdcCommandTransport::read(Session, uint8_t*, size_t) { return 0; }
uint16_t CdcCommandTransport::maxWriteSize(Session) { return 0; }
size_t CdcCommandTransport::write(Session, const uint8_t*, size_t) { return 0; }
size_t CdcCommandTransport::writeBuffered(Session id, const uint8_t* bytes, size_t size) { return write(id, bytes, size); }
void CdcCommandTransport::flush(Session) {}
void CdcCommandTransport::close(Session) {}
void GpsUiTask::run(){} void GpsTask::run(){} void GpsStorageTask::run(){}
void GpsStorageTask::sdBegin(){} void GpsStorageTask::sdEnd(){} void GpsStorageTask::cacheState(RgCacheState,bool){}
bool GpsApplication::callUi(UiRequest& request,SyncReturn& result) {
    result.status=OperationStatus::InvalidRequest;
    switch(request.kind) {
        case MessageKind::BeginMapFrame:
            new (&result.map_buffer) map::BufferLease{};
            result.status=ui_.model_.beginMapFrame(request.payload.map.request,result.map_buffer);break;
        case MessageKind::DiscardMapFrame:
            check(!backend.occupied(),"UI loan returned before Storage write barrier");
            if(reject_discard){reject_discard=false;result.status=OperationStatus::Unavailable;}
            else result.status=ui_.model_.discardMapFrame(request.payload.map.request);
            break;
        case MessageKind::CommitMapFrame:check(!backend.occupied(),"UI publication before Storage write barrier");result.status=ui_.model_.commitMapFrame(request.payload.map);break;
        default:break;
    }
    return true;
}
bool GpsApplication::awaitSyncResult(SyncSendResult sent,SyncReturn& result) {
    check(sent==SyncSendResult::AwaitingResult,"synchronous map request not sent");
    StorageRequest request{};check(storage_.inbox().receive(request),"map request missing from peer queue");
    commands.push_back(request.kind);ReturnMessage reply{};
    prepareSyncReturn(reply,TaskId::Storage,request,1);auto& status=reply.payload.result.status;
    switch(request.kind) {
        case MessageKind::RequestMap:
            if(reject_request){reject_request=false;status=OperationStatus::Unavailable;}
            else status=backend.start(request.payload.map,session)?OperationStatus::Ok:OperationStatus::Unavailable;
            break;
        case MessageKind::CancelMap:case MessageKind::ReleaseMap:
            if(request.kind==MessageKind::CancelMap && reject_cancel){reject_cancel=false;status=OperationStatus::Unavailable;}
            else status=backend.release(request.payload.map)?OperationStatus::Ok:OperationStatus::InvalidRequest;
            break;
        case MessageKind::CloseMapSession:
            // Closing UI ownership retains the fixed cached raster.
            status=OperationStatus::Ok;break;
        default:break;
    }
    check(results_.send(reply),"map peer result queue full");
    check(sync_.receiveSyncResult(result,0)==SyncReceiveResult::Returned,"map result not consumed");return true;
}
}
int main() {
    GpsApplication app(frame,Serial1);check(app.results_.initialize() && app.storage_.initialize(),"initialize host queues");
    app.storage_started_=true;
    app.screenResources().enter(ScreenGroup::Map);
    app.screen_=ScreenId::Map;app.generation_=7;app.data_.dataset.generation=1;app.data_.settings.dataset=1;
    app.data_.dataset.state=PlaceState::Ready;
    app.data_.storage.card_state=CardState::Mounted;app.data_.gps.reception=GpsReception::Fix;
    app.data_.gps.fix={35.68,140.02,1000,true};app.data_.gps.sample_seq=1;
    app.ui_.model_.setScreen({ScreenId::Map,DisplayMode::View,7,app.data_,0,ActionResult::None});
    app.processMap();check(app.gpsState().map_request_.scale==1,"initial map scale");finish(app);deliver(app);
    const auto original=app.ui_.model_.mapFrame().info().request.token;
    check(app.changeMapScale(2),"select half scale");acknowledgeScale(app);app.processMap();
    check(app.gpsState().map_request_.scale==2 && backend.reading(),"zoom must request immediately with unchanged GPS sample and no update-period delay");
    check(app.changeMapScale(4),"select quarter while half is reading");acknowledgeScale(app);
    finish(app);check(!app.screenResources().map().ready,"completion of the old scale was accepted");
    const auto before=commands.size();app.processMap();
    check(commands.size()==before+2 && commands[before]==MessageKind::CancelMap && commands[before+1]==MessageKind::RequestMap &&
          app.gpsState().map_request_.scale==4 && app.data_.map.scale==4,"cancel old job before starting the latest scale");
    auto forged=backend.info();++forged.request.buffer.id;app.completeMap(forged);
    check(!app.screenResources().map().ready,"completion with a mismatched loan was accepted");
    finish(app);
    check(app.screenResources().map().ready && app.ui_.model_.mapFrame().leased(),"quarter-scale direct output did not complete in its loan");
    check(app.ui_.model_.mapFrame().info().request.token==original,"incomplete zoom replaced the visible old frame");
    check(app.changeMapScale(2),"change scale after output completion but before publication");acknowledgeScale(app);app.processMap();finish(app);deliver(app);
    check(app.ui_.model_.mapFrame().info().request.scale==2 && app.data_.map.scale==2 && !app.data_.map.busy,
          "latest scale must commit atomically and survive busy-state updates");
    app.processMap();check(!app.gpsState().map_request_.token,"unchanged GPS immediately restarted a completed map");
    const auto revision=app.data_.revision;
    check(app.changeMapScale(2) && app.data_.revision==revision,"same scale triggers redundant regeneration");
    for(uint8_t scale:{0,3,8})check(!app.changeMapScale(scale) && app.data_.map.scale==2,"invalid scale accepted");
    app.data_.gps.fix.valid=false;check(app.changeMapScale(4),"zoom unavailable map");acknowledgeScale(app);app.processMap();
    check(!app.gpsState().map_request_.token && app.data_.map.error==map::Error::NoFix && app.data_.map.scale==4,"zoom without fix lost selection or issued a read");
    app.data_.gps.fix.valid=true;app.processMap();check(app.gpsState().map_request_.scale==4,"fix recovery lost chosen scale");finish(app);deliver(app);
    // New GPS samples inside the window never request new SD/map work.
    const auto anchor=app.screenResources().map().anchor;
    auto move=[&](double x,double y) {
        app.data_.gps.fix.latitude=anchor.request.latitude-y*anchor.meters_per_pixel/111320.;
        app.data_.gps.fix.longitude=anchor.request.longitude+x*anchor.meters_per_pixel/(111320.*std::cos(anchor.request.latitude*3.14159265358979323846/180));
        ++app.data_.gps.sample_seq;++app.data_.revision;
        app.processMap();acknowledgeScale(app);
    };
    const auto before_tracking=commands.size();
    for(auto point:std::vector<std::pair<double,double>>{{32,0},{-32,0},{0,32},{0,-32},{32,32}}) {
        move(point.first,point.second);const auto cursor=app.ui_.model_.mapCursor();
        check(commands.size()==before_tracking && !app.gpsState().map_request_.token,"inside movement performed a redundant map read");
        check(cursor.valid && std::abs(cursor.x-point.first)<1e-7 && std::abs(cursor.y-point.second)<1e-7,"UI cursor did not follow the current fix");
    }
    app.data_.gps.fix.valid=false;++app.data_.revision;app.processMap();acknowledgeScale(app);
    check(app.data_.map.error==map::Error::NoFix && app.ui_.model_.mapCursor().x>31.9,"GPS loss must preserve the last marker position");
    app.data_.gps.fix.valid=true;++app.data_.revision;app.processMap();acknowledgeScale(app);
    check(commands.size()==before_tracking && app.data_.map.error==map::Error::None,"fix recovery inside the window should reuse the shown map");
    move(32.25,0);check(app.gpsState().map_request_.token && commands.back()==MessageKind::RequestMap,"crossing 32 pixels should recenter without a periodic delay");
    check(app.screenResources().map().anchor.request.token==anchor.request.token,"pending map replaced the displayed coordinate origin");
    move(36.25,0);finish(app);deliver(app);acknowledgeScale(app);
    check(app.screenResources().map().anchor.request.token!=anchor.request.token && std::abs(app.ui_.model_.mapCursor().x-4)<1e-7,
          "completed map must preserve newer GPS motion relative to its requested origin");
    const auto after_tracking=commands.size();app.processMap();check(commands.size()==after_tracking,"newly recentered map immediately regenerated");
    app.screen_=ScreenId::LivePlace;check(!app.changeMapScale(1),"other screens can change map scale");
    app.screen_=ScreenId::Map;app.mode_=DisplayMode::Background;check(!app.changeMapScale(1),"background changes map scale");
    app.mode_=DisplayMode::View;
    // Changing region inside the tracking window reuses the retained raster.
    const auto* retained=session.pixels;const auto original_center=app.screenResources().map().anchor.request;
    app.data_.place_state=PlaceState::Ready;app.data_.place_fix=app.data_.gps.fix;app.data_.place_region=22;
    app.processMap();check(app.gpsState().map_request_.reuse && !backend.reading(),"region change must start rendering without SD read");
    check(app.gpsState().map_request_.latitude==original_center.latitude && app.gpsState().map_request_.longitude==original_center.longitude,"highlight must preserve map origin");
    finish(app);deliver(app);
    check(session.pixels==retained && app.screenResources().map().info.region==22 && !backend.occupied(),"highlight retains pixels and releases worker");
    // Cancellation and UI return may fail independently; neither may recycle
    // memory while Storage still owns it, even after the screen is replaced.
    check(app.changeMapScale(1),"start lease-cancellation scenario");acknowledgeScale(app);app.processMap();
    const auto old_request=app.gpsState().map_request_;check(old_request.token && backend.reading(),"pending writer before screen switch");
    app.screen_=ScreenId::LivePlace;++app.generation_;
    app.ui_.model_.setScreen({ScreenId::LivePlace,DisplayMode::View,app.generation_,app.data_,0,ActionResult::None});
    app.screenResources().enter(ScreenGroup::Common);
    reject_cancel=true;app.processMap();
    check(app.gpsState().map_request_.token==old_request.token && backend.occupied() && app.ui_.model_.mapFrame().leased(),"failed cancel keeps writer and UI loan alive across screen destruction");
    reject_discard=true;app.processMap();
    check(!backend.occupied() && !app.gpsState().map_storage_owned_ && app.ui_.model_.mapFrame().leased(),"failed UI return retains loan after Storage barrier");
    app.processMap();check(!app.gpsState().map_request_.token && !app.ui_.model_.mapFrame().leased(),"retry returns old loan exactly once");
    // Rejected Storage work also needs its previously acquired UI loan returned.
    app.screen_=ScreenId::Map;++app.generation_;app.screenResources().enter(ScreenGroup::Map);
    app.ui_.model_.setScreen({ScreenId::Map,DisplayMode::View,app.generation_,app.data_,0,ActionResult::None});
    reject_request=true;app.processMap();
    check(app.gpsState().map_cancel_ && !app.gpsState().map_storage_owned_ && app.ui_.model_.mapFrame().leased(),"Storage rejection cannot orphan a UI loan");
    app.screen_=ScreenId::LivePlace;app.processMap();
    check(!app.gpsState().map_request_.token && !app.ui_.model_.mapFrame().leased(),"unaccepted operation returns loan without cancelling Storage");
    check(session.pixels==session_pixels.data() && !app.gpsState().map_session_.token,"leaving map returns UI ownership but retains the fixed array");
    std::puts("PASS: real App zoom cancellation, stale completions, direct-buffer ownership, retry barriers, unchanged GPS, no-fix recovery and atomic frame commit");
}
