#include "UiCommands.h"
#include "KeyBindings.h"
#include "UiFrameBuffer.h"
#include "../../apps/common/CommandProtocol.h"
#include "../../apps/ble/NusRequestParser.h"
#include "../storage/dataset/DatasetTypes.h"
#include "../../Settings.h"
#include <algorithm>
#include <charconv>
#include <cstring>
#include <new>

namespace geoputer {
namespace {
constexpr unsigned FrameWidth = 240, FrameHeight = 135;
constexpr unsigned FrameBytes = FrameWidth * FrameHeight * config::UiColorDepth / 8;
constexpr uint16_t FrameChunkBytes = 256;
constexpr uint32_t FileTxStallMs = 30000;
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
        default: return "io_error";
    }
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
    file_sent_ = 0;
    json_cursor_ = {};
    length_ = 0;
    id_ = {};
    too_long_ = false;
    offset_ = chunk_pos_ = 0;
    file_tx_blocked_ = false;
    file_drain_pending_ = UINT16_MAX;
}

void UiCommands::releaseOutput() {
    owns_output_ = false;
    output_.release();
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

void UiCommands::completeDataset(DatasetError error) {
    if (reply_ != Reply::DatasetPending) return;
    dataset_error_ = error;
    reply_ = Reply::DatasetDone;

}

void UiCommands::completeFile(CdcFileResult result, uint32_t now) {
    if (reply_ != Reply::FilePending) return;
    file_ = result.data;
    file_end_ = file_ ? file_->size : 0;
    file_error_ = result.error;
    reply_ = !file_ ? Reply::FileError : list_file_ ? Reply::FileList :
        file_->size ? Reply::FileHeader : Reply::FileDone;
    started_ = now;
}

bool UiCommands::needsFileChunk() const {
    if (reply_ != Reply::FileData || file_refill_pending_) return false;
    const auto queued = file_end_ - offset_;
    const auto sent = file_sent_ + (chunk_pos_ > 2 ? chunk_pos_ - 2 : 0);
    return queued <= CdcFileBufferBytes - CdcFileRange && sent + queued < file_->total;
}

CdcFileRefill UiCommands::prepareFileRefill() {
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
    if (reply_ != Reply::FileData) return; // The stream can abort before Storage returns.
    if (result.error != CdcFileError::None) reply_ = Reply::FileAbort;
    else file_end_ += result.size;
    file_tx_blocked_ = false;
}

uint32_t UiCommands::fileTxWait(uint32_t now) const {
    if (owns_output_) return output_.stallRemaining(now, FileTxStallMs);
    const auto elapsed = now - started_;
    return elapsed < FileTxStallMs ? FileTxStallMs - elapsed : 0;
}

SerialUiInput UiCommands::poll(CommandTransport& transport, uint32_t now, bool key_enabled) {
    if (sendingFileRange()) return {}; // finish() owns the event-driven response.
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
            else if (!too_long_ && line == "/ss") {
                offset_ = chunk_pos_ = 0;
                reply_ = Reply::FrameHeader;
            }
            else if (!too_long_ && line.substr(0,5) == "/key ") {
                input = decodeUiCommandKey(line.substr(5));
                reply_ = input.kind == SerialUiInput::Kind::None ? Reply::InvalidKey :
                         key_enabled ? Reply::KeyOk : Reply::NotReady;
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
            json.key("result");
            json.object();
            writeCommandInfo(json,mode_ == BootMode::BleRemote ? "ble_remote" : "gps_logger");
            json.key("capabilities");
            json.array();
            json.value("ui_key");
            json.value("ui_capture");
            if (mode_ == BootMode::GpsLogger) {
                json.value("dataset_apply");
                json.value("files_read");
            }
            json.end();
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
        case Reply::FileHeader:
            json.key("params");
            json.object();
            json.field("index",0);
            json.field("bytes",file_->total);
            json.key("binary");
            json.object();
            json.field("mode","single");
            json.field("format","chunk_u16le;file");
            json.end();
            json.end();
            break;
        case Reply::FileDone:
            json.key("result");
            json.object();
            json.field("bytes",file_->total);
            json.field("eof",file_->eof);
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
    if (chunk_pos_ < 2) {
        const uint8_t header[]{static_cast<uint8_t>(size),static_cast<uint8_t>(size >> 8)};
        const auto sent = output_.write(transport,session_,header+chunk_pos_,2-chunk_pos_,now);
        chunk_pos_ += sent;
    }
    return chunk_pos_ >= 2;
}

bool UiCommands::sendFileData(CommandTransport& transport, uint32_t now) {
    const auto size = std::min<uint32_t>(CdcFileRange,file_->total-file_sent_);
    while (!needsFileChunk() && offset_ < file_end_) {
        if (!sendChunkHeader(transport,size,now)) return false;
        constexpr auto refill_threshold = CdcFileBufferBytes - CdcFileRange;
        const auto queued = file_end_ - offset_;
        const auto available = !file_refill_pending_ && queued > refill_threshold ? queued-refill_threshold : queued;
        const auto count = std::min<unsigned>(available,size+2-chunk_pos_);
        const auto sent = output_.write(transport,session_,file_->data.bytes+offset_,count,now);
        if (!sent) return false;
        offset_ += sent;
        chunk_pos_ += sent;
        if (chunk_pos_ == size+2) {
            file_sent_ += size;
            chunk_pos_ = 0;
            return true;
        }
    }
    return false;
}

bool UiCommands::sendChunk(CommandTransport& transport, const uint8_t* frame, uint16_t size, uint32_t now) {
    if (!sendChunkHeader(transport,size,now)) return false;
    if (size) {
        const auto sent = output_.write(transport,session_,frame+offset_+chunk_pos_-2,size+2-chunk_pos_,now);
        chunk_pos_ += sent;
    }
    if (chunk_pos_ != size+2) return false;
    chunk_pos_ = 0;
    offset_ += size;
    return true;
}

void UiCommands::finish(CommandTransport& transport, uint32_t now, const uint8_t* frame, bool key_ready, bool frame_ready) {
    const bool sending_file = sendingFileRange();
    if (sending_file) {
        // Check session and deadline even when no TX wake has arrived.
        if (reply_ == Reply::FileAbort || !transport.isSessionCurrent(session_) || !fileTxWait(now)) {
            if (owns_output_) {
                output_.abort(transport, session_);
                releaseOutput();
            }
            reset();
            return;
        }
        const bool ready = transport.takeTxReady();
        if (file_tx_blocked_ && !ready) return;
        // Consume the old wake before writing; any wake arriving during a write stays pending.
        file_tx_blocked_ = true;
        if (!owns_output_) {
            if (!output_.tryAcquire()) return;
            owns_output_ = true;
            output_.start(started_);
        }
    } else if (!owns_output_) {
        return;
    } else if (!output_.available(transport, session_, now) || now - started_ >= 30000) {
        output_.abort(transport, session_);
        reset();
        releaseOutput();
        return;
    }
    if (waitingForKey() && !key_ready) return;
    if (holdingFrame() && !frame_ready) return;
    if (holdingFrame() && !frame) {
        if (reply_ != Reply::FrameHeader || json_cursor_.token || json_cursor_.byte) {
            output_.abort(transport, session_);
            reset();
            releaseOutput();
            return;
        }
        reply_ = Reply::NoFrame;
    }
    for (unsigned i = 0; i < 16 && reply_ != Reply::None; ++i) {
        if (reply_ == Reply::FrameData || reply_ == Reply::FrameTerminator) {
            const auto size = reply_ == Reply::FrameData ? std::min<unsigned>(FrameChunkBytes,FrameBytes-offset_) : 0;
            if (!sendChunk(transport,frame,size,now)) return;
            if (reply_ == Reply::FrameTerminator) reply_ = Reply::FrameDone;
            else if (offset_ == FrameBytes) reply_ = Reply::FrameTerminator;
        } else if (reply_ == Reply::FileData) {
            if (!sendFileData(transport,now)) {
                if (needsFileChunk()) file_tx_blocked_ = false;
                return;
            }
            if (file_sent_ == file_->total) reply_ = Reply::FileTerminator;
        } else if (reply_ == Reply::FileTerminator) {
            if (!sendChunk(transport,nullptr,0,now)) return;
            reply_ = Reply::FileDone;
        } else if (reply_ == Reply::FileDrain) {
            const auto pending = transport.pendingTx(session_);
            if (pending) {
                if (pending < file_drain_pending_) {
                    if (file_drain_pending_ != UINT16_MAX)
                        output_.recordWrite(now); // The FIFO drained further.
                    file_drain_pending_ = pending;
                }
                return;
            }
            reset();
            releaseOutput();
        } else {
            auto position = json_cursor_;
            while (!output_.writeJson(transport, session_, now, json_cursor_,
                                      [this](CommandJsonWriter& json) { writeJson(json); })) {
                if (!sending_file ||
                    (position.token == json_cursor_.token && position.byte == json_cursor_.byte)) return;
                position = json_cursor_;
            }
            if (reply_ == Reply::FrameHeader) reply_ = Reply::FrameData;
            else if (reply_ == Reply::FileHeader) reply_ = Reply::FileData;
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
