#include "UiCommands.h"
#include "KeyBindings.h"
#include "UiFrameBuffer.h"
#include "../../apps/common/CommandProtocol.h"
#include "../../apps/common/ReferenceJson.h"
#include "../../apps/common/ReferenceArguments.h"
#include "../../apps/ble/NusRequestParser.h"
#include "../storage/dataset/DatasetTypes.h"
#include "../storage/StoragePath.h"
#include "../../Settings.h"
#include <algorithm>
#include <charconv>
#include <cstring>
#include <new>

namespace geoputer {
namespace {
constexpr unsigned FrameWidth = 240, FrameHeight = 135;
constexpr unsigned FrameBytes = FrameWidth * FrameHeight * config::UiColorDepth / 8;
constexpr uint16_t BleFrameChunkBytes = 256;
constexpr uint8_t CdcLiveTopics = GpsTopic | SystemTopic | LoggerTopic;
constexpr uint32_t FileTxStallMs = 30000, FileRxStallMs = 15000;
static_assert(FrameBytes <= UINT16_MAX);

std::string_view stringToken(std::string_view token) {
    return token.size() >= 2 && token.front() == '"' ? token.substr(1,token.size()-2) : std::string_view{};
}

bool numberToken(std::string_view token, uint32_t& value) {
    if (token.empty()) return false;
    const auto end = token.data()+token.size();
    const auto parsed = std::from_chars(token.data(),end,value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

bool readFileRequest(bool listing, const ble::NusRequestParser::Request::Parameters& params,
                     CdcFileRequest& out) {
    const auto& file = params.file;
    if (!params.regionEmpty() || !params.geoEmpty() || !params.liveControlEmpty() || params.binary.present ||
        params.other || !file.mutationEmpty() || !file.count.empty() || !file.version.empty() || !file.limit.empty()) return false;
    out.list = listing;
    out.index = CdcFileNoIndex;
    if (listing) {
        if (!file.id.empty() || !file.index.empty() || !file.offset.empty() || !file.length.empty()) return false;
        out.path = stringToken(file.directory);
        if (!file.cursor.empty() && file.cursor != "null" && !numberToken(file.cursor,out.offset)) return false;
    } else {
        if (!file.cursor.empty() || !numberToken(file.offset,out.offset) || !numberToken(file.length,out.length) ||
            !out.length) return false;
        if (file.index.empty()) {
            if (!file.directory.empty()) return false;
            out.path = stringToken(file.id);
        } else {
            if (!file.id.empty() || !numberToken(file.index,out.index) || out.index == CdcFileNoIndex) return false;
            out.path = stringToken(file.directory);
        }
    }
    if (out.path.empty() || (out.path.size() > 1 && out.path.back() == '/')) return false;
    const auto path = managedPath(out.path);
    return path.folder != ManagedFolder::Invalid && path.directory() == (listing || out.index != CdcFileNoIndex);
}

const char* fileErrorName(CdcFileError error) {
    switch (error) {
        case CdcFileError::Busy: return "busy";
        case CdcFileError::NoCard: return "no_card";
        case CdcFileError::Invalid: return "invalid_path";
        case CdcFileError::NotFound: return "not_found";
        case CdcFileError::Active: return "active_file";
        case CdcFileError::Range: return "invalid_range";
        case CdcFileError::Cancelled: return "cancelled";
        case CdcFileError::DatasetUnavailable: return "dataset_unavailable";
        case CdcFileError::Stale: return "stale_state";
        case CdcFileError::Unsupported: return "unsupported";
        case CdcFileError::Limit: return "limit_exceeded";
        case CdcFileError::SizeLimit: return "size_limit";
        case CdcFileError::ReadOnly: return "read_only";
        default: return "io_error";
    }
}

CdcDetail detailMethod(std::string_view method) {
    using Kind = CdcDetail;
    constexpr struct { std::string_view name; Kind kind; } methods[] = {
        {"log.info",Kind::LogInfo}, {"log.point",Kind::LogPoint}, {"log.record",Kind::LogRecords},
        {"geo.lookup",Kind::Lookup}, {"geo.batch",Kind::Batch}, {"geo.names",Kind::Names},
        {"geo.rect",Kind::Grid}, {"geo.block",Kind::Block}
    };
    for (const auto& item : methods) if (item.name == method) return item.kind;
    return Kind::None;
}

CdcFileError readDetailRequest(ble::NusRequestParser::Request::Parameters& params, CdcDetailRequest& out) {
    using Kind = CdcDetail;
    using Error = CdcFileError;
    using namespace reference;
    if (out.kind == Kind::LogInfo || out.kind == Kind::LogPoint || out.kind == Kind::LogRecords) {
        auto file = params.file;
        params.file = {};
        out.input = stringToken(file.id);
        const auto path = managedPath(out.input);
        if (path.folder != ManagedFolder::Logs || path.directory() ||
            !readFileVersion(file.version,out.version)) return Error::Invalid;
        file.id = file.version = {};
        if (out.kind != Kind::LogInfo) {
            if (!readUint32(file.index,out.index)) return Error::Invalid;
            file.index = {};
        }
        if (out.kind == Kind::LogRecords) {
            if (!readUint32(file.count,out.count) || !out.count) return Error::Invalid;
            file.count = {};
        }
        return file.empty() && params.empty() ? Error::None : Error::Invalid;
    }
    if (out.kind == Kind::Batch || out.kind == Kind::Names) {
        const bool by_code = out.kind == Kind::Names;
        auto& array = by_code ? params.codes : params.points;
        if (array.size() < 2 || array.front() != '[' || array.back() != ']') return Error::Invalid;
        out.input = array.substr(1,array.size()-2);
        array = {};
        if (by_code && params.dataset.present) {
            out.dataset = stringToken(params.dataset.id);
            if (!DatasetId::valid(out.dataset) || !readUint32(params.dataset.rev,out.revision) ||
                !out.revision) return Error::Invalid;
            params.dataset = {};
        }
        auto remaining = out.input;
        skipSpace(remaining);
        while (!remaining.empty()) {
            uint32_t code;
            int32_t lat,lon;
            if (by_code ? !nextRegion(remaining,code) : !nextPoint(remaining,lat,lon)) return Error::Invalid;
            if (++out.count > CdcLookupLimit) return Error::Limit;
            skipSpace(remaining);
        }
        return out.count && params.empty() ? Error::None : Error::Invalid;
    }
    if (!coordinate(params.latitude,900000000,out.latitude) ||
        !coordinate(params.longitude,1800000000,out.longitude)) return Error::Invalid;
    params.latitude = params.longitude = {};
    if (out.kind == Kind::Grid) {
        uint32_t width,height;
        if (!readUint32(params.width,width) || !readUint32(params.height,height) ||
            !width || !height) return Error::Invalid;
        if (width > CdcGridMaxSide || height > CdcGridMaxSide) return Error::Limit;
        if (!params.encoding.empty() && params.encoding != "\"rle\"" && params.encoding != "\"raw\"")
            return params.encoding.front() == '"' ? Error::Unsupported : Error::Invalid;
        out.rle = params.encoding != "\"raw\"";
        out.width = width;
        out.height = height;
        params.width = params.height = params.encoding = {};
    }
    return params.empty() ? Error::None : Error::Invalid;
}

void writeGrid(CommandJsonWriter& json, const CdcGridInfo& grid) {
    json.key("grid");
    json.object();
    json.field("north",grid.north);
    json.field("west",grid.west);
    json.field("east",grid.east);
    json.field("south",grid.south);
    json.field("width",grid.width);
    json.field("height",grid.height);
    json.key("dataset");
    writeDatasetRef(json,grid.dataset,grid.revision);
    json.end();
}

void writePlace(CommandJsonWriter& json, const CdcFileReply& reply, bool context) {
    const auto& place = reply.places.place;
    json.key("place");
    json.object();
    json.field("status",place.missing ? "not_found" : place.code ? "ok" : "out_of_coverage");
    json.key("sequence");
    json.null();
    if (context) {
        json.key("dataset");
        writeDatasetRef(json,reply.grid_info.dataset,reply.grid_info.revision);
        json.field("wordbook",reply.places.language);
    }
    json.field("code",place.code);
    json.key("names");
    json.array();
    const char* name = place.text;
    for (unsigned i = 0; i < place.depth; ++i) {
        const std::string_view part(name);
        json.value(part);
        name += part.size()+1;
    }
    json.end();
    if (place.depth) {
        json.key("lines");
        json.array();
        json.value(place.lines[0]);
        json.value(place.lines[1]);
        json.end();
    }
    json.end();
}
}

SerialUiInput decodeUiCommandKey(std::string_view line) {
    if (line == "ctrl-c") return {SerialUiInput::Kind::Screenshot};

    static constexpr struct { std::string_view name; UiKey key; } named[] = {
        {"enter", UiKey::Enter}, {"esc", UiKey::Back}, {"del", UiKey::Back},
        {"back", UiKey::Back}, {"tab", UiKey::Tab}, {"up", UiKey::Up},
        {"down", UiKey::Down}, {"left", UiKey::Left}, {"right", UiKey::Right},
        {"space", UiKey::Other}
    };
    for (const auto& item : named)
        if (line == item.name) return {SerialUiInput::Kind::Key, item.key};
    if (line.size() == 1 && line.front() >= ' ' && line.front() <= '~') {
        char value = line.front();
        if (value >= 'A' && value <= 'Z') value += 'a' - 'A';
        auto key = mapPhysicalKey(value, false);
        if (key == UiKey::Escape) key = UiKey::Back;
        return {SerialUiInput::Kind::Key, key};
    }
    return {};
}

void UiCommands::reset() {
    reply_ = Reply::None;
    file_ = nullptr;
    reference_ = nullptr;
    detail_ = CdcDetail::None;
    file_bytes_ = 0;
    upload_ = Upload::None;
    upload_remaining_ = 0;
    json_cursor_ = {};
    length_ = 0;
    id_ = {};
    too_long_ = false;
    offset_ = chunk_pos_ = 0;
    tx_wait_ = TxWait::Ready;
    file_drain_pending_ = UINT16_MAX;
}

void UiCommands::releaseOutput() {
    owns_output_ = false;
    output_.release();
}

SerialUiInput UiCommands::beginReference(CdcReference kind, uint8_t topics) {
    SerialUiInput input{SerialUiInput::Kind::Reference};
    input.reference = reference_request_ = {kind,topics};
    reply_ = Reply::ReferencePending;
    return input;
}

SerialUiInput UiCommands::readJson(std::string_view line) {
    using Parser = ble::NusRequestParser;
    Parser::Request request{};
    std::string_view dataset_wordbook;
    switch (Parser::parseJson(line, request, &dataset_wordbook)) {
        case Parser::Result::Ready: break;
        case Parser::Result::InvalidParams:
            id_ = request.id; reply_ = Reply::InvalidParams; return {};
        case Parser::Result::InvalidRequest:
            reply_ = Reply::InvalidRequest; return {};
        default:
            reply_ = Reply::ParseError; return {};
    }
    id_ = request.id;
    if (request.method == "sys.info") {
        reply_ = request.parameters.empty() ? Reply::InfoJson : Reply::InvalidParams;
        return {};
    }
    if (mode_ == BootMode::GpsLogger) {
        if (request.method == "cfg.get" || request.method == "log.get" || request.method == "geo.dataset") {
            if (!request.parameters.empty()) {
                reply_ = Reply::InvalidParams;
                return {};
            }
            if (request.method == "cfg.get") return beginReference(CdcReference::Config);
            if (request.method == "geo.dataset") return beginReference(CdcReference::Dataset);
            return beginReference(CdcReference::Live,LoggerTopic);
        }
        if (request.method == "live.get") {
            const auto token = request.parameters.topics;
            request.parameters.topics = {};
            const auto topics = token.empty() ? CdcLiveTopics : readReferenceTopics(token);
            if (!request.parameters.empty() || !topics || (topics & ~CdcLiveTopics)) {
                reply_ = Reply::InvalidParams;
                return {};
            }
            return beginReference(CdcReference::Live,topics);
        }
        if (const auto kind = detailMethod(request.method); kind != CdcDetail::None) {
            SerialUiInput input{SerialUiInput::Kind::Detail};
            auto& work = *new (&input.detail) CdcDetailRequest{};
            work.kind = kind;
            work.session = session_;
            const auto error = readDetailRequest(request.parameters,work);
            if (error != CdcFileError::None) {
                file_error_ = error;
                reply_ = error == CdcFileError::Invalid ? Reply::InvalidParams : Reply::ReferenceError;
                return {};
            }
            detail_ = kind;
            reply_ = Reply::FilePending;
            return input;
        }
    }
    if (mode_ == BootMode::GpsLogger && (request.method == "fs.list" || request.method == "fs.read")) {
        SerialUiInput input{SerialUiInput::Kind::File};
        new (&input.file) CdcFileRequest{};
        if (!readFileRequest(request.method == "fs.list",request.parameters,input.file)) {
            reply_ = Reply::InvalidParams;
            return {};
        }
        input.file.session = session_;
        list_file_ = input.file.list;
        reply_ = Reply::FilePending;
        return input;
    }
    if (mode_ == BootMode::GpsLogger && request.method == "fs.cancel") {
        reply_ = request.parameters.empty() ? Reply::MutationDone : Reply::InvalidParams;
        return {};
    }
    if (mode_ == BootMode::GpsLogger &&
        (request.method == "fs.mkdir" || request.method == "fs.remove" || request.method == "fs.move")) {
        auto& params = request.parameters;
        auto path = stringToken(params.file.path);
        auto target = stringToken(params.file.to);
        const bool move = request.method == "fs.move";
        if (path.size() > 1 && path.back() == '/') path.remove_suffix(1);
        if (target.size() > 1 && target.back() == '/') target.remove_suffix(1);
        params.file.path = {};
        if (move) params.file.to = {};
        if (!params.empty() || path.empty() || path.size() >= ManagedPathBytes ||
            (move && (target.empty() || target.size() >= ManagedPathBytes))) {
            reply_ = Reply::InvalidParams;
            return {};
        }
        const auto change = move ? DatasetFileChange::Move :
            request.method == "fs.mkdir" ? DatasetFileChange::Mkdir : DatasetFileChange::Remove;
        SerialUiInput input{SerialUiInput::Kind::Mutation};
        new (&input.mutation) CdcFileMutation{path,target,session_,change};
        reply_ = Reply::MutationPending;
        return input;
    }
    if (mode_ == BootMode::GpsLogger && request.method == "fs.write") {
        const auto& params = request.parameters;
        const auto& file = params.file;
        const auto path = stringToken(file.path);
        const auto& binary = params.binary;
        const auto format = stringToken(binary.format);
        uint32_t total = 0, offset = 0;
        if (params.other || !params.regionEmpty() || !params.geoEmpty() || !params.liveControlEmpty() ||
            !file.directory.empty() || !file.cursor.empty() || !file.limit.empty() || !file.id.empty() ||
            !file.version.empty() || !file.index.empty() || !file.length.empty() || !file.count.empty() ||
            !file.to.empty() || path.empty() || path.back() == '/' ||
            (!file.offset.empty() && (!numberToken(file.offset,offset) || offset)) ||
            !numberToken(file.total,total) || total > config::WifiUploadMaxBytes ||
            !binary.present || binary.other || stringToken(binary.mode) != "single" ||
            (!binary.format.empty() && format != "chunk_u16le;file" && format != CdcUploadCancelFormat)) {
            reply_ = Reply::InvalidParams;
            return {};
        }
        SerialUiInput input{SerialUiInput::Kind::UploadBegin};
        new (&input.upload) CdcUploadRequest{path,total,session_};
        upload_ = format == CdcUploadCancelFormat ? Upload::Cancellable : Upload::Plain;
        upload_total_ = total;
        reply_ = Reply::UploadPending;
        return input;
    }
    if (mode_ != BootMode::GpsLogger || request.method != "dataset.apply") {
        reply_ = Reply::Unknown;
        return {};
    }
    const auto& params = request.parameters;
    const auto name = stringToken(params.dataset.id);
    const auto wordbook = stringToken(dataset_wordbook);
    if (!params.dataset.present || !params.dataset.rev.empty() || !params.codes.empty() ||
        !params.file.empty() || !params.geoEmpty() || !params.liveControlEmpty() || params.binary.present ||
        params.other || !DatasetId::valid(name) || !validDatasetLanguage(wordbook)) {
        reply_ = Reply::InvalidParams;
        return {};
    }
    SerialUiInput input{SerialUiInput::Kind::DatasetApply};
    input.dataset.id.assign(name);
    input.dataset.wordbook = wordbook;
    reply_ = Reply::DatasetPending;
    return input;
}

void UiCommands::completeReference(const CdcReferenceSnapshot& snapshot, uint32_t now) {
    if (reply_ != Reply::ReferencePending) return;
    reference_ = &snapshot;
    started_ = now;
    reply_ = reference_request_.kind == CdcReference::Config ? Reply::ReferenceConfig : Reply::ReferenceState;
}

void UiCommands::completeDatasetReference(CdcFileResult result, uint32_t now) {
    if (reply_ != Reply::ReferencePending) return;
    file_ = result.data;
    file_error_ = result.error;
    list_file_ = true; // Dataset metadata is another text reply using the CDC loan.
    started_ = now;
    reply_ = file_ ? Reply::ReferenceDataset : Reply::ReferenceError;
}

void UiCommands::completeDataset(DatasetError error, uint32_t now) {
    if (reply_ != Reply::DatasetPending) return;
    dataset_error_ = error;
    reply_ = Reply::DatasetDone;
    started_ = now;
}

void UiCommands::completeFile(CdcFileResult result, uint32_t now) {
    if (reply_ != Reply::FilePending) return;
    file_ = result.data;
    file_end_ = file_ ? file_->size : 0;
    file_error_ = result.error;
    if (detail_ == CdcDetail::None) {
        reply_ = !file_ ? Reply::FileError : list_file_ ? Reply::FileList :
            file_->size ? Reply::FileHeader : Reply::FileDone;
    } else {
        list_file_ = false;
        if (!file_) reply_ = Reply::ReferenceError;
        else if (detail_ == CdcDetail::Batch || detail_ == CdcDetail::Names) reply_ = Reply::PlaceItem;
        else if (detail_ == CdcDetail::LogInfo || detail_ == CdcDetail::LogPoint || detail_ == CdcDetail::Lookup) {
            list_file_ = true;
            reply_ = detail_ == CdcDetail::LogInfo ? Reply::LogInfo :
                detail_ == CdcDetail::LogPoint ? Reply::LogPoint : Reply::Place;
        } else reply_ = file_->size ? Reply::FileHeader : Reply::FileDone;
    }
    started_ = now;
}

void UiCommands::completeUploadBegin(CdcFileResult result, uint32_t now) {
    if (reply_ != Reply::UploadPending) return;
    file_ = result.data;
    file_error_ = result.error;
    started_ = now;
    reply_ = file_ ? Reply::UploadReady : Reply::FileError;
}

void UiCommands::completeUploadWrite(CdcFileError error, bool final, uint32_t now) {
    if (!receivingFile()) return;
    if (file_error_ == CdcFileError::None) file_error_ = error;
    started_ = now;
    offset_ = 0;
    reply_ = Reply::UploadData;
    if (final) {
        file_ = nullptr;
        reply_ = file_error_ == CdcFileError::None ? Reply::UploadDone : Reply::FileError;
        output_.start(now);
    }
}

void UiCommands::completeUploadCancel(CdcFileError error, uint32_t now) {
    if (!receivingFile()) return;
    file_ = nullptr;
    file_error_ = error == CdcFileError::None ? CdcFileError::Cancelled : error;
    reply_ = Reply::ReferenceError;
    started_ = now;
    output_.start(now);
}

void UiCommands::completeMutation(CdcFileError error, uint32_t now) {
    if (reply_ != Reply::MutationPending) return;
    file_error_ = error;
    reply_ = error == CdcFileError::None ? Reply::MutationDone : Reply::ReferenceError;
    started_ = now;
}

uint32_t UiCommands::fileRxWait(uint32_t now) const {
    const auto elapsed = now - started_;
    return elapsed < FileRxStallMs ? FileRxStallMs - elapsed : 0;
}

SerialUiInput UiCommands::receiveUpload(CommandTransport& transport, uint32_t now) {
    if (!transport.isSessionCurrent(session_) || !fileRxWait(now)) {
        output_.abort(transport,session_);
        releaseOutput();
        reset();
        return {};
    }

    // Storage owns at most one page. Keep the next page or terminator
    // until the previous completion arrives, including any write error.
    const auto second = ((file_bytes_ - offset_) / CdcFileRange) % 2 != 0;
    // When a write fails, consume the framed stream safely through its terminator.
    // Normal payload goes straight into the borrowed buffer, in SD-sized batches.
    uint8_t discard[32];
    for (size_t budget = CdcFileRange; budget && reply_ == Reply::UploadData;) {
        if (upload_remaining_) {
            const bool accepting = file_error_ == CdcFileError::None;
            auto* target = accepting ? file_->data.bytes + (second ? CdcFileRange : 0) + offset_ : discard;
            const auto room = accepting ? size_t(CdcFileRange - offset_) : sizeof(discard);
            const auto n = transport.read(session_,target,std::min({budget,room,size_t(upload_remaining_)}));
            if (!n) return {};
            started_ = now;
            budget -= n;
            upload_remaining_ -= n;
            if (!accepting) continue;
            file_bytes_ += n;
            offset_ += n;
            if (offset_ < CdcFileRange) continue;
            reply_ = Reply::UploadFull;
            break;
        }
        uint8_t length;
        if (!transport.read(session_,&length,1)) return {};
        started_ = now;
        --budget;
        if (!chunk_pos_) {
            chunk_pos_ = uint16_t(length) + 1;
            continue;
        }
        upload_remaining_ = (chunk_pos_ - 1) | (uint16_t(length) << 8);
        chunk_pos_ = 0;
        if (upload_ == Upload::Cancellable && upload_remaining_ == CdcUploadCancelMarker) {
            reply_ = Reply::UploadCancel;
            break;
        }
        if (!upload_remaining_) {
            reply_ = Reply::UploadEnd;
            break;
        }
        if (upload_remaining_ > upload_total_ - file_bytes_) file_error_ = CdcFileError::Range;
    }
    if (reply_ == Reply::UploadData || file_refill_pending_) return {};
    if (reply_ == Reply::UploadCancel) return {SerialUiInput::Kind::UploadCancel};
    const bool final = reply_ == Reply::UploadEnd;
    if (file_error_ != CdcFileError::None || (final && file_bytes_ != upload_total_)) {
        completeUploadWrite(CdcFileError::Range,final,now);
        return {};
    }
    SerialUiInput input{SerialUiInput::Kind::UploadWrite};
    new (&input.upload_piece) CdcUploadPiece{session_,offset_,final,second,0};
    return input;
}

bool UiCommands::needsFileChunk() const {
    if (file_refill_pending_) return false;
    if (reply_ == Reply::DetailNext) return true;
    if (reply_ != Reply::FileData || detail_ == CdcDetail::Grid) return false;
    const auto queued = file_end_ - offset_;
    const auto sent = file_bytes_ + (chunk_pos_ > 2 ? chunk_pos_ - 2 : 0);
    return queued <= CdcFileBufferBytes - CdcFileRange && sent + queued < file_->total;
}

bool UiCommands::canPrepareFileRefill(CommandTransport& transport) const {
    if (!needsFileChunk() || !transport.isSessionCurrent(session_)) return false;
    // A read appended at file_end_ does not touch the outstanding USB source.
    if (reply_ != Reply::DetailNext && CdcFileBufferBytes - file_end_ >= CdcFileRange) return true;
    return !transport.txSourcePending();
}

CdcFileRefill UiCommands::prepareFileRefill(CommandTransport& transport) {
    if (!canPrepareFileRefill(transport)) return {};
    if (reply_ == Reply::DetailNext) return {session_,0};
    if (CdcFileBufferBytes - file_end_ < CdcFileRange) {
        const auto queued = file_end_ - offset_;
        auto* bytes = file_->data.bytes;
        std::memmove(bytes,bytes+offset_,queued);
        offset_ = 0;
        file_end_ = queued;
    }
    return {session_,file_end_};
}

void UiCommands::completeFileChunk(CdcFileChunkResult result) {
    if (!file_refill_pending_) return;
    file_refill_pending_ = false;
    if (receivingFile()) {
        if (file_error_ == CdcFileError::None) file_error_ = result.error;
        return;
    }
    if (reply_ == Reply::DetailNext) {
        if (result.error != CdcFileError::None) {
            file_error_ = result.error;
            reply_ = detail_ == CdcDetail::Grid ? Reply::FileAbort : Reply::ReferenceError;
        } else if (detail_ == CdcDetail::Grid) {
            offset_ = 0;
            reply_ = Reply::FileData;
        } else reply_ = Reply::PlaceItem;
        tx_wait_ = TxWait::Ready;
        return;
    }
    if (reply_ != Reply::FileData) return; // The stream can abort before Storage returns.
    if (result.error != CdcFileError::None) reply_ = Reply::FileAbort;
    else file_end_ += result.size;
    tx_wait_ = TxWait::Ready;
}

uint32_t UiCommands::txTimeRemaining(uint32_t now) const {
    const auto elapsed = now - started_;
    const auto limit = sendingFileRange() ? FileTxStallMs : CdcOutput::StallMs;
    const auto stall = owns_output_ ? output_.stallRemaining(now,limit) : (elapsed < limit ? limit-elapsed : 0);
    if (sendingFileRange()) return stall;
    return std::min(stall,elapsed < FileTxStallMs ? FileTxStallMs-elapsed : 0);
}

uint32_t UiCommands::txWait(uint32_t now, bool tx_ready) const {
    if (tx_wait_ == TxWait::Ready || (tx_wait_ == TxWait::Fifo && tx_ready)) return 0;
    const auto remaining = txTimeRemaining(now);
    return tx_wait_ == TxWait::Retry ? std::min(remaining,1u) : remaining;
}

void UiCommands::waitForTx(CommandTransport& transport) {
    if (!eventDrivenTx()) return;
    const auto pending = transport.pendingTx(session_);
    // A busy driver lock or an empty endpoint can leave us with no future TX event.
    tx_wait_ = pending && pending != UINT16_MAX ? TxWait::Fifo : TxWait::Retry;
}

SerialUiInput UiCommands::poll(CommandTransport& transport, uint32_t now, bool key_enabled) {
    if (receivingFile()) return receiveUpload(transport,now);
    if (eventDrivenTx() && sending()) return {}; // finish() owns the response.
    const bool acquiring = !owns_output_;
    if (acquiring) {
        if (!output_.tryAcquire()) return {};
        owns_output_ = true;
    }
    const auto current = transport.session();
    if (current != session_) {
        reset();
        session_ = current;
    }
    if (!session_ || waitingForStorage()) {
        releaseOutput();
        return {};
    }
    if (acquiring && reply_ != Reply::None) {
        started_ = now;
        output_.start(now);
    }
    if (reply_ != Reply::None) return {};
    for (unsigned read = 0; read < 64; ++read) {
        uint8_t byte;
        if (!transport.read(session_,&byte,1)) break;
        if (byte != '\n') {
            if (length_ < sizeof(line_)) line_[length_++] = static_cast<char>(byte);
            else too_long_ = true;
            continue;
        }
        if (transport.session() != session_) { reset(); releaseOutput(); return {}; }
        std::string_view line(line_,length_);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        too_long_ |= line.size() > MaxLineBytes;
        const auto start = line.find_first_not_of(" \t");
        SerialUiInput input{};
        id_ = {};
        if (start != line.npos) {
            line.remove_prefix(start);
            if (!too_long_ && line == "/sys.info") reply_ = Reply::Info;
            else if (!too_long_ && mode_ == BootMode::GpsLogger && line == "/live.get")
                input = beginReference(CdcReference::Live,CdcLiveTopics);
            else if (!too_long_ && mode_ == BootMode::GpsLogger && line == "/log.get")
                input = beginReference(CdcReference::Live,LoggerTopic);
            else if (!too_long_ && line == "/ss") {
                offset_ = chunk_pos_ = 0;
                reply_ = Reply::FrameHeader;
            }
            else if (!too_long_ && line.substr(0,5) == "/key ") {
                input = decodeUiCommandKey(line.substr(5));
                const bool supported = input.kind != SerialUiInput::Kind::Screenshot || mode_ != BootMode::UsbStorage;
                reply_ = input.kind == SerialUiInput::Kind::None ? Reply::InvalidKey :
                         key_enabled && supported ? Reply::KeyOk : Reply::NotReady;
                if (!supported) input = {};
            } else if (line.front() == '{') {
                if (too_long_) reply_ = Reply::InvalidRequest;
                else input = readJson(line);
            } else reply_ = Reply::Unknown;
        }
        length_ = 0;
        too_long_ = false;
        if (reply_ != Reply::None) {
            if (waitingForStorage()) {
                releaseOutput();
            } else {
                started_ = now;
                output_.start(now);
            }
            return key_enabled || waitingForStorage() ? input : SerialUiInput{};
        }
    }
    releaseOutput();
    return {};
}

void UiCommands::writeJson(CommandJsonWriter& json) const {
    json.object();
    if (reply_ != Reply::FrameHeader) json.field("jsonrpc","2.0");
    json.key("id");
    if (id_.empty()) json.null();
    else json.encoded(id_);
    switch (reply_) {
        case Reply::Info:
        case Reply::InfoJson:
            json.key("result");
            json.object();
            switch (mode_) {
                case BootMode::GpsLogger: writeCommandInfo(json,"gps_logger"); break;
                case BootMode::UsbStorage: writeCommandInfo(json,"usb_storage"); break;
                case BootMode::WifiManagement: writeCommandInfo(json,"wifi_management"); break;
                case BootMode::BleRemote: writeCommandInfo(json,"ble_remote"); break;
            }
            json.key("capabilities");
            json.array();
            json.value("ui_key");
            json.value("ui_capture");
            if (mode_ == BootMode::GpsLogger) {
                json.value("dataset_apply");
                json.value("files_read");
                json.value("files_write");
                if (reply_ == Reply::InfoJson) {
                    json.value("settings_read");
                    json.value("live_get");
                    json.value("logger_read");
                    json.value("geo_dataset");
                    json.value("files_manage");
                    json.value("files_cancel");
                    json.value("log_points");
                    json.value("log_records");
                    json.value("geo_lookup");
                    json.value("geo_names");
                    json.value("geo_rect");
                    json.value("geo_block");
                }
            }
            json.end();
            if (reply_ == Reply::InfoJson) {
                json.key("limits");
                json.object();
                json.field("request",MaxLineBytes);
                if (mode_ == BootMode::GpsLogger) {
                    json.field("entries",CdcFilePageSize);
                    json.field("range",UINT32_MAX);
                    json.field("segment",CdcFileRange);
                    json.field("upload",config::WifiUploadMaxBytes);
                    json.field("lookups",CdcLookupLimit);
                }
                json.end();
            }
            if (reply_ == Reply::InfoJson && mode_ == BootMode::GpsLogger) {
                json.key("topics");
                json.array();
                json.value("gps");
                json.value("system");
                json.value("logger");
                json.end();
                json.key("map");
                json.object();
                json.key("rect");
                json.object();
                json.field("columns",CdcGridMaxSide);
                json.field("rows",CdcGridMaxSide);
                json.field("area",CdcGridMaxSide*CdcGridMaxSide);
                json.key("encodings");
                json.array();
                json.value("raw");
                json.value("rle");
                json.end();
                json.end();
                json.key("block");
                json.object();
                json.field("maximum",UINT32_MAX);
                json.end();
                json.end();
            }
            json.end();
            break;
        case Reply::ReferenceConfig:
            json.key("result");
            json.object();
            writeReferenceConfig(json,reference_->settings);
            json.end();
            break;
        case Reply::ReferenceState:
            json.key("result");
            json.object();
            json.field("revision",reference_->revision);
            json.key("state");
            json.object();
            writeReferenceTopics(json,reference_->live,reference_request_.topics,"gps_logger",
                                 reference_->dataset,reference_->dataset_revision,false);
            json.end();
            json.end();
            break;
        case Reply::ReferenceDataset: {
            const auto& dataset = file_->dataset;
            json.key("result");
            json.object();
            json.field("id",dataset.id.view());
            json.field("rev",dataset.revision);
            json.field("wordbook",dataset.wordbook);
            json.field("title",dataset.title);
            json.key("wordbooks");
            json.array();
            for (unsigned i = 0; i < dataset.available.count; ++i) json.value(dataset.available.ids[i].data());
            json.end();
            json.end();
            break;
        }
        case Reply::ReferenceError: {
            const char* reason = fileErrorName(file_error_);
            if (detail_ == CdcDetail::LogInfo || detail_ == CdcDetail::LogPoint || detail_ == CdcDetail::LogRecords) {
                if (file_error_ == CdcFileError::NoCard) reason = "unavailable";
                else if (file_error_ == CdcFileError::Active) reason = "busy";
                else if (file_error_ == CdcFileError::Invalid || file_error_ == CdcFileError::Range)
                    reason = "invalid_params";
            }
            json.key("error");
            json.object();
            json.field("code",-32010);
            json.field("message",reason);
            json.key("data");
            json.object();
            json.field("reason",reason);
            json.end();
            json.end();
            break;
        }
        case Reply::LogInfo:
            json.key("result");
            json.object();
            json.field("format",file_->log_info.format);
            json.field("records",file_->log_info.records);
            json.numberOrNull("started",file_->log_info.started,file_->log_info.started != UINT64_MAX);
            json.end();
            break;
        case Reply::LogPoint:
            json.key("result");
            writeLogPoint(json,file_->data.bytes);
            break;
        case Reply::Place:
        case Reply::PlaceItem:
            json.key(reply_ == Reply::Place ? "result" : "params");
            json.object();
            if (reply_ == Reply::PlaceItem) json.field("index",file_->places.index);
            writePlace(json,*file_,reply_ == Reply::Place);
            json.end();
            break;
        case Reply::PlacesDone:
            json.key("result");
            json.object();
            json.field("count",file_->places.count);
            json.field("wordbook",file_->places.language);
            json.end();
            break;
        case Reply::DatasetDone:
            if (dataset_error_ != DatasetError::None) {
                json.key("error");
                json.object();
                const bool busy = dataset_error_ == DatasetError::Busy;
                json.field("code",busy ? -32012 : -32013);
                json.field("message",busy ? "Busy" : datasetErrorText(dataset_error_, false));
                json.end();
                break;
            }
            [[fallthrough]];
        case Reply::KeyOk:
        case Reply::FrameDone:
        case Reply::MutationDone:
            json.key("result");
            json.object();
            json.field("ok",true);
            json.end();
            break;
        case Reply::FileList:
            json.key("result");
            json.object();
            json.key("entries");
            json.array();
            for (unsigned i = 0; i < file_->size; ++i) {
                const auto& entry = file_->list.entries[i];
                json.object();
                json.field("name",entry.name);
                json.field("index",entry.index);
                json.field("directory",entry.directory);
                json.field("bytes",entry.size);
                if (file_->log_list) {
                    char version[17];
                    reference::formatFileVersion(entry.version,version);
                    const TemporaryPath path({ManagedLogs,"/",entry.name});
                    json.field("id",path.view());
                    json.field("version",version);
                }
                json.end();
            }
            json.end();
            json.key("cursor");
            if (file_->next == CdcFileNoIndex) json.null();
            else json.value(file_->next);
            json.end();
            break;
        case Reply::FileError:
            json.key("error");
            json.object();
            json.field("code",-32010);
            json.field("message",fileErrorName(file_error_));
            json.end();
            break;
        case Reply::UploadReady:
            json.key("params");
            json.object();
            json.field("ready",true);
            json.end();
            break;
        case Reply::UploadDone:
            json.key("result");
            json.object();
            json.field("offset",file_bytes_);
            json.field("complete",true);
            json.end();
            break;
        case Reply::FileHeader:
            json.key("params");
            json.object();
            json.field("index",0);
            if (detail_ != CdcDetail::Grid) json.field("bytes",file_->total);
            if (detail_ == CdcDetail::Grid || detail_ == CdcDetail::Block) writeGrid(json,file_->grid_info);
            if (detail_ == CdcDetail::Block) {
                json.key("block");
                json.object();
                json.field("chunk",file_->grid_info.chunk);
                json.field("number",file_->grid_info.number);
                json.field("square",file_->grid_info.square);
                json.end();
            }
            json.key("binary");
            json.object();
            json.field("mode","single");
            json.field("format",detail_ == CdcDetail::LogRecords ? "chunk_u16le;record" :
                detail_ == CdcDetail::Block ? "chunk_u16le;glc" :
                detail_ == CdcDetail::Grid ? (file_->rle ? "chunk_u16le;rle;grid" : "chunk_u16le;grid") :
                "chunk_u16le;file");
            json.end();
            json.end();
            break;
        case Reply::FileDone:
            json.key("result");
            json.object();
            if (detail_ == CdcDetail::Grid) {
                json.field("cells",file_->grid_info.width*file_->grid_info.height);
            } else if (detail_ == CdcDetail::Block) {
                json.field("bytes",file_->total);
                json.field("status",file_->total ? "ok" : "out_of_coverage");
                json.key("dataset");
                writeDatasetRef(json,file_->grid_info.dataset,file_->grid_info.revision);
            } else {
                if (detail_ == CdcDetail::LogRecords) json.field("count",file_->total/LogRecordBytes);
                else json.field("bytes",file_->total);
                json.field("eof",file_->eof);
            }
            json.end();
            break;
        case Reply::FrameHeader:
            json.key("params");
            json.object();
            json.field("index",0);
            json.key("frame");
            json.object();
            json.field("width",FrameWidth);
            json.field("height",FrameHeight);
            json.field("format",config::UiColorDepth == 4 ? "INDEX4" : "RGB565BE");
            json.field("bytes",FrameBytes);
            if constexpr (config::UiColorDepth == 4) {
                json.key("palette");
                json.array();
                for (const auto color : UiPaletteRgb565) json.value(color);
                json.end();
            }
            json.end();
            json.key("binary");
            json.object();
            json.field("mode","single");
            json.field("format","chunk_u16le;frame");
            json.end();
            json.end();
            break;
        default: {
            int code = -32010;
            const char* message = "UI not ready";
            switch (reply_) {
                case Reply::Unknown: code = -32601; message = "Method not found"; break;
                case Reply::InvalidKey:
                case Reply::InvalidParams: code = -32602; message = "Invalid params"; break;
                case Reply::InvalidRequest: code = -32600; message = "Invalid Request"; break;
                case Reply::ParseError: code = -32700; message = "Parse error"; break;
                case Reply::NoFrame: message = "No frame"; break;
                default: break;
            }
            json.key("error");
            json.object();
            json.field("code",code);
            json.field("message",message);
            json.end();
            break;
        }
    }
    json.end();
    json.newline();
}

bool UiCommands::sendChunkHeader(CommandTransport& transport, uint16_t size, uint32_t now) {
    const uint8_t header[]{static_cast<uint8_t>(size),static_cast<uint8_t>(size >> 8)};
    while (chunk_pos_ < sizeof(header)) {
        const auto sent = output_.write(transport,session_,header+chunk_pos_,2-chunk_pos_,now);
        if (!sent) return false;
        chunk_pos_ += sent;
        if (!eventDrivenTx()) break;
    }
    return chunk_pos_ >= sizeof(header);
}

size_t UiCommands::sendChunkBody(CommandTransport& transport, const uint8_t* bytes, size_t size, uint32_t now, bool direct) {
    const auto sent = direct ? transport.writeBlock(session_,bytes,size)
                             : transport.write(session_,bytes,size);
    if (sent) output_.recordWrite(now);
    chunk_pos_ += sent;
    return sent;
}

bool UiCommands::sendFileData(CommandTransport& transport, uint32_t now) {
    const auto size = std::min<uint32_t>(CdcFileRange,file_->total-file_bytes_);
    const bool direct = detail_ == CdcDetail::None || detail_ == CdcDetail::LogRecords;
    while (!needsFileChunk() && offset_ < file_end_) {
        if (!sendChunkHeader(transport,size,now)) return false;
        constexpr auto refill_threshold = CdcFileBufferBytes - CdcFileRange;
        const auto queued = file_end_ - offset_;
        const auto available = !file_refill_pending_ && queued > refill_threshold ? queued-refill_threshold : queued;
        const auto count = std::min<unsigned>(available,size+2-chunk_pos_);
        const auto sent = sendChunkBody(transport,file_->data.bytes+offset_,count,now,direct);
        if (!sent) return false;
        offset_ += sent;
        if (chunk_pos_ == size+2) {
            file_bytes_ += size;
            chunk_pos_ = 0;
            return true;
        }
    }
    return false;
}

bool UiCommands::sendChunk(CommandTransport& transport, const uint8_t* frame, uint16_t size, uint32_t now) {
    if (!sendChunkHeader(transport,size,now)) return false;
    // MSC unpublishes the entire USB device while the local export UI stays active.
    const bool direct = reply_ == Reply::FrameData && eventDrivenTx() && mode_ != BootMode::UsbStorage;
    while (chunk_pos_ < size+2) {
        const auto* bytes = frame+offset_+chunk_pos_-2;
        const auto remaining = size+2-chunk_pos_;
        if (!sendChunkBody(transport,bytes,remaining,now,direct)) return false;
        if (!eventDrivenTx()) break;
    }
    if (chunk_pos_ != size+2) return false;
    chunk_pos_ = 0;
    offset_ += size;
    return true;
}

void UiCommands::finish(CommandTransport& transport, uint32_t now, const uint8_t* frame, bool key_ready, bool frame_ready) {
    if (!sending() || receivingFile()) return;
    if (reply_ == Reply::FileAbort || !transport.isSessionCurrent(session_) || !txTimeRemaining(now)) {
        if (owns_output_) {
            output_.abort(transport,session_);
            releaseOutput();
        }
        reset();
        return;
    }
    // Consume the old wake before writing. A TX completion during the write stays pending.
    if (eventDrivenTx()) {
        const bool ready = transport.takeTxReady();
        if (tx_wait_ == TxWait::Fifo && !ready) return;
    }
    tx_wait_ = TxWait::Ready;
    if (!owns_output_) {
        if (!output_.tryAcquire()) {
            tx_wait_ = TxWait::Retry;
            return;
        }
        owns_output_ = true;
        output_.start(started_);
    }
    if ((waitingForKey() && !key_ready) || (holdingFrame() && !frame_ready)) {
        tx_wait_ = TxWait::Source;
        return;
    }
    if (holdingFrame() && !frame) {
        if (reply_ != Reply::FrameHeader || json_cursor_.token || json_cursor_.byte) {
            output_.abort(transport, session_);
            reset();
            releaseOutput();
            return;
        }
        reply_ = Reply::NoFrame;
    }
    for (unsigned i = 0; i < 16; ++i) {
        if (reply_ == Reply::FrameData || reply_ == Reply::FrameTerminator) {
            const auto chunk_limit = eventDrivenTx() ? CdcFileRange : BleFrameChunkBytes;
            const auto size = reply_ == Reply::FrameData ? std::min<unsigned>(chunk_limit,FrameBytes-offset_) : 0;
            if (!sendChunk(transport,frame,size,now)) return waitForTx(transport);
            if (reply_ == Reply::FrameTerminator) reply_ = Reply::FrameDone;
            else if (offset_ == FrameBytes) reply_ = Reply::FrameTerminator;
        } else if (reply_ == Reply::DetailNext) {
            tx_wait_ = TxWait::Source;
            return;
        } else if (reply_ == Reply::FileData && detail_ == CdcDetail::Grid) {
            if (!sendChunk(transport,file_->grid.bytes,file_->size,now)) return waitForTx(transport);
            reply_ = file_->eof ? Reply::FileTerminator : Reply::DetailNext;
        } else if (reply_ == Reply::FileData) {
            if (!sendFileData(transport,now)) {
                if (needsFileChunk() || offset_ == file_end_) {
                    tx_wait_ = TxWait::Source;
                    return;
                }
                return waitForTx(transport);
            }
            if (file_bytes_ == file_->total) reply_ = Reply::FileTerminator;
        } else if (reply_ == Reply::FileTerminator) {
            if (!sendChunk(transport,nullptr,0,now)) return waitForTx(transport);
            reply_ = Reply::FileDone;
        } else if (reply_ == Reply::FileDrain) {
            const auto pending = transport.pendingTx(session_);
            if (pending == UINT16_MAX) {
                tx_wait_ = TxWait::Retry;
                return;
            }
            if (pending) {
                if (pending < file_drain_pending_) {
                    if (file_drain_pending_ != UINT16_MAX)
                        output_.recordWrite(now); // The FIFO drained further.
                    file_drain_pending_ = pending;
                }
                tx_wait_ = TxWait::Fifo;
                return;
            }
            reset();
            releaseOutput();
            return;
        } else {
            const auto position = json_cursor_;
            if (!output_.writeJson(transport, session_, now, json_cursor_,
                                   [this](CommandJsonWriter& json) { writeJson(json); })) {
                const bool progressed = position.token != json_cursor_.token || position.byte != json_cursor_.byte ||
                    position.escape != json_cursor_.escape;
                if (eventDrivenTx() && progressed) continue;
                return waitForTx(transport);
            }
            // The final flush can contend with the USB driver, even when all tokens fit.
            if (eventDrivenTx() && transport.pendingTx(session_) == UINT16_MAX) {
                tx_wait_ = TxWait::Retry;
                return;
            }
            if (reply_ == Reply::UploadReady) {
                reply_ = Reply::UploadData;
                started_ = now;
                json_cursor_ = {};
                return;
            }
            if (reply_ == Reply::FrameHeader) reply_ = Reply::FrameData;
            else if (reply_ == Reply::FileHeader) reply_ = Reply::FileData;
            else if (reply_ == Reply::PlaceItem) {
                reply_ = file_->places.index+1 == file_->places.count ? Reply::PlacesDone : Reply::DetailNext;
            }
            else if (reply_ == Reply::FileDone) {
                // TinyUSB has copied the reply. Keep the stream lease until its final transfer completes.
                file_ = nullptr;
                reply_ = Reply::FileDrain;
            } else {
                reset();
                releaseOutput();
                return;
            }
            json_cursor_ = {};
        }
    }
}

} // namespace geoputer
