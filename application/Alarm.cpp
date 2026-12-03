#include "GpsApplication.h"
namespace geoputer {
bool GpsApplication::alarmAvailable()const {
    return !data_.boot.maintenance && screen_!=ScreenId::Boot &&
        data_.settings.dataset && data_.settings.alert.enabled &&
        !data_.storage.nvs_error && data_.storage.card_state==CardState::Mounted && data_.dataset.state==PlaceState::Ready &&
        data_.gps.fix.valid && data_.gps.reception==GpsReception::Fix;
}
bool GpsApplication::audioCommand(const alarm::AudioCommand& audio) {
    UiRequest request{};request.kind=MessageKind::ControlAudio;request.payload.audio=audio;
    SyncReturn result{};return callUi(request,result) && result.status==OperationStatus::Ok;
}
void GpsApplication::stopAlarm() {

    gpsState().alarm_sound_.stop();gpsState().alarm_preview_=false;
    if(gpsState().alarm_audio_owned_ && audioCommand({}))gpsState().alarm_audio_owned_=false;
}
bool GpsApplication::playAlarm(const alarm::Settings& settings,bool preview) {
    const auto now=taskTimeMs();
    if(!preview && gpsState().alarm_sound_.active(now))return true;
    if(preview)stopAlarm();
    const auto policy=power::policy(data_.settings.power_level,BootMode::GpsLogger);
    gpsState().alarm_sound_.start(settings.tone,now,
        policy.manage_audio?power::AudioPreparationBudgetMs:0);
    if(!audioCommand({true,settings.tone,settings.volume,preview})) {
        gpsState().alarm_sound_.stop();
        if(preview)notifyError("AUDIO UNAVAILABLE");
        else message("AUDIO UNAVAILABLE");
        return false;
    }
    gpsState().alarm_audio_owned_=true;gpsState().alarm_preview_=preview;return true;
}
void GpsApplication::processAlarm() {
    const bool dataset_ready=data_.settings.dataset && data_.dataset.state==PlaceState::Ready &&
        data_.storage.card_state==CardState::Mounted;
    auto& state=gpsState();
    if(state.alarm_dataset_ready_!=dataset_ready || state.alarm_dataset_generation_!=data_.dataset.generation ||
        !alarm::same(state.alarm_applied_settings_,data_.settings.alert)) {
        if(state.alarm_audio_owned_ && !state.alarm_preview_)stopAlarm();
        state.alarm_engine_.reset();
        state.alarm_sample_seq_=0;
        state.alarm_play_pending_=false;
        ++state.alarm_revision_;
        state.alarm_dataset_ready_=dataset_ready;
        state.alarm_dataset_generation_=data_.dataset.generation;
        state.alarm_applied_settings_=data_.settings.alert;
    }
    if(state.alarm_audio_owned_ && (!state.alarm_sound_.active(taskTimeMs()) ||
        (!state.alarm_preview_ && !alarmAvailable()) || data_.storage.nvs_error))stopAlarm();
    if(state.alarm_play_pending_) {
        state.alarm_play_pending_=false;
        if(alarmAvailable())playAlarm(data_.settings.alert);
    }
}
void GpsApplication::completeAlarmSample(const PlaceRequest& request,PlaceState result_state,const alarm::Observation& observation) {
    auto& state=gpsState();
    const bool current=request.alarm_sample && alarmAvailable() && request.dataset_generation==data_.dataset.generation &&
        request.alarm_revision==state.alarm_revision_ &&
        alarm::same(state.alarm_applied_settings_,data_.settings.alert);
    if(!current)return;
    if(result_state==PlaceState::Waiting)state.alarm_sample_seq_=0;
    if(result_state==PlaceState::Ready && state.alarm_engine_.observe(observation,data_.settings.alert) &&
       !state.alarm_sound_.active(taskTimeMs()))state.alarm_play_pending_=true;
}
} // namespace geoputer
