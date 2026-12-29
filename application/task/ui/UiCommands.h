#pragma once

#include "UiPrimitives.h"
#include "../../DatasetId.h"
#include "../../BootMode.h"
#include "../../utils/CdcOutput.h"
#include "../storage/CdcFileTypes.h"
#include <string_view>

namespace geoputer {

enum class DatasetError : uint8_t;
struct CdcReferenceSnapshot;
enum class CdcReference : uint8_t { Config, Live, Dataset };

struct SerialUiInput {
    enum class Kind : uint8_t { None, Key, Screenshot, DatasetApply, File, UploadBegin, UploadWrite, Reference, Detail, Mutation, UploadCancel };
    constexpr SerialUiInput(Kind kind = Kind::None, UiKey key = UiKey::Other)
        : kind(kind), key(key), dataset{} {}
    Kind kind;
    UiKey key;
    struct Dataset {
        DatasetId id;
        std::string_view wordbook;
    };
    struct Reference { CdcReference kind; uint8_t topics; };
    union {
        Dataset dataset;
        Reference reference;
        CdcFileRequest file;
        CdcDetailRequest detail;
        CdcUploadRequest upload;
        CdcUploadPiece upload_piece;
        CdcFileMutation mutation;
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

    void completeReference(const CdcReferenceSnapshot& snapshot, uint32_t now);
    void completeDatasetReference(CdcFileResult result, uint32_t now);
    void completeDataset(DatasetError error, uint32_t now);
    void completeFile(CdcFileResult result, uint32_t now);
    void completeUploadBegin(CdcFileResult result, uint32_t now);
    void completeUploadWrite(CdcFileError error, bool final, uint32_t now);
    void completeUploadCancel(CdcFileError error, uint32_t now);
    void completeMutation(CdcFileError error, uint32_t now);
    bool receivingFile() const { return reply_ >= Reply::UploadData && reply_ <= Reply::UploadCancel; }
    bool uploadBlocked() const { return receivingFile() && reply_ != Reply::UploadData && file_refill_pending_; }
    bool uploadReady() const { return receivingFile() && reply_ != Reply::UploadData && !file_refill_pending_; }
    void uploadQueued() {
        file_refill_pending_ = true;
        offset_ = 0;
        reply_ = Reply::UploadData;
    }
    bool startingBinaryTransfer() const { return reply_ == Reply::FileHeader || reply_ == Reply::UploadReady; }
    uint32_t fileRxWait(uint32_t now) const;
    bool needsFileChunk() const;
    bool canPrepareFileRefill(CommandTransport& transport) const;
    CdcFileRefill prepareFileRefill(CommandTransport& transport);
    void fileRefillQueued() { file_refill_pending_ = true; }
    void completeFileChunk(CdcFileChunkResult result);
    bool holdingFile() const { return file_ || file_refill_pending_; }
    bool sendingFileRange() const { return (file_ && !list_file_ && upload_ == Upload::None) || reply_ == Reply::FileDrain; }
    uint32_t txWait(uint32_t now, bool tx_ready) const;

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
        DatasetPending, DatasetDone, FilePending, FileList, FileHeader, FileData, FileAbort, FileTerminator, FileDone, FileDrain, FileError,
        UploadPending, UploadReady, UploadData, UploadFull, UploadEnd, UploadCancel, UploadDone, InfoJson,
        ReferencePending, ReferenceState, ReferenceConfig, ReferenceDataset, ReferenceError,
        LogInfo, LogPoint, Place, PlaceItem, PlacesDone, DetailNext, MutationPending, MutationDone
    };
    bool waitingForStorage() const {
        return reply_ == Reply::DatasetPending || reply_ == Reply::FilePending || reply_ == Reply::UploadPending ||
            reply_ == Reply::ReferencePending || reply_ == Reply::MutationPending;
    }
    uint32_t txTimeRemaining(uint32_t now) const;
    bool eventDrivenTx() const { return mode_ != BootMode::BleRemote; }
    void waitForTx(CommandTransport& transport);
    void reset();
    void releaseOutput();
    SerialUiInput beginReference(CdcReference kind, uint8_t topics = 0);
    SerialUiInput readJson(std::string_view line);
    SerialUiInput receiveUpload(CommandTransport& transport, uint32_t now);
    void writeJson(CommandJsonWriter& json) const;
    bool sendChunkHeader(CommandTransport& transport, uint16_t size, uint32_t now);
    size_t sendChunkBody(CommandTransport& transport, const uint8_t* bytes, size_t size, uint32_t now, bool direct);
    bool sendFileData(CommandTransport& transport, uint32_t now);
    bool sendChunk(CommandTransport& transport, const uint8_t* frame, uint16_t size, uint32_t now);

    CommandTransport::Session session_ = 0;
    uint32_t started_ = 0;
    CdcOutput& output_;
    CommandJsonWriter::Cursor json_cursor_{};
    uint16_t offset_ = 0, chunk_pos_ = 0;
    char line_[MaxLineBytes + 1]{}; // Room for an optional terminal CR.
    std::string_view id_{};
    CdcFileReply* file_ = nullptr;
    const CdcReferenceSnapshot* reference_ = nullptr;
    SerialUiInput::Reference reference_request_{};
    DatasetError dataset_error_{};
    CdcFileError file_error_{};
    CdcDetail detail_ = CdcDetail::None;
    bool list_file_ = false;
    uint32_t file_bytes_ = 0, upload_total_ = 0;
    uint16_t file_end_ = 0, upload_remaining_ = 0;
    enum class Upload : uint8_t { None, Plain, Cancellable };
    Upload upload_ = Upload::None;
    bool file_refill_pending_ = false;
    uint16_t length_ = 0, file_drain_pending_ = UINT16_MAX;
    Reply reply_ = Reply::None;
    enum class TxWait : uint8_t { Ready, Fifo, Source, Retry };
    TxWait tx_wait_ = TxWait::Ready;
    bool too_long_ = false, owns_output_ = false;
    BootMode mode_;
};

} // namespace geoputer
