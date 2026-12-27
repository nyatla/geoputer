#include "GpsStorageTask.h"
#include "galuchat/ReferenceGrid.h"
#include "../../apps/common/ReferenceArguments.h"
#include "../../utils/CdcCommandTransport.h"

namespace geoputer {
namespace {
using Error = CdcFileError;
using Kind = CdcDetail;
static_assert(CdcGridMaxSide * 6 <= CdcFileRange); // One worst-case RLE row must fit.

bool logDetail(Kind kind) {
    return kind == Kind::LogInfo || kind == Kind::LogPoint || kind == Kind::LogRecords;
}

bool placeDetail(Kind kind) {
    return kind == Kind::Lookup || kind == Kind::Batch || kind == Kind::Names;
}

struct MapFiles {
    MapFiles(const SelectedDataset& dataset, StorageObserver* observer, uint8_t drive, ReadFileSlot& slot)
        : index(dataset.file(DatasetFile::Index),observer,nullptr,{config::IndexReadBufferBytes,0},drive,&slot),
          map(dataset.file(DatasetFile::Map),observer,nullptr,
              {config::MapRectReadBufferBytes,config::FileReadThroughSkipBytes},drive,&slot) {}
    FileReadSource index,map;
};

void readGridBand(const DiskIndexedMapReader& map, CdcFileReply& reply) {
    auto& grid = reply.grid;
    const unsigned width = reply.grid_info.width;
    const unsigned rows = std::min<unsigned>(reply.grid_info.height-grid.row,
        sizeof(grid.bytes) / (width * (reply.rle ? 6 : 4)));
    BorrowedReadBuffer scratch(grid.scratch,sizeof(grid.scratch));
    readReferenceRows(map,grid.west,grid.north-grid.row,width,rows,grid.cells.data(),scratch);
    unsigned bytes = 0;
    for (unsigned cell = 0; cell < rows*width;) {
        const auto code = grid.cells[cell++];
        if (reply.rle) {
            const auto start = cell-1;
            while (cell < rows*width && grid.cells[cell] == code) ++cell;
            logPut(grid.bytes+bytes,cell-start,2);
            bytes += 2;
        }
        logPut(grid.bytes+bytes,code,4);
        bytes += 4;
    }
    reply.size = bytes;
    grid.row += rows;
    reply.eof = grid.row == reply.grid_info.height;
}
} // namespace

CdcFileResult GpsStorageTask::readCdcDetail(const CdcDetailRequest& request) {
    if (CdcCommandTransport::connection() != request.session) return {nullptr,Error::Cancelled};
    const bool log = logDetail(request.kind);
    const auto& selected = gpsState().selected_dataset_;
    if (state_.card_state != CardState::Mounted || (!log && !selected.ready()))
        return {nullptr,log ? Error::NoCard : Error::DatasetUnavailable};
    auto* slot = request.kind == Kind::LogRecords || request.kind == Kind::Block
        ? &work().files().primary() : work().files().tryAvailable();
    if (!initialized_ || has_read_ || !slot || slot->inUse()) return {nullptr,Error::Busy};
    auto& screens = gpsState().screen_resources_;
    auto& memory = gpsState().code_images_.map;
    auto* reply = screens.beginFile(memory,false);
    if (!reply) return {nullptr,Error::Busy};
    reply->detail = request.kind;
    SdAccessScope access(this);
    const auto error = log ? readCdcLog(request,*reply,*slot) : beginCdcMap(request,*reply,*slot);
    if (error == Error::None) return {reply,error};

    cdc_reader_.reset();
    screens.endFile(memory);
    return {nullptr,error};
}

CdcFileError GpsStorageTask::readCdcLog(const CdcDetailRequest& request, CdcFileReply& out, ReadFileSlot& slot) {
    const auto path = managedPath(request.input);
    if (path.folder != ManagedFolder::Logs || path.directory())
        return Error::Invalid;
    if (fatNameEqual(path.name,gpsState().log_.writer().retainedName())) return Error::Active;
    const TemporaryPath file_path({"/sd",request.input});
    FILINFO info{};
    const auto status = f_stat(fatFsPath(drive_,file_path.view()).c_str(),&info);
    if (status != FR_OK) return nativeCdcError(status);
    if ((info.fattrib & AM_DIR) || !validLogName(info.fname)) return Error::Invalid;
    if (fatNameEqual(info.fname,gpsState().log_.writer().retainedName())) return Error::Active;
    const auto version = logFileVersion(info.fsize,(uint32_t(info.fdate) << 16) | info.ftime);
    if (version != request.version) return Error::Stale;
    if (info.fsize < LogHeaderBytes) return Error::Io;

    auto& file = cdc_reader_.emplace(drive_,&slot);
    const auto opened = file.openNativeRead(file_path.view());
    if (opened != FR_OK) return nativeCdcError(opened);
    uint64_t size;
    if (!file.size(size)) return Error::Io;
    if (size != info.fsize) return Error::Stale;
    auto* bytes = out.data.bytes;
    if (!file.read(bytes,LogHeaderBytes) || !validLogHeader(bytes)) return Error::Io;
    const uint32_t records = (info.fsize-LogHeaderBytes)/LogRecordBytes;
    if (request.kind == Kind::LogInfo) {
        out.log_info = {logGet(bytes+24,8),records,static_cast<uint16_t>(logGet(bytes+8,2))};
    } else {
        const bool point = request.kind == Kind::LogPoint;
        if (request.index > records || (point && request.index == records)) return Error::Range;
        if (request.index && !file.seek(LogHeaderBytes+uint64_t(request.index)*LogRecordBytes))
            return Error::Io;
        if (point) {
            GpsFix fix;
            if (!file.read(bytes,LogRecordBytes) || !decodeLogRecord(bytes,fix)) return Error::Io;
        } else {
            const auto count = std::min(records-request.index,request.count);
            out.total = count * LogRecordBytes;
            out.eof = request.index+count == records;
            if (count) return startCdcChunks(out);
        }
    }
    const bool closed = file.close();
    cdc_reader_.reset();
    return closed ? Error::None : Error::Io;
}

CdcFileError GpsStorageTask::beginCdcMap(const CdcDetailRequest& request, CdcFileReply& out, ReadFileSlot& slot) {
    const auto& dataset = gpsState().selected_dataset_;
    if (request.revision &&
        (dataset.id.view() != request.dataset || dataset.info.protocol_revision != request.revision))
        return Error::Stale;
    new (&out.grid_info) CdcGridInfo{};
    auto& info = out.grid_info;
    info.dataset = dataset.id;
    info.revision = dataset.info.protocol_revision;
    if (placeDetail(request.kind)) {
        if (request.kind != Kind::Lookup && (!request.count || request.count > CdcLookupLimit))
            return Error::Invalid;
        auto& places = *new (&out.places) CdcPlaces;
        places.index = 0;
        places.count = request.kind == Kind::Lookup ? 1 : request.count;
        std::memcpy(places.language,dataset.language,sizeof(places.language));
        auto input = request.input;
        for (unsigned i = 0; i < places.count; ++i) {
            auto& item = places.items[i];
            if (request.kind == Kind::Lookup) item = {request.latitude,request.longitude,0};
            else if (request.kind == Kind::Names) {
                if (!reference::nextRegion(input,item.code)) return Error::Invalid;
            } else if (!reference::nextPoint(input,item.latitude,item.longitude)) return Error::Invalid;
        }
        return nextCdcMap(out,slot);
    }

    const MapFiles files(dataset,this,drive_,slot);
    const DiskIndexedMapReader map(dataset.map_index,files.map,files.index);
    const int inv_x = map.unitInvX(), inv_y = map.unitInvY();
    const auto x = referenceCell(request.longitude,inv_x), y = referenceCell(request.latitude,inv_y);
    info.east = referenceDegrees(1,inv_x);
    info.south = referenceDegrees(1,inv_y);
    try {
        if (request.kind == Kind::Grid) {
            if (!request.width || !request.height || request.width > CdcGridMaxSide || request.height > CdcGridMaxSide)
                return Error::Invalid;
            auto& grid = *new (&out.grid) CdcGridData;
            grid.row = 0;
            grid.west = x - request.width/2;
            grid.north = y + request.height/2;
            info.west = referenceDegrees(grid.west,inv_x);
            info.north = referenceDegrees(grid.north,inv_y);
            info.width = request.width;
            info.height = request.height;
            out.rle = request.rle;
            readGridBand(map,out);
            return Error::None;
        }
        if (x < INT_MIN || x > INT_MAX || y < INT_MIN || y > INT_MAX) return Error::None;
        BorrowedReadBuffer scratch(out.data.bytes,CdcFileBufferBytes);
        DiskIndexedMapReader::Block block;
        const auto status = map.locateBlock(int(x),int(y),block,&scratch);
        if (status == DiskIndexedMapReader::BlockStatus::Outside) return Error::None;
        if (status == DiskIndexedMapReader::BlockStatus::Ambiguous) return Error::Unsupported;
        info.west = referenceDegrees(block.west,inv_x);
        info.north = referenceDegrees(int64_t(block.south)+block.height-1,inv_y);
        info.width = block.width;
        info.height = block.height;
        info.chunk = block.chunk_index;
        info.number = block.block_index;
        info.square = block.square_unit;
        out.total = block.bytes;
        const auto error = beginCdcRange(dataset.file(DatasetFile::Map),block.offset,out,slot);
        return error == Error::None ? error : Error::DatasetUnavailable;
    } catch (const std::exception&) {
        return Error::DatasetUnavailable;
    }
}

CdcFileError GpsStorageTask::nextCdcMap(CdcFileReply& out, ReadFileSlot& slot) {
    const auto& dataset = gpsState().selected_dataset_;
    if (state_.card_state != CardState::Mounted || !dataset.ready()) return Error::DatasetUnavailable;
    if (out.grid_info.dataset != dataset.id || out.grid_info.revision != dataset.info.protocol_revision ||
        (placeDetail(out.detail) && std::string_view(out.places.language) != dataset.language))
        return Error::Stale;
    SdAccessScope access(this);
    try {
        const MapFiles sources(dataset,this,drive_,slot);
        const DiskIndexedMapReader map(dataset.map_index,sources.map,sources.index);
        if (out.detail == Kind::Grid) {
            readGridBand(map,out);
            return Error::None;
        }
        auto& places = out.places;
        const auto& item = places.items[places.index];
        auto& place = places.place;
        place.code = 0;
        place.depth = 0;
        place.missing = false;
        BorrowedReadBuffer scratch(places.scratch,sizeof(places.scratch));
        if (out.detail == Kind::Names) place.code = item.code;
        else {
            const auto x = referenceCell(item.longitude,map.unitInvX()), y = referenceCell(item.latitude,map.unitInvY());
            if (x >= INT_MIN && x <= INT_MAX && y >= INT_MIN && y <= INT_MAX)
                map.readRect({int(x),int(y),1,1},&place.code,&scratch);
        }
        if (!place.code) return Error::None;
        const FileReadSource book(dataset.file(DatasetFile::Wordbook),this,nullptr,
            {config::WordBookReadBufferBytes,config::FileReadThroughSkipBytes},drive_,&slot);
        const DiskIndexedWordBookReader words(dataset.book_index,book,sources.index);
        if (place.code > words.recordCount()) {
            if (out.detail != Kind::Names) return Error::DatasetUnavailable;
            place.missing = true;
            return Error::None;
        }
        const auto names = words.readNames(place.code,place.text,sizeof(place.text),places.names,&scratch);
        if (!names) return Error::SizeLimit;
        place.depth = names.depth;
        formatIndexedPlaceNames(names,place.lines,dataset.display,dataset.info.place_text_mode);
        return Error::None;
    } catch (const std::exception&) {
        return Error::DatasetUnavailable;
    }
}

} // namespace geoputer
