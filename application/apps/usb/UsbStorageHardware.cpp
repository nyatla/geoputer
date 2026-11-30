#include "UsbStorageTask.h"
#include "../../hardware/CardSpi.h"
namespace geoputer {
void UsbStorageTask::initializeStorage(){
    initializeCardSpi(spi_);
    usb_.begin(spi_);
    state_.usb = usb_.snapshot();
    state_.revision = 1;
    initialized_ = dirty_ = true;
}
}
