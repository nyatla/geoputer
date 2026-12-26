#pragma once
#include "../Config.h"
#include "LoraSafety.h"
#include "../utils/CdcDiagnostic.h"
#include <Arduino.h>
#include <SPI.h>
namespace geoputer {
inline void initializeCardSpi(SPIClass& spi) {
    digitalWrite(config::LoraSelectPin, HIGH);
    pinMode(config::LoraSelectPin, OUTPUT);
    digitalWrite(12, HIGH);
    spi.begin(40, 39, 14, 12);
    uint8_t status = 0xff;
    const bool asleep = sleepUnusedLora(spi, &status);
    writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[LORA] ");
        text.append(asleep ? "SLEEP" : "RESET HELD");
        text.append(" status=0x");
        text.append(LogHex{status});
        text.append(" (TX/RX disabled)");
    });
}
}
