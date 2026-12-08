#pragma once

#include <USBCDC.h>

namespace geoputer {
class ConsolePort : public USBCDC {
public:
    bool tryWriteLine(const char* line, size_t size);
};

extern ConsolePort Console;
}
