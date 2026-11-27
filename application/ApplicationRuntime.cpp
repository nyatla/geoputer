#include "ApplicationRuntime.h"
#include "utils/Console.h"
#if defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#include <esp_heap_caps_init.h>
extern "C" {extern char _bss_start[],_bss_end[];}
#endif
namespace geoputer {
bool ApplicationRuntime::begin(BootMode mode){
 if(memory_.selected()) return false;
 if(mode==BootMode::UsbStorage){memory_.selectUsb();return memory_.usb().beginClock();}
 if(mode==BootMode::WifiManagement){
  memory_.selectWifi();
#if defined(ARDUINO_ARCH_ESP32)
  // Only the unused tail after the COMPLETE live Wi-Fi application is donated.
  // The latch/tag lie outside this range. Reuse requires a hardware restart.
  const auto tail=memory_.wifiHeapTail();
  if(tail.bytes() && tail.begin>=reinterpret_cast<uintptr_t>(_bss_start) && tail.end<=reinterpret_cast<uintptr_t>(_bss_end)){
   const auto status=heap_caps_add_region(tail.begin,tail.end);
   if(status==ESP_OK)memory_.sealWifiHeapTail();
   Console.printf("[WIFI-HEAP] region_bytes=%u result=%d heap=%u\n",static_cast<unsigned>(tail.bytes()),status,ESP.getFreeHeap());
  }else Console.println("[WIFI-HEAP] static boot-lifetime tail unavailable");
#endif
  return memory_.wifi().beginClock();
 }
 memory_.selectGps();return memory_.gps().beginClock();
}
void ApplicationRuntime::runOnce(){
 const auto step = [this](auto& app) {
  if(mode_started_) {
   app.runOnce();
  }else{
   app.runClockOnce();
   if(app.clockReady())mode_started_=app.beginMode();
  }
 };
 if(memory_.isWifi())step(memory_.wifi());
 else if(memory_.isUsb())step(memory_.usb());
 else if(memory_.selected())step(memory_.gps());
}
}
