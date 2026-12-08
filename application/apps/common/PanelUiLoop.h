#pragma once
#include "PanelRenderer.h"
#include "../../power/AudioPower.h"
#include "../../hardware/SystemResources.h"
#include "../../task/ui/KeyBindings.h"
#include "../../task/ui/SerialUiTest.h"
#include <M5Unified.h>
namespace geoputer {
// Hardware polling is a shared component; each caller owns a distinct typed task.
template<class TaskType>void panelUiLoop(TaskType& task,BootMode mode) {
 auto config=M5.config();config.internal_spk=false;config.internal_mic=false;M5.begin(config);
 {power::AudioPower unused_audio;unused_audio.begin({false,false,true},taskTimeMs());}
 systemKeyboard.begin();
 auto& keyboard=systemKeyboard.input();
 PanelRenderer renderer(M5.Display);const bool ready=renderer.begin(task.frame_buffer_.data,sizeof(task.frame_buffer_.data));
 uint32_t held=0,repeat=0,battery_at=0;bool sampled=false,was_any=false,received_view=false;
 const bool capture_enabled=mode==BootMode::WifiManagement || mode==BootMode::BleRemote;
 bool was_screenshot=false,capture_rendered=false,was_screen_off=false;
 SerialUiTest serial;
 bool have_frame=false;
 auto& capture=task.frame_buffer_.screenshot;
 const auto capture_allowed=[&] {
  return !task.model_.data().clock.required && task.model_.data().clock.phase==StartupPhase::Running;
 };
 for(;;){
  if(task.reply_pending_ && task.results_.send(task.reply_))task.reply_pending_=false;
  typename TaskType::Channels::UiRequest request{};
  if(!task.reply_pending_&&task.inbox().receive(request)){
   task.handle(request,ready);
   if(request.kind==MessageKind::SetUiScreen)received_view=true;
  }
  M5.update();keyboard.updateKeyList();keyboard.updateKeysState();const auto& state=keyboard.keysState();
  uint32_t pressed=0;
  bool screenshot=false,screen_off=false;
  for(const auto& pos:keyboard.keyList()){
   const auto value=keyboard.getKeyValue(pos).value_first;
   if(capture_enabled && state.ctrl && value=='c'){screenshot=true;continue;}
   switch(mapPhysicalKey(value,state.fn)){
    case UiKey::Escape: pressed|=1u<<0;break;
    case UiKey::Left: pressed|=1u<<1;break;
    case UiKey::Right: pressed|=1u<<2;break;
    case UiKey::Up: pressed|=1u<<3;break;
    case UiKey::Down: pressed|=1u<<4;break;
    case UiKey::Recalculate: pressed|=1u<<6;break;
    case UiKey::ZoomIn: pressed|=1u<<7;break;
    case UiKey::ZoomOut: pressed|=1u<<8;break;
    case UiKey::OpenSettings: if(mode==BootMode::BleRemote)pressed|=1u<<9;break;
    case UiKey::GpsControl: if(mode==BootMode::BleRemote)pressed|=1u<<10;break;
    case UiKey::ScreenOff: screen_off=true;break;
    default: break;
   }
  }
  if(state.del)pressed|=1;
  if(state.enter)pressed|=32;
  const auto now=taskTimeMs();
  const auto serial_input=capture_enabled ? serial.poll(now,have_frame && capture_allowed()) : SerialUiInput{};
  const bool serial_key=serial_input.kind==SerialUiInput::Kind::Key;
  const bool serial_capture=serial_input.kind==SerialUiInput::Kind::Screenshot;
  const bool serial_off=serial_key && serial_input.key==UiKey::ScreenOff;
  constexpr UiKey keys[]={UiKey::Escape,UiKey::Left,UiKey::Right,UiKey::Up,UiKey::Down,UiKey::Enter,UiKey::Recalculate,UiKey::ZoomIn,UiKey::ZoomOut,UiKey::OpenSettings,UiKey::GpsControl};
  const bool any=keyboard.isPressed() || state.fn || state.shift || state.ctrl || state.alt;
  const bool was_dark=task.model_.screenOff();
  const bool was_dimmed=task.model_.screenDimmed();
  const bool power_key=ready && received_view && task.model_.handleScreenPower(
      any || serial_key || serial_capture, (screen_off && !was_screen_off) || serial_off);
  if(!was_dark && task.model_.screenOff()){
   renderer.setBacklight(0);
   capture_rendered=false;
  }
  was_screen_off=screen_off;
  if(!power_key && ((screenshot && !was_screenshot) || serial_capture) && capture_rendered && capture_allowed())capture.request();
  was_screenshot=screenshot;
  if(power_key)repeat=0;
  else if(task.model_.resultError()) {
   if(any && !was_any && !(capture_enabled && state.ctrl))task.model_.key(UiKey::Other);
   repeat=0;
  } else {
   for(unsigned i=0;i<sizeof(keys)/sizeof(keys[0]) && !task.model_.resultError();++i)
    if((pressed&(1u<<i))&&!(held&(1u<<i)))task.model_.key(keys[i]);
   if(task.model_.resultError())repeat=0;
   else if((pressed&24)!=(held&24))repeat=now+400;
   else if((pressed&24)&&repeat&&static_cast<int32_t>(now-repeat)>=0){task.model_.key(pressed&8?UiKey::Up:UiKey::Down);repeat=now+100;}
  }
  if(!power_key && serial_key && !serial_off) {
   if(task.model_.resultError())task.model_.key(UiKey::Other);
   else {
    const auto key=serial_input.key==UiKey::Back ? UiKey::Escape : serial_input.key;
    for(const auto allowed : keys)
     if(key==allowed && (mode==BootMode::BleRemote || (key!=UiKey::OpenSettings && key!=UiKey::GpsControl))){
      task.model_.key(key);
      break;
     }
   }
  }
  if(!any && (serial_key || serial_capture))task.model_.handleScreenPower(false,false);
  was_any=any;held=pressed;task.model_.tick(now);
  if(ready && received_view) {
   task.model_.updateAutoDim(now,any || serial_key || serial_capture,task.model_.canAutoDim());
   if(!was_dark && !task.model_.screenOff() && was_dimmed!=task.model_.screenDimmed())
    renderer.setBacklight(task.model_.backlight(task.model_.brightness()));
  }
  if((!task.model_.screenOff() || task.model_.needsBatteryWhileScreenOff()) && (!sampled||now-battery_at>=5000)){const auto charging=M5.Power.isCharging();task.model_.setBattery(M5.Power.getBatteryLevel(),charging==m5::Power_Class::is_charging,charging!=m5::Power_Class::charge_unknown);battery_at=now;sampled=true;}
  task.notify();
  if(const auto* error=screenshotError(capture.takeResult(),task.model_.data().settings.language==UiLanguage::Japanese))
   task.model_.showScreenshotError(error);
  if(ready&&received_view&&!task.model_.screenOff()&&!capture.pending()&&!serial.holdingFrame()&&task.model_.takeRedraw()){
   task.render(renderer,task.model_.data().clock.phase!=StartupPhase::Running?readStartupDisplay():StartupDisplay{});
   capture_rendered=capture_allowed();
   have_frame |= capture_rendered;
  }
  if(capture_enabled)serial.finish(now,have_frame ? task.frame_buffer_.data : nullptr,
                                    !serial.waitingForKey() || !task.model_.pending());
  vTaskDelay(pdMS_TO_TICKS(10));
 }
}
}
