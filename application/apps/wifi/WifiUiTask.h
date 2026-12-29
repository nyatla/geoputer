#pragma once
#include "WifiUiModel.h"
#include "../../utils/Task.h"
#include "../../task/ui/UiFrameBuffer.h"
#include "../../task/ui/UiCdcExchange.h"
#include "../../wifi/WifiQrCode.h"
namespace geoputer {
class WifiUiTask final:public Task<WifiChannels::UiRequest,1> {
public:
 using Channels=WifiChannels;
 WifiUiTask(Channels::Events& events,Channels::Results& results, UiFrameBuffer& frame):events_(events),results_(results),frame_buffer_(frame){}
 void handle(const Channels::UiRequest& request,bool ready);
 UiFrameBuffer& frameBuffer(){return frame_buffer_;}
 UiCdcExchange& cdcExchange(){return cdc_exchange_;}
 void notify();
 void render(class PanelRenderer& renderer, const StartupDisplay& startup);
protected:void run() override;
private:
 template<BootMode Mode,class T>friend void panelUiLoop(T&);
 Channels::Events& events_;Channels::Results& results_;
 UiFrameBuffer& frame_buffer_;WifiUiModel model_;
 UiCdcExchange cdc_exchange_;
 Channels::Returned reply_{};bool reply_pending_=false;uint32_t notified_=0;
 wifi::QrCode qr_;
};
}
