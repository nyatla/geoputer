#pragma once

#include <USBCDC.h>
#include <atomic>
#include "CdcOutput.h"
#include <string_view>

namespace geoputer {
class ConsoleText;

class ConsolePort : public USBCDC {
public:
    using USBCDC::write;
#ifdef ARDUINO_ARCH_ESP32
    void begin(unsigned long baud);
#endif
    size_t write(uint8_t byte) override;
    size_t write(const uint8_t* bytes, size_t size) override;
    bool enterCommandMode();
    bool commandModeReady() const { return command_mode_.load(); }
    CdcOutput& output() { return output_; }
    CdcOutput::Session legacySession() const;
    using Diagnostic = void (*)(const void*, ConsoleText&);
    bool writeText(const void* context, Diagnostic emit);
    void closeText(CdcOutput::Session session);
    size_t tryWriteCommand(CdcOutput::Session session, const uint8_t* bytes, size_t size, bool flush = true);
    size_t tryWriteBlock(CdcOutput::Session session, const uint8_t* bytes, size_t size);
    bool txSourcePending();
    void flushOutput(CdcOutput::Session session);
    uint16_t pendingCommandOutput(CdcOutput::Session session);
    bool discardCommandOutput();
    size_t tryWriteLine(CdcOutput::Session session, const char* line, size_t size);

private:
    CdcOutput::Session textSession() const;

    class TextWrite {
    public:
        explicit TextWrite(ConsolePort& port);
        ~TextWrite();
        CdcOutput::Session session() const { return session_; }
        bool finish();
        static bool send(void* context, std::string_view text);

    private:
        ConsolePort& port_;
        CdcOutput::Session session_ = 0;
        bool failed_ = false;
    };

    CdcOutput output_;
    std::atomic<CdcOutput::Session> text_closed_{0};
    std::atomic<bool> command_mode_{false};
};

extern ConsolePort Console;
}
