#include "support/LogReaderFixture.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>
#include "task/storage/log/LogReader.h"
#include "apps/ble/BleLogBrowser.h"
#include "apps/ble/FileTransferProtocol.h"
#include "task/ui/GpsUiModel.h"
#include "task/ui/KeyBindings.h"
#include "task/ui/LogPresentation.h"
using namespace geoputer;
namespace {
void check(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
GpsFix fix(unsigned n) {
    GpsFix f{35.0+n*0.00001,140.0,0,true};
    f.fields=GpsTime|GpsAltitude|GpsSpeed|GpsCourse|GpsHdop|GpsSatellites;
    f.utc_epoch_ms=1789309921000ull+n*1000ull;
    f.altitude_m=-12.345f; f.speed_kmh=36; f.course_deg=183.20f; f.hdop=0.8f; f.satellites=12;
    return f;
}
void file(const std::string& path,unsigned count,uint64_t session=100,unsigned tail=0) {
    std::ofstream out(path,std::ios::binary); uint8_t header[512]; encodeLogHeader(header,session,UINT64_MAX);
    out.write(reinterpret_cast<char*>(header),512);
    for(unsigned n=0;n<count;++n) { uint8_t bytes[32]; check(encodeLogRecord(fix(n),bytes),"encode fixture"); out.write(reinterpret_cast<char*>(bytes),32); }
    for(unsigned n=0;n<tail;++n) out.put('x');
}
LogReadReply run(LogReader& reader,LogReadRequest request,LogWriter* writer=nullptr) {
    check(reader.begin(request),"accept read request");
    for(unsigned n=0;n<1000 && !reader.done();++n) reader.step(writer);
    check(reader.done(),"bounded scan completes"); return reader.result();
}
void fileTransferProtocolTests() {
    using namespace geoputer::ble::file_transfer;
    Receiver receiver;
    Command command;
    const std::string_view path = "/geoputer/export/date.csv";
    uint8_t read[]{0x10,0,0,0,1,2,3,4,0xea,1,0,0};
    writeLe(read+2,path.size(),2);
    const auto* text = reinterpret_cast<const uint8_t*>(path.data());
    check(receiver.append(read,sizeof(read)) && !receiver.take(command) &&
          receiver.append(text,9) && !receiver.take(command) &&
          receiver.append(text+9,path.size()-9) && receiver.take(command),
          "assemble Adafruit path across writes");
    const auto parsed = parsePath(command);
    check(parsed.folder==ManagedFolder::Export && parsed.name=="date.csv" &&
          command.offset==0x04030201 && command.length==490,"parse Adafruit read fields");
    const std::string_view invalid = "/geoputer/logs/../a.gps.dat";
    std::memcpy(command.path.data(),invalid.data(),invalid.size());
    command.path_size=invalid.size();
    check(parsePath(command).folder==ManagedFolder::Invalid,"reject paths outside the virtual root");

    uint8_t frame[ListHeaderBytes+BleFileNameBytes];
    check(listEntry(frame,Status::Ok,1,3,"a.csv",false,1001,8193)==33 &&
          frame[0]==0x51 && frame[1]==1 && readLe(frame+2,2)==5 &&
          readLe(frame+4,4)==1 && readLe(frame+8,4)==3 && readLe(frame+12,4)==0 &&
          readLe(frame+16,4)==1'001'000'000 && readLe(frame+20,4)==0 &&
          readLe(frame+24,4)==8193 && std::memcmp(frame+28,"a.csv",5)==0,"list layout and timestamp units");
    check(listEntry(frame,Status::Ok,3,3)==28 && readLe(frame+2,2)==0 &&
          readLe(frame+4,4)==3 && readLe(frame+8,4)==3,"list terminator");
    readHeader(frame,Status::Ok,490,8193,490);
    check(frame[0]==0x11 && frame[1]==1 && readLe(frame+4,4)==490 &&
          readLe(frame+8,4)==8193 && readLe(frame+12,4)==490,"read reply layout");

    const uint8_t next[]{0x12,1,0,0,0xea,1,0,0,0xea,1,0,0};
    check(receiver.append(read,sizeof(read)) && !receiver.take(command),"receive a partial request");
    receiver.reset();
    check(receiver.append(next,sizeof(next)) && receiver.take(command) && command.op==Op::ReadNext &&
          command.offset==490 && command.length==490,"disconnect drops an incomplete packet");
    const uint8_t write[]{0x20,0,1,0,4,0,0,0,0,0,0,0,0,0,0,0,3,0,0,0,'/'};
    check(receiver.append(write,sizeof(write)) && receiver.take(command) && mutationReply(frame,command,Status::ReadOnly,command.offset)==20 &&
          frame[0]==0x21 && frame[1]==5 && readLe(frame+4,4)==4 && readLe(frame+16,4)==0,
          "read-only write response grants no credit");

    uint8_t borrowed[4]{};
    const uint8_t payload[]{0x22,1,0,0,0,0,0,0,3,0,0,0,'a','b','c'};
    receiver.grant(borrowed,sizeof(borrowed));
    check(receiver.append(payload,13) && !receiver.take(command) &&
          receiver.append(payload+13,2) && receiver.take(command) &&
          !command.path_truncated && std::memcmp(borrowed,"abc",3)==0,"upload takes the granted buffer across writes");
    check(receiver.append(payload,sizeof(payload)) && receiver.take(command) &&
          command.path_truncated,"a second chunk needs a new grant");

}

void bleArchiveTests(const std::string& dir) {
    std::filesystem::create_directory(dir);
    const char* saved="a.gps.dat";
    file(dir+"/"+saved,3,100,3);
    file(dir+"/b.gps.dat",2);
    std::ofstream(dir+"/0.gps.dat").put('x');
    LogWriter writer(dir);
    check(writer.open(654,0)==LogError::None,"open the active BLE log");
    LogCommand command{};
    command.session_id=654;command.sample_seq=1;command.fix=fix(0);
    check(writer.append(command)==LogError::None && writer.flush(1),"create the active file on disk");
    const auto name=std::filesystem::path(std::string(writer.path().view())).filename().string();
    const auto exports=dir+"/export";
    std::filesystem::create_directory(exports);
    ReadFileSlot read_slot;
    const auto datasets=dir+"/dataset";
    std::filesystem::create_directories(datasets+"/test-data");
    std::ofstream(datasets+"/test-data/map.glc") << "map";
    std::ofstream(datasets+"/test-data/.stage") << "hidden";
    BleLogBrowser browser(read_slot,0xff,nullptr,dir,exports,datasets);
    const auto runBrowse=[&](const BleLogBrowseRequest& req, bool cancel = false) {
        auto error = LogReadError::None;
        if (browser.begin(req,writer,error)) {
            bool done=false;
            for (unsigned i=0;i<100 && !done;++i) done=browser.step(req,writer,cancel,error);
            check(done,"BLE reader completes in bounded batches");
        }
        return error;
    };
    const auto browse=[&](BleLogBrowseRequest req, bool cancel = false) {
        struct Result : BleLogBrowseReply { LogReadError error; } result{};
        req.log = &result;
        result.error = runBrowse(req,cancel);
        return result;
    };
    const auto browseTransfer=[&](BleLogBrowseRequest req, bool cancel = false) {
        struct Result : BleTransferListEntry { LogReadError error; } result{};
        req.transfer_entry = &result;
        result.error = runBrowse(req,cancel);
        return result;
    };
    BleLogBrowseRequest request;
    request.folder=ManagedFolder::Geoputer;
    auto folders=browse(request);
    check(folders.count==3 && folders.files[0].directory && !std::strcmp(folders.files[0].name,"dataset"),
          "the same managed directories are visible to NUS");
    request.folder=ManagedFolder::Datasets;
    folders=browse(request);
    check(folders.count==1 && folders.files[0].directory && !std::strcmp(folders.files[0].name,"test-data"),
          "dataset IDs are directory entries");
    request.folder=ManagedFolder::Dataset;
    request.dataset.assign("test-data");
    const auto datasetFiles=browse(request);
    check(datasetFiles.count==1 && datasetFiles.files[0].readable && !std::strcmp(datasetFiles.files[0].name,"map.glc"),
          "dataset listing skips staging files");
    request.kind=BleLogBrowseKind::TransferList;
    check(browseTransfer(request).total==1,"the Adafruit list exposes the same dataset files");
    request.kind=BleLogBrowseKind::FileRead;
    request.version=datasetFiles.files[0].version;
    request.length=3;
    std::strcpy(request.name,"map.glc");
    BleBulkTransfer data;
    std::array<uint8_t,BleBulkChunkBytes> dataBytes{};
    request.bulk=&data;
    request.bytes=dataBytes.data();
    check(browser.openFile(request,writer)==LogReadError::None && data.chunk_bytes==3 &&
          std::memcmp(dataBytes.data(),"map",3)==0,"read a mapset file through the existing byte stream");
    request={};
    auto page=browse(request);
    check(page.error==LogReadError::None && page.count==3 && page.has_older,"paged BLE list reports older files");
    BleLogFileInfo selected;
    bool saw_active=false;
    for (unsigned i=0;i<page.count;++i) {
        const auto& entry=page.files[i];
        if (entry.name==name) saw_active=!entry.readable;
        if (!std::strcmp(entry.name,saved)) selected=entry;
    }
    // Undated active files may appear on the second page.
    std::strcpy(request.name,page.files[page.count-1].name);
    page=browse(request);
    check(page.error==LogReadError::None && page.count==1 && !page.has_older,"cursor resumes at the older filename");
    if (page.files[0].name==name) saw_active=!page.files[0].readable;
    check(saw_active && selected.readable && selected.size_bytes==611 && selected.modified_utc_ms!=UINT64_MAX,
          "list returns metadata and marks only the writer-owned log busy");
    request={};
    request.kind=BleLogBrowseKind::Point;
    std::strcpy(request.name,saved);
    request.version=selected.version;
    request.index=2;
    auto point=browse(request);
    GpsFix actual{};
    check(point.error==LogReadError::None && decodeLogRecord(point.record,actual) && actual.utc_epoch_ms==fix(2).utc_epoch_ms,
          "BLE reads the requested point with the other writer still open");
    request.index=3;
    check(browse(request).error==LogReadError::Range,"the partial trailing bytes do not form a point");
    request.index=0;
    {std::fstream out(dir+"/"+saved,std::ios::binary|std::ios::in|std::ios::out);out.seekp(512+32);out.put('x');}
    request={}; request.kind=BleLogBrowseKind::List;
    page=browse(request);
    for (unsigned i=0;i<page.count;++i) if (!std::strcmp(page.files[i].name,saved)) selected=page.files[i];
    request.kind=BleLogBrowseKind::Point;
    std::strcpy(request.name,saved);request.version=selected.version;
    check(browse(request).error==LogReadError::None,"corruption outside the requested point is ignored");
    request.index=1;
    check(browse(request).error==LogReadError::Corrupt,"the requested point is CRC-checked");
    file(dir+"/"+saved,4,100);
    check(browse(request).error==LogReadError::Changed,"a changed version requires a new list");
    std::strcpy(request.name,name.c_str());
    check(browse(request).error==LogReadError::Active,"the currently retained writer file cannot be read");
    std::strcpy(request.name,"missing.gps.dat");
    check(browse(request).error==LogReadError::NotFound,"missing file is distinguished from stale version");
    std::strcpy(request.name,"../a.gps.dat");
    check(browse(request).error==LogReadError::InvalidName,"only log names can reach Storage");
    request={};
    check(browse(request,true).error==LogReadError::Cancelled &&
          browse(request).error==LogReadError::None,"cancelled list can be replaced on reconnect");

    std::string contents(9000,'\0');
    for (size_t n=0;n<contents.size();++n) contents[n]=static_cast<char>(n % 239);
    { std::ofstream output(exports+"/z.gpx",std::ios::binary); output.write(contents.data(),contents.size()); }
    std::ofstream(exports+"/y.kml").put('y');
    std::ofstream(exports+"/a.csv").put('a');
    std::ofstream(exports+"/.staging.part").put('h');
    std::filesystem::create_directory(exports+"/zz.gpx");
    request={};
    request.exported=true;
    request.limit=2;
    page=browse(request);
    check(page.error==LogReadError::None && page.count==2 && page.has_older &&
          !std::strcmp(page.files[0].name,"z.gpx") && !std::strcmp(page.files[1].name,"y.kml"),
          "export list skips directories and hidden files, and sorts before paging");
    const auto exported=page.files[0];
    std::strcpy(request.name,page.files[1].name);
    page=browse(request);
    check(page.error==LogReadError::None && page.count==1 && !page.has_older &&
          !std::strcmp(page.files[0].name,"a.csv"),"export list cursor");
    check(browse(request,true).error==LogReadError::Cancelled && browse(request).count==1,"cancel and reopen export list");

    BleBulkTransfer transfer;
    std::array<uint8_t,BleBulkChunkBytes> chunk;
    request.kind=BleLogBrowseKind::FileRead;
    request.bulk=&transfer;
    request.bytes=chunk.data();
    request.version=exported.version;
    request.index=50;
    request.length=UINT32_MAX;
    std::strcpy(request.name,exported.name);
    check(browser.openFile(request,writer)==LogReadError::None &&
          transfer.total_bytes==8950 && transfer.eof,"clip byte range at EOF");
    size_t received=0;
    do {
        check(std::memcmp(chunk.data(),contents.data()+50+received,transfer.chunk_bytes)==0,"export byte contents");
        received+=transfer.chunk_bytes;
    } while (received<transfer.total_bytes && browser.readBulk(transfer,chunk.data())==LogReadError::None);
    check(received==transfer.total_bytes && browser.readBulk(transfer,chunk.data())==LogReadError::Io,
          "the last chunk releases the Storage file");
    request.index=9000;
    check(browser.openFile(request,writer)==LogReadError::None && !transfer.total_bytes && transfer.eof,
          "EOF has no binary payload");
    ++request.index;
    check(browser.openFile(request,writer)==LogReadError::Range,"offset beyond EOF");
    --request.version;
    check(browser.openFile(request,writer)==LogReadError::Changed,"resume refuses a stale file version");
    std::strcpy(request.name,"../a.gps.dat");
    check(browser.openFile(request,writer)==LogReadError::InvalidName,"export file identifiers stay within the directory");
    request.exported=false;
    std::strcpy(request.name,name.c_str());
    check(browser.openFile(request,writer)==LogReadError::Active,"retained log can't be downloaded");
    request.log = &page;
    check(browser.readLogInfo(request,writer)==LogReadError::Active &&
          browser.openRecords(request,writer)==LogReadError::Active,"retained log is busy for both record APIs");
    std::strcpy(request.name,saved);
    request.index=0;
    request.length=512;
    page=browse(BleLogBrowseRequest{});
    for (unsigned i=0;i<page.count;++i)
        if (!std::strcmp(page.files[i].name,saved)) request.version=page.files[i].version;
    check(browser.openFile(request,writer)==LogReadError::None && transfer.chunk_bytes==512 &&
          !transfer.eof,"read an inactive log by byte range");

    request={};
    request.kind=BleLogBrowseKind::TransferList;
    for (unsigned i=0;i<12;++i) std::ofstream(dir+"/ignore"+std::to_string(i)+".txt").put('i');
    auto entry=browseTransfer(request);
    check(entry.error==LogReadError::None && entry.total==2 && entry.name[0] && browser.hasStream(),
          "Adafruit counts valid entries and excludes the active and incomplete logs");
    const std::string first=entry.name;
    request.kind=BleLogBrowseKind::TransferListNext;
    entry=browseTransfer(request);
    check(entry.error==LogReadError::None && entry.total==2 && entry.name[0] && !browser.hasStream() &&
          first!=entry.name,"last entry closes the directory iterator");
    request.kind=BleLogBrowseKind::TransferList;
    request.exported=true;
    std::ofstream(exports+"/ignore.txt").put('i');
    entry=browseTransfer(request);
    check(entry.error==LogReadError::None && entry.total==3 && entry.name[0] && browser.hasStream(),
          "Adafruit lists only GPX, KML and CSV exports");
    request.kind=BleLogBrowseKind::TransferListNext;
    check(browseTransfer(request,true).error==LogReadError::Cancelled && !browser.hasStream(),
          "Adafruit cancellation releases the directory iterator");

    request.kind=BleLogBrowseKind::FileStream;
    request.bulk=&transfer;
    request.bytes=chunk.data();
    request.length=UINT32_MAX;
    request.index=50;
    std::strcpy(request.name,"z.gpx");
    check(browser.openFile(request,writer)==LogReadError::None && transfer.total_bytes==9000 &&
          transfer.chunk_bytes==BleBulkChunkBytes && browser.hasStream() &&
          read_slot.inUse() && !browser.releaseReadSlot() &&
          std::memcmp(chunk.data(),contents.data()+50,transfer.chunk_bytes)==0,
          "Adafruit reports full size and reads into the borrowed buffer");
    check(browser.readBulk(transfer,chunk.data())==LogReadError::None && transfer.chunk_bytes==758 &&
          !browser.hasStream() && !read_slot.inUse() && browser.releaseReadSlot() &&
          std::memcmp(chunk.data(),contents.data()+50+BleBulkChunkBytes,758)==0,
          "Adafruit refill returns the remaining bytes and closes the file");
    request.index=9000;
    check(browser.openFile(request,writer)==LogReadError::None && transfer.total_bytes==9000 && !transfer.chunk_bytes,
          "Adafruit EOF preserves full size");
    std::strcpy(request.name,"ignore.txt");
    check(browser.openFile(request,writer)==LogReadError::InvalidName,"Adafruit direct reads use the export filter");
    request.exported=false;
    std::strcpy(request.name,name.c_str());
    check(browser.openFile(request,writer)==LogReadError::Active,"Adafruit direct reads reject the active log");

}
void bleRecordTests(const std::string& dir) {
    std::filesystem::create_directory(dir);
    const std::string name = "records.gps.dat";
    const auto path = dir+"/"+name;
    const unsigned count = BleBulkChunkBytes/LogRecordBytes + 6;
    file(path,count,100,5);
    // The range sends original record bytes, even if a point has a bad CRC.
    { std::fstream out(path,std::ios::binary|std::ios::in|std::ios::out);
      out.seekp(LogHeaderBytes + 4*LogRecordBytes); out.put('x'); }
    LogWriter writer(dir);
    ReadFileSlot slot;
    BleLogBrowser browser(slot,0xff,nullptr,dir);
    BleLogBrowseReply reply{};
    BleBulkTransfer transfer{};
    std::array<uint8_t,BleBulkChunkBytes> bytes{};
    BleLogBrowseRequest request;
    request.log = &reply;
    auto error = LogReadError::None;
    check(browser.begin(request,writer,error) && browser.step(request,writer,false,error) &&
          error == LogReadError::None && reply.count == 1,"list range fixture");
    request.version = reply.files[0].version;
    std::strcpy(request.name,reply.files[0].name);
    request.bytes = bytes.data();
    check(browser.readLogInfo(request,writer) == LogReadError::None &&
          reply.metadata.format == 1 && reply.metadata.records == count &&
          reply.metadata.started == UINT64_MAX && !browser.hasStream(),"read header and count without reading points");

    request.bulk = &transfer;
    request.index = 3;
    request.length = 2;
    check(browser.openRecords(request,writer) == LogReadError::None &&
          transfer.chunk_bytes == 2*LogRecordBytes && !transfer.eof && !browser.hasStream(),
          "read an interior record range");
    std::ifstream expect(path,std::ios::binary);
    expect.seekg(LogHeaderBytes + request.index*LogRecordBytes);
    request.length = UINT32_MAX;
    check(browser.openRecords(request,writer) == LogReadError::None &&
          transfer.total_bytes == (count-3)*LogRecordBytes && transfer.eof && browser.hasStream(),
          "clip record range at the last complete record before the tail");
    std::array<uint8_t,BleBulkChunkBytes> expected{};
    uint32_t received = 0;
    do {
        expect.read(reinterpret_cast<char*>(expected.data()),transfer.chunk_bytes);
        check(expect.good() && std::memcmp(bytes.data(),expected.data(),transfer.chunk_bytes)==0,
              "stream the original record bytes across buffer refills");
        received += transfer.chunk_bytes;
    } while (browser.hasStream() && browser.readBulk(transfer,bytes.data()) == LogReadError::None);
    check(received == transfer.total_bytes && !browser.hasStream(),"complete the clipped range");

    request.index = count;
    check(browser.openRecords(request,writer) == LogReadError::None &&
          transfer.eof && !transfer.total_bytes && !browser.hasStream(),"empty range at record EOF");
    ++request.index;
    check(browser.openRecords(request,writer) == LogReadError::Range && !browser.hasStream(),"range beyond record EOF");
    --request.version;
    check(browser.readLogInfo(request,writer) == LogReadError::Changed &&
          browser.openRecords(request,writer) == LogReadError::Changed,"both commands check file version");
    ++request.version;
    const auto modified = std::filesystem::last_write_time(path);
    { std::fstream out(path,std::ios::binary|std::ios::in|std::ios::out); out.put('x'); }
    std::filesystem::last_write_time(path,modified);
    check(browser.readLogInfo(request,writer) == LogReadError::Header &&
          browser.openRecords(request,writer) == LogReadError::Header &&
          !browser.hasStream(),"bad header with matching version releases the file");
}

void statisticsTests(const std::string& dir) {
    std::filesystem::create_directory(dir);
    const char* name="20261027_000000_0.gps.dat";const auto path=dir+"/"+name;
    test_storage::LogReader reader(dir);LogReadRequest req{};req.kind=LogReadKind::Statistics;req.token=87;req.screen_generation=19;
    std::strcpy(req.name,name);
    file(path,0);auto result=run(reader,req);
    check(result.error==LogReadError::None && result.data.statistics.processed==0 && result.data.statistics.distance_m==0 && !result.data.statistics.has_speed,"empty statistics completes without invented measurements");
    file(path,25);check(reader.begin(req) && !reader.step(),"statistics yields at eight records");
    check(reader.progress().processed==8 && reader.progress().total==25 && reader.progress().token==87,"progress preserves job identity and bounded work");
    // Append after the range was captured: the result must not chase the writer.
    {std::ofstream append(path,std::ios::binary|std::ios::app);uint8_t bytes[32];encodeLogRecord(fix(25),bytes);append.write(reinterpret_cast<char*>(bytes),32);}
    while(!reader.done())reader.step();
    result=reader.result();
    const auto& stats=result.data.statistics;
    check(result.error==LogReadError::None && result.summary.records==25 && stats.processed==25,"appended suffix is outside the pinned statistics range");
    check(stats.distance_m>26.6 && stats.distance_m<26.8 && stats.has_speed && stats.max_speed_kmh==36 && stats.has_altitude && std::abs(stats.min_altitude_m+12.345)<0.002,"streaming distance and valid speed/altitude extrema");
    check(reader.begin(req) && !reader.step(),"start cancellable calculation");reader.cancel();
    check(reader.done() && reader.result().error==LogReadError::Cancelled && reader.releaseForReuse(),"cancellation closes the file before reuse");
    file(path,25);{std::fstream f(path,std::ios::binary|std::ios::in|std::ios::out);f.seekp(512+12*32+10);f.put('x');}
    result=run(reader,req);check(result.error==LogReadError::Corrupt && result.failed_record==12,"middle-record corruption never becomes successful partial statistics");
    req.session_id=999;file(path,1);check(run(reader,req).error==LogReadError::Changed,"statistics refuses a replaced session");req.session_id=0;
    LogStatisticsAccumulator kernel;GpsFix a{};a.valid=true;a.longitude=179.999;kernel.add(a);a.longitude=-179.999;kernel.add(a);
    check(kernel.value.distance_m>222 && kernel.value.distance_m<223 && !kernel.value.has_speed && !kernel.value.has_altitude,"antimeridian and missing optional fields");
    LogStatisticsAccumulator one;one.add(a);check(one.value.distance_m==0,"one point has zero distance");
    a.latitude=90;one.add(a);check(std::isfinite(one.value.distance_m),"polar distances remain finite");
    // A retained writer uses its existing FIL. Closing it during the scan is safe.
    LogWriter writer(dir);check(writer.open(654,0)==LogError::None,"statistics active writer");
    for(unsigned n=0;n<25;++n) {LogCommand command{};command.session_id=654;command.sample_seq=n+1;command.fix=fix(n);check(writer.append(command)==LogError::None,"stats writer append");}
    check(writer.requestFlush(654,25,false)==LogError::None && writer.flush(1),"save statistics input");
    const auto active_name=std::filesystem::path(std::string(writer.path().view())).filename().string();std::strcpy(req.name,active_name.c_str());req.session_id=654;
    check(reader.begin(req) && !reader.step(&writer) && reader.progress().processed==8,"active writer statistics first batch");
    check(writer.requestFlush(654,25,true)==LogError::None && writer.flush(2),"close writer between statistics batches");
    while(!reader.done())reader.step(&writer);
    check(reader.result().error==LogReadError::None && reader.result().data.statistics.processed==25,"closed writer falls back to the pinned file without duplicate or missing points");
}
void statisticsUiTests() {
    UiData data{};data.settings=defaultSettings();auto& view=data.editBrowse();view.summary.records=25;
    GpsUiModel properties;properties.setScreen({ScreenId::LogProperties,DisplayMode::View,1,data,0,ActionResult::None});
    properties.keyPressed(UiKey::Enter,1);
    check(properties.snapshot().action.browse_action==BrowseAction::OpenPoint,"properties Enter opens text");
    GpsUiModel menu;menu.setScreen({ScreenId::LogProperties,DisplayMode::View,1,data,0,ActionResult::None});
    menu.keyPressed(UiKey::OpenMap,1);
    check(!menu.confirming() && menu.snapshot().action.kind==ActionKind::None,"unavailable map shortcut is ignored without a dialog");
    menu.keyPressed(UiKey::OpenGpsLogger,2);
    check(menu.snapshot().action.browse_action==BrowseAction::Statistics,"3 directly requests statistics");
    view.loading=true;view.statistics_from_point=true;
    GpsUiModel busy;busy.setScreen({ScreenId::LogStatistics,DisplayMode::View,1,data,0,ActionResult::None});
    busy.keyPressed(UiKey::Recalculate,1);check(busy.snapshot().action.kind==ActionKind::None,"R cannot overlap a running scan");
    busy.keyPressed(UiKey::Escape,2);check(busy.snapshot().action.target==ScreenId::LogPoint,"statistics Esc returns to caller while scan cancels");
    data.settings.screen_timeout=0;GpsUiModel timer;timer.setScreen({ScreenId::LogStatistics,DisplayMode::View,1,data,0,ActionResult::None});
    timer.tick(10);timer.tick(5009);
    check(timer.snapshot().action.kind==ActionKind::None,"statistics stays visible until the idle deadline");
    timer.tick(5010);
    const auto sleep=timer.snapshot().action;
    check(sleep.kind==ActionKind::Sleep,"a running statistics job follows the normal timeout");
    timer.updateContent({DisplayMode::Background,1,data,sleep.action_id,ActionResult::Applied});
    timer.keyPressed(UiKey::Escape,5011);
    const auto wake=timer.snapshot().action;
    check(wake.kind==ActionKind::Wake && timer.data().browse().loading,"the wake key leaves the statistics job in place");
}
void listTests(const std::string& dir) {
    std::filesystem::create_directory(dir);
    for(unsigned n=0;n<17;++n) { char name[64];std::snprintf(name,sizeof(name),"20261016_0100%02u_0.gps.dat",n);file(dir+"/"+name,n+1); }
    file(dir+"/undated_0000000000000064_0.gps.dat",1);
    std::ofstream(dir+"/ignored.txt").put('x');
    std::filesystem::create_directory(dir+"/directory.gps.dat");
    test_storage::LogReader reader(dir); LogReadRequest req{}; req.kind=LogReadKind::List;
    auto first=run(reader,req);
    check(first.count==6 && !first.has_newer && first.has_older && std::strcmp(first.data.list.names[0],"20261016_010016_0.gps.dat")==0,"newest six names, skipping other files and directories");
    check(first.data.list.total_files==18 && first.data.list.first_index==0 && first.data.list.records[0]==17 && first.data.list.records[5]==12,"list carries size-derived records and total without growing its payload");
    req.direction=LogListDirection::Older; std::strcpy(req.anchor,first.data.list.names[5]); auto second=run(reader,req);
    check(second.count==6 && second.has_newer && second.has_older && std::strcmp(second.data.list.names[0],"20261016_010010_0.gps.dat")==0,"older page uses bounded filename anchor");
    check(second.data.list.first_index==6 && second.data.list.records[0]==11 && second.data.list.records[5]==6,"sorted names and sizes move together on older pages");
    req.direction=LogListDirection::Newer; std::strcpy(req.anchor,second.data.list.names[0]); auto previous=run(reader,req);
    check(previous.count==first.count && !previous.has_newer && std::memcmp(previous.data.list.names,first.data.list.names,sizeof(first.data.list.names))==0,"newer returns the immediately previous page");
    req.direction=LogListDirection::Older; std::strcpy(req.anchor,second.data.list.names[5]); auto last=run(reader,req);
    check(last.count==6 && !last.has_older && last.has_newer && std::strncmp(last.data.list.names[5],"undated_",8)==0,"undated files follow known dates and last page ends");
    req={};req.kind=LogReadKind::List;req.count=4;
    const auto usb_first=run(reader,req);
    check(usb_first.count==4 && !usb_first.has_newer && usb_first.has_older,
          "USB list uses four rows without changing the normal six-row default");
    req.direction=LogListDirection::Older;std::strcpy(req.anchor,usb_first.data.list.names[3]);
    const auto usb_second=run(reader,req);
    check(usb_second.count==4 && std::strcmp(usb_second.data.list.names[0],"20261016_010012_0.gps.dat")==0,
          "USB older page advances exactly four filenames");
    req.direction=LogListDirection::Newer;std::strcpy(req.anchor,usb_second.data.list.names[0]);
    const auto usb_previous=run(reader,req);
    check(usb_previous.count==4 && !usb_previous.has_newer &&
          std::memcmp(usb_first.data.list.names,usb_previous.data.list.names,sizeof(usb_first.data.list.names))==0,
          "USB reverse paging returns the same four-row page");
    req.direction=LogListDirection::Newest;req.count=7;
    check(run(reader,req).error==LogReadError::Range,"oversized filename pages fail before scanning");
    req.count=0;
    req.direction=LogListDirection::Newest; req.anchor[0]=0;
    check(reader.begin(req) && !reader.step(),"directory scanning yields after ten entries"); reader.cancel();
    check(reader.done() && reader.result().error==LogReadError::Cancelled,"cancel closes unfinished scan");
    const std::string missing_directory=dir+"/missing";
    test_storage::LogReader missing(missing_directory); check(run(missing,req).count==0 && missing.result().error==LogReadError::None,"no logs directory is an empty list");
}
void sizeOnlyTests(const std::string& dir) {
    std::filesystem::create_directory(dir);
    auto bytes=[&](const char* name,size_t count) {std::ofstream f(dir+"/"+name,std::ios::binary);for(size_t n=0;n<count;++n)f.put('x');};
    bytes("c.gps.dat",512+5*32+31);bytes("b.gps.dat",100);bytes("a.gps.dat",512);
    bytes("d.gps.dat",0);std::filesystem::resize_file(dir+"/d.gps.dat",UINT32_MAX); // Sparse FAT32-limit fixture, no content read.
    test_storage::LogReader reader(dir);LogReadRequest request{};request.kind=LogReadKind::List;
    const auto reply=run(reader,request);
    check(reply.error==LogReadError::None && reply.count==4 && reply.data.list.total_files==4,"listing does not validate deliberately corrupt headers/records");
    check(reply.data.list.records[0]==LogMaxRecords && reply.data.list.records[1]==5 && reply.data.list.records[2]==0 && reply.data.list.records[3]==0,"size-only counts floor tails and guard short files");
    char display[29];logListDisplayName("20261026_120000_0.gps.dat",display);
    check(!std::strcmp(display,"20261026_120000_0"),"display omits the entire .gps.dat suffix");
    logListDisplayName("undated_0000000000000064_4294967295.gps.dat",display);
    check(std::strlen(display)==28 && !std::strcmp(display+25,EllipsisUtf8),"long names use one display cell after suffix removal");
}

void readTests(const std::string& dir) {
    std::filesystem::create_directory(dir); const std::string name="20261016_093012_0.gps.dat",path=dir+"/"+name;
    file(path,25,100,5);
    test_storage::LogReader reader(dir); LogReadRequest req{};req.kind=LogReadKind::Summary;std::strcpy(req.name,name.c_str());
    auto summary=run(reader,req);
    check(summary.error==LogReadError::None && summary.summary.records==25 && summary.summary.tail==5 && summary.summary.first_utc==fix(0).utc_epoch_ms && summary.summary.last_utc==fix(24).utc_epoch_ms,"summary validates endpoints and reports partial tail without truncation");
    check(std::filesystem::file_size(path)==512+25*32+5,"read leaves source file unchanged");
    req.kind=LogReadKind::Records;req.session_id=100;req.limit=25;req.count=10;req.start=20;
    auto end=run(reader,req);
    check(end.error==LogReadError::None && end.count==5 && end.eof,"final batch returns fewer than ten");
    GpsFix decoded{};check(decodeLogRecord(end.data.records[0],decoded) && decoded.utc_epoch_ms==fix(20).utc_epoch_ms && decoded.fields==126,"record decoder preserves fields and timestamps");
    req.start=25;end=run(reader,req);check(end.count==0 && end.eof,"snapshot limit permits zero-row EOF");
    req.start=26;check(run(reader,req).error==LogReadError::Range,"out of range is a failure");
    req.start=0;req.limit=26;check(run(reader,req).error==LogReadError::Changed,"shrunk file cannot silently change frozen upper limit");
    req.limit=25;req.session_id=101;check(run(reader,req).error==LogReadError::Changed,"replacement session is rejected");
    req.session_id=100;req.count=11;check(run(reader,req).error==LogReadError::Range,"request cap is ten");
    req.count=10;std::strcpy(req.name,"../escape.gps.dat");check(run(reader,req).error==LogReadError::InvalidName,"path traversal never opens a file");std::strcpy(req.name,name.c_str());
    { std::fstream out(path,std::ios::binary|std::ios::in|std::ios::out);out.seekp(512+12*32);out.put('x'); }
    req.start=10;auto bad=run(reader,req);
    check(bad.error==LogReadError::Corrupt && bad.failed_record==12 && bad.count==0,"corrupt record fails its batch without renumbering");
    req.count=1;req.start=11;check(run(reader,req).error==LogReadError::None,"one-record fallback can inspect valid neighbor");
    req.start=12;check(run(reader,req).error==LogReadError::Corrupt,"bad record retains its physical number");
    req.start=13;check(run(reader,req).error==LogReadError::None,"later valid records remain accessible");
    uint8_t record[32];encodeLogRecord(fix(0),record);record[27]&=~GpsAltitude;logPut(record+28,logCrc32(record,28),4);
    check(!decodeLogRecord(record,decoded),"valid CRC does not permit noncanonical invalid fields");
    file(path,1);{ std::fstream out(path,std::ios::binary|std::ios::in|std::ios::out);uint8_t header[512];encodeLogHeader(header,100,0);logPut(header+8,2,2);logPut(header+508,logCrc32(header,508),4);out.write(reinterpret_cast<char*>(header),512); }
    req.kind=LogReadKind::Summary;check(run(reader,req).error==LogReadError::Unsupported,"future file version is not parsed as v1");
    char text[32];formatLogDateTime(1789309921000ull,text,sizeof(text),9);check(std::strcmp(text,"2026-09-13 23:32:01")==0,"viewer dates use configured UTC+9");
    formatLogDateTime(1789309921000ull,text,sizeof(text),-5);check(std::strcmp(text,"2026-09-13 09:32:01")==0,"viewer uses configured negative offset");
    formatLogDateTime(UINT64_MAX,text,sizeof(text),9);check(std::strcmp(text,"--")==0,"unknown time is never replaced with current time");
}
void activeTests(const std::string& dir) {
    LogWriter writer(dir);check(writer.open(100,0)==LogError::None,"active log opens");
    for(unsigned n=0;n<25;++n) { LogCommand p{};p.session_id=100;p.sample_seq=n+1;p.fix=fix(n);check(writer.append(p)==LogError::None,"active append"); }
    check(writer.flush(1000),"commit first active prefix");
    test_storage::LogReader reader(dir);LogReadRequest req{};req.kind=LogReadKind::Summary;
    std::strcpy(req.name,std::filesystem::path(std::string(writer.path().view())).filename().string().c_str());
    auto summary=run(reader,req,&writer);check(summary.summary.records==25,"active summary uses committed prefix");
    for(unsigned n=25;n<30;++n) { LogCommand p{};p.session_id=100;p.sample_seq=n+1;p.fix=fix(n);check(writer.append(p)==LogError::None,"new active points remain in RAM"); }
    check(run(reader,req,&writer).summary.records==25,"active RAM is excluded from viewer");
    check(writer.flush(2000),"flush after read restores writer position");
    req.kind=LogReadKind::Records;req.session_id=100;req.limit=25;req.start=20;req.count=10;
    auto fixed=run(reader,req,&writer);check(fixed.count==5 && fixed.eof,"appended points do not move existing viewer upper bound");
    check(writer.requestFlush(100,30,true)==LogError::None && writer.flush(3000),"active file can close after reader operations");
    req.kind=LogReadKind::Summary;check(run(reader,req,&writer).summary.records==30,"closed file uses independent read-only handle");
}
void uiTests() {
    GpsUiModel ui;UiData data{};data.settings=defaultSettings();data.editBrowse().count=6;data.editBrowse().has_older=true;data.editBrowse().revision=1;
    std::strcpy(data.editBrowse().names[0],"20261016_093012_0.gps.dat");
    ui.setScreen({ScreenId::Logs,DisplayMode::View,1,data,0,ActionResult::None});
    for(unsigned i=0;i<5;++i)ui.keyPressed(UiKey::Down,i+1);
    ui.keyPressed(UiKey::Down,10);check(ui.snapshot().action.browse_action==BrowseAction::Older,"bottom Down requests older page");
    auto action=ui.snapshot().action;ui.updateContent({DisplayMode::View,1,data,action.action_id,ActionResult::Applied});
    ui.keyPressed(UiKey::Left,11);check(ui.snapshot().action.kind==ActionKind::None,"left/right remain limited to Settings");
    data.editBrowse().loading=true;ui.updateContent({DisplayMode::View,1,data,0,ActionResult::None});
    ui.keyPressed(UiKey::Escape,12);check(ui.snapshot().action.target==ScreenId::LivePlace,"Escape returns to Live during a pending read");
    data.editBrowse().loading=false;data.editBrowse().summary.records=25;data.editBrowse().target=9;
    ui.setScreen({ScreenId::LogPoint,DisplayMode::View,2,data,ui.snapshot().action.action_id,ActionResult::Applied});
    ui.keyPressed(UiKey::Right,13);check(ui.snapshot().action.browse_index==10,"point navigation crosses ten-record cache boundary");
    action=ui.snapshot().action;data.editBrowse().target=24;ui.updateContent({DisplayMode::View,2,data,action.action_id,ActionResult::Applied});
    ui.keyPressed(UiKey::Down,14);check(ui.snapshot().action.kind==ActionKind::None,"last record does not wrap to first");
    ui.keyPressed(UiKey::Escape,15);check(ui.snapshot().action.target==ScreenId::LogProperties,"point Escape returns to properties");
    action=ui.snapshot().action;
    data.editBrowse().summary.session_id=12;data.editBrowse().summary.records=25;
    data.settings.dataset=0;data.dataset.state=PlaceState::Unselected;
    data.editBrowse().summary.records=25;
    ui.setScreen({ScreenId::LogPoint,DisplayMode::View,3,data,action.action_id,ActionResult::Applied});
    ui.keyPressed(UiKey::OpenMap,20);
    check(ui.snapshot().action.kind==ActionKind::None,"2 is unavailable without a dataset while text remains usable");
    data.editBrowse().target=12;
    ui.setScreen({ScreenId::LogPoint,DisplayMode::View,4,data,action.action_id,ActionResult::Applied});
    ui.keyPressed(UiKey::Up,20);action=ui.snapshot().action;check(action.browse_index==2,"up skips ten points");
    ui.updateContent({DisplayMode::View,4,data,action.action_id,ActionResult::Applied});
    ui.keyPressed(UiKey::FirstPoint,21);action=ui.snapshot().action;check(action.browse_index==0,"B requests first point");
    ui.updateContent({DisplayMode::View,4,data,action.action_id,ActionResult::Applied});
    ui.keyPressed(UiKey::LastPoint,22);action=ui.snapshot().action;check(action.browse_index==24,"E requests last point");
    ui.updateContent({DisplayMode::View,4,data,action.action_id,ActionResult::Applied});
    ui.keyPressed(UiKey::OpenMap,23);check(ui.snapshot().action.kind==ActionKind::None,"2 cannot open unusable map");

}
struct DeleteActivity : StorageObserver {
    unsigned depth=0,accesses=0;
    void sdBegin() override {++depth;++accesses;}
    void sdEnd() override {check(depth>0,"balanced delete SD scope");--depth;}
    void cacheState(RgCacheState,bool) override {}
};
void deleteTests(const std::string& dir) {
    namespace fs=std::filesystem;
    fs::create_directory(dir);
    const std::string name="20261016_093012_0.gps.dat",path=dir+"/"+name;
    file(path,1);
    DeleteActivity activity;test_storage::LogReader reader(dir,&activity);
    LogReadRequest req{};req.kind=LogReadKind::Delete;req.token=71;req.screen_generation=9;
    std::strcpy(req.name,name.c_str());
    check(run(reader,req).error==LogReadError::Unconfirmed && fs::exists(path) && !activity.accesses,
          "unconfirmed deletion is rejected without touching SD");
    req.confirmed=true;
    auto removed=run(reader,req);
    check(removed.error==LogReadError::None && removed.request.token==71 && removed.request.screen_generation==9 &&
          !fs::exists(path) && !activity.depth,"confirmed delete removes only the chosen file and retains result identity");
    check(run(reader,req).error==LogReadError::NotFound,"disappeared log reports a distinct failure");
    file(path,1);std::strcpy(req.name,"../outside.gps.dat");
    check(run(reader,req).error==LogReadError::InvalidName && fs::exists(path),"delete rejects traversal");
    std::strcpy(req.name,"directory.gps.dat");fs::create_directory(dir+"/"+req.name);
    check(run(reader,req).error==LogReadError::InvalidName && fs::is_directory(dir+"/"+req.name),"delete never removes a directory");
    std::strcpy(req.name,name.c_str());
    if(::getuid()!=0) {
        fs::permissions(dir,fs::perms::owner_read|fs::perms::owner_exec);
        const auto failed=run(reader,req);
        fs::permissions(dir,fs::perms::owner_all);
        check(failed.error==LogReadError::DeleteFailed && fs::exists(path) && !activity.depth,
              "unlink failure preserves the file and reports a delete-specific error");
    }
    LogWriter writer(dir);check(writer.open(900,0)==LogError::None,"writer for protected deletion");
    LogCommand initial{};initial.session_id=900;initial.sample_seq=1;initial.fix=fix(0);
    initial.fix.fields&=~GpsTime;initial.fix.utc_epoch_ms=UINT64_MAX;
    check(writer.append(initial)==LogError::None && writer.flush(500),"create and save an undated active log");
    const auto active_name=fs::path(std::string(writer.path().view())).filename().string();
    std::strcpy(req.name,active_name.c_str());const auto before=activity.accesses;
    check(run(reader,req,&writer).error==LogReadError::Active && fs::exists(std::string(writer.path().view())) && activity.accesses==before,
          "open recording cannot be deleted and protection performs no SD access");
    for(size_t n=0;n<std::strlen(req.name)-8;++n) if(req.name[n]>='a'&&req.name[n]<='z')req.name[n]-=32;
    check(run(reader,req,&writer).error==LogReadError::Active,"FAT32 case aliases cannot bypass active-file protection");
    std::strcpy(req.name,active_name.c_str());
    LogCommand sample{};sample.session_id=900;sample.sample_seq=2;sample.fix=fix(1);
    check(writer.append(sample)==LogError::None && writer.requestFlush(900,2,true)==LogError::None,"create closing session with unsaved data");
    check(run(reader,req,&writer).error==LogReadError::Active && writer.snapshot().buffered==1,"closing buffered log remains protected");
    std::strcpy(req.name,name.c_str());
    check(run(reader,req,&writer).error==LogReadError::None && writer.snapshot().buffered==1 && fs::exists(std::string(writer.path().view())),
          "deleting another log leaves the active writer and RAM queue intact");
    check(writer.flush(1000),"close protected log after saving retained records");
    std::strcpy(req.name,active_name.c_str());
    check(run(reader,req,&writer).error==LogReadError::None && !fs::exists(fs::path(dir)/active_name),"fully closed and saved file can be deleted");

    // Inclusive refresh keeps the old first row when it survives deletion.
    for(unsigned n=0;n<8;++n) {char row[64];std::snprintf(row,sizeof(row),"20261016_0100%02u_0.gps.dat",n);file(dir+"/"+row,1);}
    req={};req.kind=LogReadKind::List;auto first=run(reader,req);
    req.direction=LogListDirection::FromAnchor;std::strcpy(req.anchor,first.data.list.names[0]);
    auto refreshed=run(reader,req);
    check(refreshed.count==6 && !refreshed.has_newer && refreshed.has_older && !std::strcmp(refreshed.data.list.names[0],first.data.list.names[0]),
          "inclusive refresh preserves the current page start");
    LogReadRequest del{};del.kind=LogReadKind::Delete;del.confirmed=true;std::strcpy(del.name,first.data.list.names[0]);
    check(run(reader,del).error==LogReadError::None,"delete first row for anchored refresh");
    refreshed=run(reader,req);
    check(refreshed.count==6 && !std::strcmp(refreshed.data.list.names[0],first.data.list.names[1]),"removed page anchor still resumes at its next surviving row");
    std::strcpy(req.anchor,"00000000_000000_0.gps.dat");refreshed=run(reader,req);
    check(!refreshed.count && refreshed.has_newer,"empty old page signals a previous page for fallback");
    req.direction=LogListDirection::Newer;
    check(run(reader,req).count==6,"previous-page fallback can fill an emptied final page");
    check(!activity.depth,"all delete and refresh SD scopes are balanced");
}
void deleteUiTests() {
    UiData data{};data.settings=defaultSettings();data.editBrowse().count=3;data.editBrowse().selected=1;data.editBrowse().revision=7;
    for(unsigned n=0;n<3;++n)std::snprintf(data.editBrowse().names[n],LogNameBytes,"20261016_09301%u_0.gps.dat",n);
    GpsUiModel ui;ui.setScreen({ScreenId::Logs,DisplayMode::View,1,data,0,ActionResult::None});
    ui.keyPressed(UiKey::DeleteLog,10);
    check(ui.confirming() && !ui.confirmChoice() && ui.snapshot().action.kind==ActionKind::None,"D opens confirmation with Cancel selected, no request");
    ui.keyPressed(UiKey::Enter,11);
    check(!ui.confirming() && ui.snapshot().action.kind==ActionKind::None,"default Enter cancels deletion");
    ui.keyPressed(UiKey::DeleteLog,12);ui.keyPressed(UiKey::Escape,13);
    check(!ui.confirming() && ui.snapshot().action.kind==ActionKind::None,"Esc/Del cancels without deleting");
    ui.keyPressed(UiKey::DeleteLog,14);ui.keyPressed(UiKey::Right,15);ui.keyPressed(UiKey::Enter,16);
    const auto action=ui.snapshot().action;
    check(action.kind==ActionKind::Browse && action.browse_action==BrowseAction::Delete && action.confirmed &&
          action.browse_index==1 && action.browse_revision==7,"only explicit Delete confirmation creates a request for the shown row/revision");
    data.editBrowse().loading=data.editBrowse().deleting=true;
    ui.updateContent({DisplayMode::View,1,data,action.action_id,ActionResult::Applied});
    for(auto key:{UiKey::Escape,UiKey::DeleteLog,UiKey::Enter,UiKey::OpenGpsLogger,UiKey::OpenSettings,UiKey::OpenLogs})ui.keyPressed(key,20);
    check(ui.snapshot().action.kind==ActionKind::None,"accepted deletion blocks navigation and duplicate D");
    ui.tick(100000);
    check(ui.snapshot().action.kind==ActionKind::Sleep && ui.data().browse().deleting,
          "the normal inactivity timeout leaves a deletion running");
    data.editBrowse().loading=data.editBrowse().deleting=false;data.editBrowse().active_mask=2;
    GpsUiModel active;active.setScreen({ScreenId::Logs,DisplayMode::View,1,data,0,ActionResult::None});
    active.keyPressed(UiKey::DeleteLog,10);active.keyPressed(UiKey::Right,11);active.keyPressed(UiKey::Enter,12);
    check(!active.confirming() && active.snapshot().action.kind==ActionKind::None,"active row explains protection and cannot confirm Delete");
    data.editBrowse().active_mask=0;
    GpsUiModel changed;changed.setScreen({ScreenId::Logs,DisplayMode::View,1,data,0,ActionResult::None});
    changed.keyPressed(UiKey::DeleteLog,10);++data.editBrowse().revision;
    changed.updateContent({DisplayMode::View,1,data,0,ActionResult::None});
    check(!changed.confirming() && changed.snapshot().action.kind==ActionKind::None,"refreshed list invalidates the shown delete target");
    data.editBrowse().count=0;GpsUiModel empty;empty.setScreen({ScreenId::Logs,DisplayMode::View,1,data,0,ActionResult::None});
    empty.keyPressed(UiKey::DeleteLog,10);check(!empty.confirming(),"empty list offers no delete target");
}
}
void testLogReader() {
    const std::string oversized_directory(config::TemporaryPathBytes,'x');
    test_storage::LogReader oversized(oversized_directory);LogReadRequest oversized_request{};
    oversized_request.kind=LogReadKind::List;
    check(oversized.begin(oversized_request) && oversized.done() && oversized.result().error==LogReadError::Range,
          "oversized log directory fails as a bounded request");
    char root[]="/tmp/geoputer-reader-XXXXXX";check(mkdtemp(root)!=nullptr,"temporary read fixtures");
    try {fileTransferProtocolTests();bleArchiveTests(std::string(root)+"/ble");bleRecordTests(std::string(root)+"/ble-records");statisticsUiTests();statisticsTests(std::string(root)+"/statistics");listTests(std::string(root)+"/pages"); sizeOnlyTests(std::string(root)+"/pages"+"-size-only");readTests(std::string(root)+"/read");activeTests(std::string(root)+"/active");deleteTests(std::string(root)+"/delete");uiTests();deleteUiTests();}
    catch(...) {std::filesystem::remove_all(root);throw;}
    std::filesystem::remove_all(root);
}
