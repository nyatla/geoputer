#include "BleGeo.h"
#include <climits>
#include "../../task/storage/galuchat/DiskIndexedMapReader.h"
#include "../../task/storage/galuchat/DiskIndexedWordBookReader.h"

namespace geoputer {
namespace {
static_assert(config::DatasetLineBytes + config::MaxDatasetLanguages * config::DatasetLanguageBytes
              <= sizeof(BleGeoReply::text),"dataset title and all Wordbook IDs must fit");
uint32_t revisionOf(const DatasetMapIndex& map) {
    uint32_t hash = 2166136261u;
    for (size_t i = index_format::Header::MapBytes; i < index_format::Header::IndexedChunkMinBytes; ++i)
        hash = (hash ^ map.header[i]) * 16777619u;
    return hash ? hash : 1;
}
}

void BleGeo::configure(const DatasetId& id, std::string_view language) {
    selected_.id = id;
    selected_.setLanguage(language);
    selected_.info.state = id.empty() ? PlaceState::Unselected : PlaceState::Waiting;
}

bool BleGeo::prepare(BorrowedReadBuffer& work,uint8_t drive,StorageObserver& observer,UiLanguage language,
                     BleGeoReply* details) {
    selected_.info.state = PlaceState::Waiting;
    // INI parsing, index validation and Wordbook decoding have disjoint stack frames.
    if (!readSelection(observer,language,details)) return false;
    validateSelection(work,drive,observer);
    selected_.info.state = PlaceState::Ready;
    return true;
}

void BleGeo::validateSelection(BorrowedReadBuffer& work,uint8_t drive,StorageObserver& observer) {
    DatasetIndex index(drive,&observer);
    selected_.map_index = index.loadMap(selected_.file(DatasetFile::Index,root_).resolve().view(),
        selected_.file(DatasetFile::Map,root_).resolve().view(),nullptr,nullptr,
        &selected_.book_index,selected_.language,&work,&file_);
    index.checkWordBook(selected_.book_index,selected_.file(DatasetFile::Wordbook,root_).resolve().view(),nullptr,&work,&file_);
}

bool BleGeo::readSelection(StorageObserver& observer,UiLanguage language,BleGeoReply* details) {
    DatasetMetadata metadata;
    DatasetLanguages languages;
    DatasetMetadataText text;
    if (details) text = {details->text,config::DatasetLineBytes};
    const auto directory = datasetDirectory(selected_.id.view(),root_);
    readDatasetMetadataInto(directory.view(),language,selected_.language,metadata,&observer,text,details ? &languages : nullptr);
    if (metadata.error != DatasetError::None) return false;
    selected_.setLanguage(metadata.language);
    selected_.setNames(metadata.map,metadata.wordbook);
    selected_.display = metadata.display;
    if (details) {
        auto* next = details->text + std::strlen(details->text)+1;
        for (unsigned i=0; i<languages.count; ++i) {
            const auto bytes = std::strlen(languages.ids[i].data())+1;
            std::memcpy(next,languages.ids[i].data(),bytes);
            next += bytes;
        }
        details->count = languages.count;
    }
    return true;
}

void BleGeo::read(BleGeoReply& out,const BleLogBrowseRequest& request,uint8_t drive,StorageObserver& observer) {
    using Error = BleGeoReply::Error;
    const bool details = request.kind == BleLogBrowseKind::GeoDataset;
    const bool by_region = request.kind == BleLogBrowseKind::GeoRegion;
    out.error = Error::Unavailable;
    out.code = 0;
    out.count = 0;
    if (selected_.id.empty() || drive == 0xff) return;
    try {
        BorrowedReadBuffer work(bytes_.data(),bytes_.size());
        if ((!selected_.ready() || details) &&
            !prepare(work,drive,observer,request.title_language,details ? &out : nullptr)) return;
        out.dataset = selected_.id;
        out.revision = revisionOf(selected_.map_index);
        std::memcpy(out.language,selected_.language,sizeof(out.language));
        if (by_region && request.region.dataset &&
            (request.region.dataset != out.dataset || request.region.revision != out.revision)) {
            out.error = Error::Stale;
            return;
        }
        if (!details) {
            out.code = by_region ? request.region.code : readCode(request.latitude,request.longitude,drive,observer,work);
            if (out.code && !readNames(out,drive,observer,work)) {
                out.error = by_region ? Error::NotFound : Error::Unavailable;
                if (!by_region) selected_.info.state = PlaceState::Waiting;
                return;
            }
        }
        out.error = Error::None;
    } catch (const std::length_error&) {
        out.error = BleGeoReply::Error::TooLarge;
    } catch (const std::exception&) {
        selected_.info.state = PlaceState::Waiting;
    }
}

uint32_t BleGeo::readCode(int32_t latitude,int32_t longitude,uint8_t drive,
                          StorageObserver& observer,BorrowedReadBuffer& work) {
    const FileReadSource index_source(selected_.file(DatasetFile::Index,root_),&observer,nullptr,
        {config::IndexReadBufferBytes,0},drive,&file_);
    const FileReadSource map_source(selected_.file(DatasetFile::Map,root_),&observer,nullptr,
        {config::MapRectReadBufferBytes,config::FileReadThroughSkipBytes},drive,&file_);
    const DiskIndexedMapReader map(selected_.map_index,map_source,index_source);
    const auto x = galuchat::detail::roundedInt(longitude * 1e-7 * map.unitInvX(),"longitude");
    const auto y = galuchat::detail::roundedInt(latitude * 1e-7 * map.unitInvY(),"latitude");
    uint32_t code = 0;
    map.readRect({x,y,1,1},&code,&work);
    return code;
}

bool BleGeo::readNames(BleGeoReply& out,uint8_t drive,StorageObserver& observer,BorrowedReadBuffer& work) {
    const FileReadSource index_source(selected_.file(DatasetFile::Index,root_),&observer,nullptr,
        {config::IndexReadBufferBytes,0},drive,&file_);
    const FileReadSource book_source(selected_.file(DatasetFile::Wordbook,root_),&observer,nullptr,
        {config::WordBookReadBufferBytes,config::FileReadThroughSkipBytes},drive,&file_);
    const DiskIndexedWordBookReader reader(selected_.book_index,book_source,index_source);
    if (out.code > reader.recordCount()) return false;
    WordBookWorkspace scratch;
    out.count = reader.readNames(out.code,out.text,sizeof(out.text),scratch,&work);
    formatIndexedPlaceNames(out.text,out.count,out.lines,selected_.display,
        std::string_view(out.language)=="ja" ? PlaceTextMode::Japanese16 : PlaceTextMode::Ascii8x16);
    return true;
}

void BleGeo::readRect(BleRectBand& out,const BleRectRequest& rect,uint8_t drive,StorageObserver& observer) {
    out.available = false;
    if (selected_.id.empty() || drive == 0xff || !rect.width || rect.width > BleRectMaxSide || rect.y >= rect.height) return;
    try {
        BorrowedReadBuffer work(bytes_.data(),bytes_.size());
        if (!selected_.ready() && !prepare(work,drive,observer,UiLanguage::Japanese)) return;
        const FileReadSource index(selected_.file(DatasetFile::Index,root_),&observer,nullptr,
            {config::IndexReadBufferBytes,0},drive,&file_);
        const FileReadSource source(selected_.file(DatasetFile::Map,root_),&observer,nullptr,
            {config::MapRectReadBufferBytes,config::FileReadThroughSkipBytes},drive,&file_);
        const DiskIndexedMapReader map(selected_.map_index,source,index);
        const int inv_x = map.unitInvX(), inv_y = map.unitInvY();
        const double scale = 1e7;
        const int64_t west = std::llround(double(rect.longitude)*inv_x/scale) - rect.width/2;
        const int64_t north = std::llround(double(rect.latitude)*inv_y/scale) + rect.height/2;
        out.longitude_e9 = std::llround(double(west)*1e9/inv_x);
        out.latitude_e9 = std::llround(double(north)*1e9/inv_y);
        out.east_e9 = std::llround(1e9/inv_x);
        out.south_e9 = std::llround(1e9/inv_y);
        out.width = rect.width;
        out.height = std::min<unsigned>(out.cells.size()/rect.width,rect.height-rect.y);
        const int64_t left = west, top = north-rect.y;
        const int64_t bottom = top-out.height+1;
        const int64_t min_x = std::max<int64_t>({left,-180LL*inv_x,INT_MIN});
        const int64_t min_y = std::max<int64_t>({bottom,-90LL*inv_y,INT_MIN});
        const int64_t max_x = std::min<int64_t>({left+out.width,180LL*inv_x+1,INT_MAX});
        const int64_t max_y = std::min<int64_t>({top+1,90LL*inv_y+1,INT_MAX});
        const unsigned cells = out.width*out.height;
        if (min_x < max_x && min_y < max_y) {
            const unsigned w = max_x-min_x, h = max_y-min_y;
            map.readRect({int(min_x),int(min_y),int(w),int(h)},out.cells.data(),&work);
            // Reader rows run south to north. Expand clipped rows in place, then reverse them.
            const unsigned dx=min_x-left, dy=min_y-bottom;
            for (unsigned row=h; row>0; --row) {
                auto* dest = out.cells.data()+(row-1+dy)*out.width;
                std::memmove(dest+dx,out.cells.data()+(row-1)*w,w*sizeof(uint32_t));
                std::fill_n(dest,dx,0);
                std::fill_n(dest+dx+w,out.width-dx-w,0);
            }
            std::fill_n(out.cells.data(),dy*out.width,0);
            std::fill(out.cells.data()+(dy+h)*out.width,out.cells.data()+cells,0);
            for (unsigned y=0; y<out.height/2; ++y) {
                auto* row = out.cells.data()+y*out.width;
                std::swap_ranges(row,row+out.width,out.cells.data()+(out.height-y-1)*out.width);
            }
        } else std::fill_n(out.cells.data(),cells,0);
        out.dataset = selected_.id;
        out.rev = revisionOf(selected_.map_index);
        out.available = true;
    } catch(const std::exception&) {
        selected_.info.state = PlaceState::Waiting;
    }
}

LogReadError BleGeo::locateBlock(BleBlockInfo& out,uint32_t& offset,uint32_t& bytes,int32_t latitude,
                                int32_t longitude,uint8_t drive,StorageObserver& observer) {
    bytes = 0;
    if (selected_.id.empty() || drive == 0xff) return LogReadError::NoCard;
    try {
        BorrowedReadBuffer work(bytes_.data(),bytes_.size());
        if (!selected_.ready() && !prepare(work,drive,observer,UiLanguage::Japanese)) return LogReadError::Io;
        const FileReadSource index(selected_.file(DatasetFile::Index,root_),&observer,nullptr,
            {config::IndexReadBufferBytes,0},drive,&file_);
        const FileReadSource source(mapPath(),&observer,nullptr,
            {config::MapRectReadBufferBytes,config::FileReadThroughSkipBytes},drive,&file_);
        const DiskIndexedMapReader map(selected_.map_index,source,index);
        const int inv_x = map.unitInvX(), inv_y = map.unitInvY();
        const auto x = std::llround(double(longitude) * inv_x / 1e7);
        const auto y = std::llround(double(latitude) * inv_y / 1e7);
        out.dataset = selected_.id;
        out.rev = revisionOf(selected_.map_index);
        if (x < INT_MIN || x > INT_MAX || y < INT_MIN || y > INT_MAX) return LogReadError::None;
        DiskIndexedMapReader::Block block;
        const auto status = map.locateBlock(int(x),int(y),block,&work);
        if (status == DiskIndexedMapReader::BlockStatus::Outside) return LogReadError::None;
        if (status == DiskIndexedMapReader::BlockStatus::Ambiguous) return LogReadError::Unsupported;
        out.longitude_e9 = std::llround(double(block.west) * 1e9 / inv_x);
        out.latitude_e9 = std::llround(double(int64_t(block.south) + block.height - 1) * 1e9 / inv_y);
        out.east_e9 = std::llround(1e9 / inv_x);
        out.south_e9 = std::llround(1e9 / inv_y);
        out.width = block.width;
        out.height = block.height;
        out.square_unit = block.square_unit;
        out.chunk_index = block.chunk_index;
        out.block_index = block.block_index;
        offset = block.offset;
        bytes = block.bytes;
        return LogReadError::None;
    } catch (const std::exception&) {
        selected_.info.state = PlaceState::Waiting;
        return LogReadError::Io;
    }
}

} // namespace geoputer
