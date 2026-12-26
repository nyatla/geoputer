#pragma once
#include "UsbUiModel.h"
#include "../../utils/Task.h"
#include "../../task/ui/UiFrameBuffer.h"
namespace geoputer {
class UsbUiTask final:public Task<UsbChannels::UiRequest,1> {
public:
 using Channels=UsbChannels;
 UsbUiTask(Channels::Events& events,Channels::Results& results, UiFrameBuffer& frame):events_(events),results_(results),frame_buffer_(frame){}
 void handle(const Channels::UiRequest& request,bool ready);
 void notify();
 void render(class PanelRenderer& renderer, const StartupDisplay& startup);
protected:void run() override;
private:
 template<BootMode Mode,class T>friend void panelUiLoop(T&);
 Channels::Events& events_;Channels::Results& results_;
 UiFrameBuffer& frame_buffer_;UsbUiModel model_;
 Channels::Returned reply_{};bool reply_pending_=false;uint32_t notified_=0;
};
}
