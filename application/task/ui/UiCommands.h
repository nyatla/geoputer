#pragma once

#include "UiPrimitives.h"
#include "../../DatasetId.h"
#include "../../BootMode.h"
#include "../../utils/CdcOutput.h"
#include "../storage/CdcFileTypes.h"
#include <string_view>

namespace geoputer {

enum class DatasetError : uint8_t;

struct SerialUiInput {
    enum class Kind : uint8_t { None, Key, Screenshot, DatasetApply, File };
    constexpr SerialUiInput(Kind kind = Kind::None, UiKey key = UiKey::Other)
        : kind(kind), key(key), dataset{} {}
    Kind kind;
    UiKey key;
    struct Dataset {
        DatasetId id;
        std::string_view wordbook;
    };
    union {
        Dataset dataset;
        CdcFileRequest file;
    };
};

SerialUiInput decodeUiCommandKey(std::string_view key);

// The UI task owns the frame and lends it to the sender until holdingFrame() clears.
class UiCommands {
public:
    static constexpr size_t MaxLineBytes = 512;
    explicit UiCommands(CdcOutput& output, BootMode mode = BootMode::GpsLogger) : output_(output), mode_(mode) {}
    SerialUiInput poll(CommandTransport& transport, uint32_t now, bool key_enabled);
    void finish(CommandTransport& transport, uint32_t now, const uint8_t* frame, bool key_ready, bool frame_ready = true);

    void completeDataset(DatasetError error);
    void completeFile(CdcFileResult result);
    bool holdingFile() const { return file_ != nullptr; }

    CommandTransport::Session session() const { return session_; }
    bool sending() const { return reply_ != Reply::None && !waitingForStorage(); }
    bool waitingForKey() const { return reply_ == Reply::KeyOk; }
    bool holdingFrame() const {
        return reply_ == Reply::FrameHeader || reply_ == Reply::FrameData || reply_ == Reply::FrameTerminator;
    }

private:
    enum class Reply : uint8_t {
        None, Info, KeyOk, NotReady, InvalidKey, Unknown, NoFrame, FrameHeader,
        FrameData, FrameTerminator, FrameDone, ParseError, InvalidRequest, InvalidParams,
        DatasetPending, DatasetDone, FilePending, FileList, FileHeader, FileData, FileTerminator, FileDone, FileError
    };
    bool waitingForStorage() const { return reply_ == Reply::DatasetPending || reply_ == Reply::FilePending; }
    void reset();
    void releaseOutput();
    SerialUiInput readJson(std::string_view line);
    void writeJson(CommandJsonWriter& json) const;
    bool sendChunk(CommandTransport& transport, const uint8_t* frame, uint16_t size, uint32_t now);

    CommandTransport::Session session_ = 0;
    uint32_t started_ = 0;
    CdcOutput& output_;
    CommandJsonWriter::Cursor json_cursor_{};
    uint16_t offset_ = 0, chunk_pos_ = 0;
    char line_[MaxLineBytes + 1]{}; // Room for an optional terminal CR.
    std::string_view id_{};
    const CdcFileReply* file_ = nullptr;
    DatasetError dataset_error_{};
    CdcFileError file_error_{};
    bool list_file_ = false;
    uint16_t length_ = 0;
    Reply reply_ = Reply::None;
    bool too_long_ = false, owns_output_ = false;
    BootMode mode_;
};

} // namespace geoputer
