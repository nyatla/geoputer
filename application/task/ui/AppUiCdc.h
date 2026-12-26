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
        const auto input = commands_.poll(transport, now, key_enabled);
        const auto current = commands_.session();
        if (current != session_) {
            session_ = current;
            ui.returnFrame();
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
        if (frame != UiCdcExchange::Frame::Idle && !commands_.holdingFrame()) ui.returnFrame();
        if (waiting_key && !commands_.waitingForKey()) ui.cancelKey();
    }

    CommandTransport::Session session() const { return commands_.session(); }
    bool sending() const { return commands_.sending(); }
    bool needsFileChunk() const { return commands_.needsFileChunk(); }
    CdcFileRefill prepareFileRefill() { return commands_.prepareFileRefill(); }
    void fileRefillQueued() { commands_.fileRefillQueued(); }
    void completeFileChunk(CdcFileChunkResult result) { commands_.completeFileChunk(result); }
    bool holdingFile() const { return commands_.holdingFile(); }
    void completeFile(CdcFileResult result, uint32_t now) { commands_.completeFile(result, now); }
    bool sendingFileRange() const { return commands_.sendingFileRange(); }
    uint32_t fileTxWait(uint32_t now) const { return commands_.fileTxWait(now); }
    void completeDataset(DatasetError error) { commands_.completeDataset(error); }

private:
    UiCommands commands_;
    CommandTransport::Session session_ = 0;
};

} // namespace geoputer
