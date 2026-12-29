#pragma once

#include "UiCdcExchange.h"
#include "UiFrameBuffer.h"
#include "../../utils/Console.h"

namespace geoputer {

// The active App owns this stream state. UI only handles the shared requests.
class AppUiCdc {
public:
    explicit AppUiCdc(BootMode mode) : commands_(Console.output(), mode) {}

    SerialUiInput poll(CommandTransport& transport, UiCdcExchange& ui, uint32_t now, bool key_enabled) {
        if (!commands_.holdingFrame() && !returnFrame(transport, ui)) return {};
        const auto input = commands_.poll(transport, now, key_enabled);
        const auto current = commands_.session();
        if (current != session_) {
            session_ = current;
            returnFrame(transport, ui);
            ui.cancelKey();
        }
        if (input.kind == SerialUiInput::Kind::Key || input.kind == SerialUiInput::Kind::Screenshot)
            ui.postKey(input);
        return input;
    }

    void finish(CommandTransport& transport, UiCdcExchange& ui, const UiFrameBuffer& buffer, uint32_t now) {
        if (commands_.holdingFrame()) ui.requestFrame();
        const auto frame = ui.frame();
        const bool borrowed = frame == UiCdcExchange::Frame::Borrowed;
        const bool frame_ready = borrowed || frame == UiCdcExchange::Frame::Unavailable;
        const bool waiting_key = commands_.waitingForKey();
        commands_.finish(transport, now, borrowed ? buffer.data : nullptr,
                         !waiting_key || ui.keyReady(), frame_ready);
        if (!commands_.holdingFrame()) returnFrame(transport, ui);
        if (waiting_key && !commands_.waitingForKey()) ui.cancelKey();
    }

    CommandTransport::Session session() const { return commands_.session(); }
    void completeUploadBegin(CdcFileResult result, uint32_t now) { commands_.completeUploadBegin(result,now); }
    void completeUploadWrite(CdcFileError error, bool final, uint32_t now) { commands_.completeUploadWrite(error,final,now); }
    void completeUploadCancel(CdcFileError error, uint32_t now) { commands_.completeUploadCancel(error,now); }
    void completeMutation(CdcFileError error, uint32_t now) { commands_.completeMutation(error,now); }
    void uploadQueued() { commands_.uploadQueued(); }
    bool uploadBlocked() const { return commands_.uploadBlocked(); }
    bool uploadReady() const { return commands_.uploadReady(); }
    bool receivingFile() const { return commands_.receivingFile(); }
    bool startingBinaryTransfer() const { return commands_.startingBinaryTransfer(); }
    uint32_t fileRxWait(uint32_t now) const { return commands_.fileRxWait(now); }
    bool sending() const { return commands_.sending(); }
    bool canPrepareFileRefill(CommandTransport& transport) const { return commands_.canPrepareFileRefill(transport); }
    CdcFileRefill prepareFileRefill(CommandTransport& transport) { return commands_.prepareFileRefill(transport); }
    void fileRefillQueued() { commands_.fileRefillQueued(); }
    void completeFileChunk(CdcFileChunkResult result) { commands_.completeFileChunk(result); }
    bool holdingFile() const { return commands_.holdingFile(); }
    void completeFile(CdcFileResult result, uint32_t now) { commands_.completeFile(result, now); }
    uint32_t txWait(uint32_t now, bool tx_ready) const { return commands_.txWait(now,tx_ready); }
    void completeReference(const CdcReferenceSnapshot& snapshot, uint32_t now) { commands_.completeReference(snapshot,now); }
    void completeDatasetReference(CdcFileResult result, uint32_t now) { commands_.completeDatasetReference(result,now); }
    void completeDataset(DatasetError error, uint32_t now) { commands_.completeDataset(error,now); }

private:
    static bool returnFrame(CommandTransport& transport, UiCdcExchange& ui) {
        const auto frame = ui.frame();
        if (frame == UiCdcExchange::Frame::Borrowed && transport.txSourcePending()) return false;
        if (frame != UiCdcExchange::Frame::Idle) ui.returnFrame();
        return true;
    }

    UiCommands commands_;
    CommandTransport::Session session_ = 0;
};

} // namespace geoputer
