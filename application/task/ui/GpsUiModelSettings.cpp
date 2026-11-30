#include "GpsUiScreens.h"
#include "AlarmText.h"
#include "LicenseText.h"
#include "SettingsLayout.h"
#include "DatasetPresentation.h"
#include "SettingsAvailability.h"
#include "ScreenNavigation.h"
#include "../../utils/CivilTime.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace geoputer {

void SettingsScreen::guide(const GpsUiModel& model, UiKeyGuide& guide) {
    const auto& settings = model.screen_resources_.settings;
    if (settings.page == SettingsPage::DatasetChoice && model.data_.datasets().error != DatasetError::None)
        return;
    const bool dataset_wait = isDatasetSettingsPage(settings.page) && model.data_.datasets().applying;
    auto list = [&](unsigned count) {
        guide.vertical = true;
        guide.up = model.selection_ > 0;
        guide.down = model.selection_ + 1u < count;
    };
    if (!settings.card_info) {
        if (settings.page==SettingsPage::Licenses) {
            guide.vertical=guide.horizontal=true;
            guide.up=licenseTarget(model, UiKey::Up)!=settings.license_offset;guide.down=licenseTarget(model, UiKey::Down)!=settings.license_offset;
            guide.left=licenseTarget(model, UiKey::Left)!=settings.license_offset;guide.right=licenseTarget(model, UiKey::Right)!=settings.license_offset;
        } else if (settings.page==SettingsPage::DatasetDetail) {
            const bool ready=datasetViewReady(model.data_);
            const auto last = ready ? datasetDetailScrollLimit(model.data_) : 0;
            guide.vertical=guide.horizontal=true;
            guide.up=guide.left=ready && model.selection_>0;
            guide.down=guide.right=ready && model.selection_<last;
        } else if (settings.page==SettingsPage::DatasetList) {
            const auto& view=model.data_.datasets();guide.vertical=true;
            const bool ready=datasetViewReady(model.data_);
            guide.up=ready && (model.selection_>0 || view.has_older);guide.down=ready && (model.selection_+1u<view.count || view.has_newer);
        } else if (settings.page!=SettingsPage::About && settings.page!=SettingsPage::Reset && settings.page!=SettingsPage::DatasetIndex) {
            const bool ready=settings.page==SettingsPage::DatasetChoice?
                datasetViewReady(model.data_):!dataset_wait;
            list(ready?selectionCount(model):0);
            if (!ready) guide.up=guide.down=false;
            if(ready && settings.page==SettingsPage::DatasetChoice){
                if(model.selection_==0){
                    guide.left=settings.dataset.title_offset>0;
                    guide.right=uiTextCanScroll(model.data_.datasets().info.title,model.data_.settings.language==UiLanguage::Japanese,
                        settings.dataset.title_offset,200);
                    guide.horizontal=guide.left||guide.right;
                } else if(model.selection_==1 && model.data_.datasets().info.language_count>1){
                    guide.horizontal=guide.left=guide.right=true;
                }
            }
        }
    }
    if(!settings.card_info && settings.page!=SettingsPage::Licenses) {
        if(!isDatasetBrowserPage(settings.page)){
            guide.horizontal=settings.page==SettingsPage::Clock ? ClockEditor::editable(model.selection_) : editableSettingChoices(model)>1;
            guide.left=guide.right=guide.horizontal;
        }
        if(model.editDirty() && model.data_.storage.busy && settings.page!=SettingsPage::System)
            guide.up=guide.down=false;
    }
    if(settings.page==SettingsPage::ClockWait)
        guide.up=guide.down=guide.left=guide.right=guide.system=guide.root=false;
    if(settings.page==SettingsPage::Clock &&
       model.data_.clock_acquire==ClockAcquireState::Waiting)
        guide.up=guide.down=guide.left=guide.right=guide.system=false;
}

void SettingsScreen::appendEnter(const GpsUiModel& model, UiShortcutGuide& row, bool accepting) {
    bool enabled = true;
    const auto& settings=model.screen_resources_.settings;
    if(!settings.card_info) switch(settings.page) {
        case SettingsPage::Licenses:return;
        case SettingsPage::Alarm:if(!model.editDirty())return;enabled=alarmSettingEnabled(model.data_,model.selection_);break;
        case SettingsPage::DatasetMenu:enabled=!model.data_.datasets().applying && datasetMenuBlock(model.data_,model.selection_)==DatasetError::None;break;
        case SettingsPage::DatasetList: {
            const auto& view=model.data_.datasets();
            enabled=!view.loading && !view.applying && (!datasetViewReady(model.data_) ||
                (model.selection_<view.count && datasetRowBlock(model.data_,model.selection_)==DatasetError::None));break;
        }
        case SettingsPage::DatasetChoice: {
            const auto& view = model.data_.datasets();
            if (view.loading || view.applying) return;
            if (view.error != DatasetError::None) {
                if (!datasetRecoverable(view.error)) return;
                enabled = datasetChoiceCanApply(model.data_);
            } else {
                if (model.selection_ < 2) return;
                enabled = model.selection_ == 2 || datasetChoiceCanApply(model.data_);
            }
            break;
        }
        case SettingsPage::DatasetDetail:
            if(!model.data_.datasets().detail || !datasetViewReady(model.data_))return;
            enabled=datasetMeasureBlock(model.data_)==DatasetError::None;
            break;
        case SettingsPage::DatasetIndex:enabled=!model.data_.datasets().applying && !model.data_.storage.busy;break;
        case SettingsPage::System:
            if(model.selection_==0 && !model.editDirty())return;
            if(model.selection_!=0 && model.selection_!=2 && model.selection_!=SettingsSystemResetRow)return;
            enabled=systemSettingEnabled(model.data_,settings.usb_mode,model.selection_);
            break;
        case SettingsPage::Operation:
            if(model.selection_!=OperationRowCount-1 && !model.editDirty())return;
            enabled=operationSettingEnabled(model.data_,model.selection_);
            break;
        case SettingsPage::ClockWait:return;
        case SettingsPage::Clock:
            break;
        case SettingsPage::Storage:case SettingsPage::Reset:enabled=!model.data_.storage.busy;break;
        default:break;
    }
    row.key(UiKey::Enter, accepting && enabled);
}

unsigned SettingsScreen::selectionCount(const GpsUiModel& model) {
    switch (model.screen_resources_.settings.page) {
        case SettingsPage::Root: return SettingsRootCount;
        case SettingsPage::Operation: return OperationRowCount;
        case SettingsPage::Clock: return ClockEditor::setRow(true)+1;
        case SettingsPage::System: return SettingsSystemCount;
        case SettingsPage::Storage: return SettingsStorageCount;
        case SettingsPage::Reset: return 1;
        case SettingsPage::Alarm:return AlarmRows;
        case SettingsPage::DatasetMenu: return DatasetMenuRows;
        case SettingsPage::DatasetList: return model.data_.datasets().count;
        case SettingsPage::DatasetChoice:return DatasetChoiceRows;
        default: return 0;
    }
}

uint32_t SettingsScreen::licenseTarget(const GpsUiModel& model, UiKey key) {
    if (key==UiKey::Up && model.screen_resources_.settings.license_offset) return model.screen_resources_.settings.license_offset-1;
    if (key==UiKey::Down && model.screen_resources_.settings.license_offset+SettingsLayout::LicenseRows<licenseLineCount()) return model.screen_resources_.settings.license_offset+1;
    if (key==UiKey::Right) {
        for (size_t n=0;n<licenseSectionCount();++n)
            if (licenseSectionStart(n)>model.screen_resources_.settings.license_offset) return licenseSectionStart(n);
    } else if (key==UiKey::Left && licenseSectionCount()) {
        size_t current=0;
        while(current+1<licenseSectionCount() && licenseSectionStart(current+1)<=model.screen_resources_.settings.license_offset)++current;
        return model.screen_resources_.settings.license_offset<licenseSectionStart(0)?0:licenseSectionStart(current?current-1:0);
    }
    return model.screen_resources_.settings.license_offset;
}

unsigned SettingsScreen::editableSettingChoices(const GpsUiModel& model) {
    if(model.screen_resources_.settings.card_info)return 0;
    const auto& settings=model.screen_resources_.settings;
    switch(settings.page) {
        case SettingsPage::Operation:
            return operationSettingEnabled(model.data_,model.selection_) && model.selection_<OperationRowCount-1?
                settingChoices(operationSettingIndex(model.selection_)):0;
        case SettingsPage::System:
            return model.selection_==0 && systemSettingEnabled(model.data_,settings.usb_mode,model.selection_)?3:0;
        case SettingsPage::Alarm:
            return alarmSettingEnabled(model.data_,model.selection_)?alarmChoices(model.selection_):0;
        default:return 0;
    }
}

bool GpsUiModel::editDirty() const {
    const auto& settings=screen_resources_.settings;
    if(!settings.editing)return false;
    return settings.edit_value!=settings.edit_original;
}

bool SettingsScreen::commitSettingEdit(GpsUiModel& model) {
    auto& settings=model.screen_resources_.settings;
    if(!settings.editing)return true;
    if(model.editDirty()) {
        if(settings.page==SettingsPage::Operation) {
            if(!operationSettingEnabled(model.data_,model.selection_))return false;
            Settings value=model.data_.settings;
            if(!setSettingValue(value,operationSettingIndex(model.selection_),settings.edit_value))return false;
            if(!sameSettings(value,model.data_.settings)) {
                model.action(ActionKind::SaveSettings);model.action_.settings=value;
            }
        } else if(settings.page==SettingsPage::Alarm) {
            if(!alarmSettingEnabled(model.data_,model.selection_))return false;
            Settings value=model.data_.settings;
            setAlarmValue(value.alert,model.selection_,settings.edit_value);
            if(!sameSettings(value,model.data_.settings)) {
                model.action(ActionKind::SaveSettings);model.action_.settings=value;
            }
        } else if(settings.page==SettingsPage::System)settings.usb_mode=settings.edit_value;
        // Dataset language is a local candidate. Apply still owns persistence/restart.
    }
    settings.editing=false;model.changed();return true;
}

void GpsUiModel::openClockInput(ClockInputSource source) {
    auto& settings=screen_resources_.settings;
    auto& editor=settings.clock_editor;
    LocalDateTime local{};
    if(data_.storage.clock_hint_valid) {
        editor.time=data_.storage.clock_hint;
    } else if(clock_.known() && localDateTime(clock_.utc(),data_.settings.utc_offset_hours,local)) {
        editor.time={static_cast<uint16_t>(local.year),static_cast<uint8_t>(local.month),static_cast<uint8_t>(local.day),
                     static_cast<uint8_t>(local.hour),static_cast<uint8_t>(local.minute)};
    } else {
        editor.time=ClockEditor::buildDate();
    }
    settings.page=SettingsPage::Clock;
    settings.clock_prompt=source!=ClockInputSource::Settings;
    settings.clock_attempted=false;
    settings.clock_gps_fallback=source==ClockInputSource::GpsFallback;
    editor.offset_hours=data_.settings.utc_offset_hours;
    editor.field=0;
    selection_=0;changed();
}

void SettingsScreen::alarmKeyPressed(GpsUiModel& model, UiKey key) {
    auto& settings=model.screen_resources_.settings;
    if(key==UiKey::Escape) {settings.page=SettingsPage::Root;model.selection_=settingsRootIndex(SettingsRootItem::Alarm);model.changed();return;}
    if(key==UiKey::Up){--model.selection_;model.changed();}else if(key==UiKey::Down){++model.selection_;model.changed();}
}

void DatasetSettingsScreen::keyPressed(GpsUiModel& model, UiKey key) {
    auto& settings = model.screen_resources_.settings;
    if (isDatasetBrowserPage(settings.page)) {
        const auto& view = model.data_.datasets();
        if (view.applying) return;
        if (key == UiKey::Escape) {
            if (settings.page == SettingsPage::DatasetChoice) {
                settings.page = SettingsPage::DatasetList;
                model.selection_ = 0;
                model.datasetAction(DatasetAction::Open);
                return;
            }
            model.suppressDatasetResult();
            if (settings.page == SettingsPage::DatasetDetail) {
                settings.page = SettingsPage::DatasetChoice;
                model.selection_ = 2;
            } else {
                settings.page = SettingsPage::DatasetMenu;
                model.selection_ = static_cast<uint8_t>(settings.dataset.purpose);
            }
            model.changed();
            return;
        }
        if (view.loading) return;
        if(settings.page==SettingsPage::DatasetList && view.error!=DatasetError::None) {
            if(key==UiKey::Enter) model.datasetAction(DatasetAction::Open);
            return;
        }
        if (settings.page == SettingsPage::DatasetList) {
            if (key == UiKey::Up) {
                if (model.selection_) { --model.selection_;model.changed(); }
                else if (view.has_older) model.datasetAction(DatasetAction::Older);
            } else if (key == UiKey::Down) {
                if (model.selection_+1 < view.count) { ++model.selection_;model.changed(); }
                else if (view.has_newer) model.datasetAction(DatasetAction::Newer);
            } else if (key == UiKey::Enter && view.count && datasetRowBlock(model.data_,model.selection_)==DatasetError::None) {
                settings.dataset.dialog_id=view.rows[model.selection_].id;
                if(!settings.dataset.dialog_id) {model.dialog_.open(DialogKind::ClearDataset);model.changed();}
                else if(settings.dataset.purpose!=DatasetPurpose::Select) {
                    model.dialog_.open(settings.dataset.purpose==DatasetPurpose::Rebuild?DialogKind::RebuildIndex:DialogKind::VerifyIndex);model.changed();
                } else model.datasetAction(DatasetAction::Detail,model.selection_);
            }
            return;
        }
        if(settings.page==SettingsPage::DatasetChoice) {
            if (view.error != DatasetError::None) {
                if (key == UiKey::Enter && datasetChoiceCanApply(model.data_))
                    model.datasetAction(DatasetAction::Apply);
                return;
            }
            if(key==UiKey::Left || key==UiKey::Right) {
                if(model.selection_==0){
                    auto& offset=settings.dataset.title_offset;
                    if(key==UiKey::Left && offset){--offset;model.changed();}
                    else if(key==UiKey::Right && uiTextCanScroll(view.info.title,model.data_.settings.language==UiLanguage::Japanese,offset,200))
                        {++offset;model.changed();}
                } else if(model.selection_==1 && view.info.language_count>1){
                    auto& candidate=settings.dataset.wordbook_index;
                    const auto count=view.info.language_count;
                    candidate=static_cast<uint8_t>((candidate+count+(key==UiKey::Right?1:count-1))%count);
                    model.changed();
                }
            } else if(key==UiKey::Up){if(model.selection_){--model.selection_;model.changed();}}
            else if(key==UiKey::Down){if(unsigned(model.selection_)+1<DatasetChoiceRows){++model.selection_;model.changed();}}
            else if(key==UiKey::Enter){
                if(model.selection_==2){settings.page=SettingsPage::DatasetDetail;model.selection_=0;model.changed();}
                else if(model.selection_==3 && datasetChoiceCanApply(model.data_))model.datasetAction(DatasetAction::Apply);
            }
            return;
        }
        if (view.error != DatasetError::None) return;
        const auto last = datasetDetailScrollLimit(model.data_);
        if(key==UiKey::Enter && datasetMeasureBlock(model.data_)==DatasetError::None)
            model.datasetAction(DatasetAction::MeasureRegions);
        if (key == UiKey::Up && model.selection_) { --model.selection_; model.changed(); }
        if (key == UiKey::Down && model.selection_<last) { ++model.selection_; model.changed(); }
        if (key == UiKey::Left && model.selection_) { model.selection_=model.selection_>DatasetDetailVisibleRows?model.selection_-DatasetDetailVisibleRows:0;model.changed(); }
        if (key == UiKey::Right && model.selection_<last) { model.selection_=std::min<unsigned>(model.selection_+DatasetDetailVisibleRows,last);model.changed(); }
        return;
    }
    if(settings.page==SettingsPage::DatasetMenu) {
        if(model.data_.datasets().applying)return;
        if(key==UiKey::Escape) {settings.page=SettingsPage::Root;model.selection_=settingsRootIndex(SettingsRootItem::Dataset);model.changed();return;}
        if(key==UiKey::Up) {--model.selection_;model.changed();}
        if(key==UiKey::Down) {++model.selection_;model.changed();}
        if(key==UiKey::Enter && datasetMenuBlock(model.data_,model.selection_)==DatasetError::None) {
            settings.dataset.purpose=static_cast<DatasetPurpose>(model.selection_);
            settings.dataset.list_start={};settings.dataset.page=0;
            settings.page=SettingsPage::DatasetList;model.selection_=0;model.datasetAction(DatasetAction::Open);
        }
        return;
    }
    if(settings.page==SettingsPage::DatasetIndex) {
        if(model.data_.datasets().applying)return;
        if(key==UiKey::Escape || key==UiKey::Enter) {
            if(model.data_.storage.busy)return;
            settings.page=SettingsPage::DatasetList;model.selection_=0;model.datasetAction(DatasetAction::Open);
        }
        return;
    }
}

void GpsClockScreen::keyPressed(GpsUiModel& model, UiKey key) {
    auto& edit = model.screen_resources_.settings;
    if (edit.page == SettingsPage::ClockWait) {
        if (key == UiKey::Escape) {
            model.openClockInput(GpsUiModel::ClockInputSource::GpsFallback);
        }
        return;
    }
    if(model.data_.clock_acquire==ClockAcquireState::Waiting) {
        if(key==UiKey::Escape)model.action(ActionKind::CancelGpsClock);
        return;
    }
    if(key==UiKey::Escape) {
        if(edit.clock_gate && !edit.clock_gps_fallback)return;
        edit.page=edit.clock_gps_fallback?SettingsPage::ClockWait:
            edit.clock_prompt?SettingsPage::Root:SettingsPage::Operation;
        edit.clock_prompt=false;model.selection_=edit.page==SettingsPage::Root?0:OperationRowCount-1;model.changed();return;
    }
    const auto& editor=edit.clock_editor;
    switch(edit.clock_editor.key(key,model.selection_,true)) {
        case ClockEditResult::Changed:
            model.changed();break;
        case ClockEditResult::GetGpsTime:
            if(edit.clock_gps_fallback) {
                edit.page=SettingsPage::ClockWait;edit.clock_prompt=false;model.selection_=0;model.changed();
            } else {
                edit.clock_attempted=true;
                model.action(ActionKind::AcquireGpsClock);
                model.action_.clock_offset_hours=editor.offset_hours;
            }
            break;
        case ClockEditResult::Submit:
            model.action(ActionKind::SetClock);
            model.action_.clock_input=editor.time;
            model.action_.clock_offset_hours=editor.offset_hours;
            model.action_.clock_gps_fallback=edit.clock_gps_fallback;
            break;
        case ClockEditResult::Ignored:break;
    }
}

void SettingsScreen::keyPressed(GpsUiModel& model, UiKey key) {
    auto& edit=model.screen_resources_.settings;
    if (edit.page == SettingsPage::Clock) {
        GpsClockScreen::keyPressed(model, key);
        return;
    }
    if(edit.editing) {
        if(key==UiKey::Escape) {
            const bool dirty=model.editDirty();edit.editing=false;
            if(dirty) {
                model.changed();return; // A second Escape leaves the page.
            }
        } else if(key==UiKey::Enter || key==UiKey::Up || key==UiKey::Down) {
            if(!commitSettingEdit(model))return;
            if(key==UiKey::Enter)return;
        }
    }
    if(key==UiKey::Left || key==UiKey::Right) {
        const auto count=editableSettingChoices(model);
        if(count>1) {
            if(!edit.editing) {
                edit.edit_original=edit.page==SettingsPage::System?edit.usb_mode:
                    edit.page==SettingsPage::Alarm?alarmValue(model.data_.settings.alert,model.selection_):
                    settingValue(model.data_.settings,operationSettingIndex(model.selection_));
                edit.edit_value=edit.edit_original;
                edit.editing=true;
            }
            edit.edit_value=(edit.edit_value+(key==UiKey::Right?1:count-1))%count;model.changed();
            if(edit.page==SettingsPage::Alarm &&
               (model.selection_==AlarmSoundRow || model.selection_==AlarmVolumeRow)) {
                model.action(ActionKind::PreviewAlarm);
                auto& candidate=model.action_.settings.alert;
                candidate=model.data_.settings.alert;
                setAlarmValue(candidate,model.selection_,edit.edit_value);
            }
            return;
        }
    }
    if(edit.page==SettingsPage::Alarm) {alarmKeyPressed(model, key);return;}
    if(isDatasetSettingsPage(edit.page)) {DatasetSettingsScreen::keyPressed(model, key);return;}
    if (edit.card_info) {
        if (key == UiKey::Escape || key == UiKey::Enter) { edit.card_info = false; model.changed(); }
        return;
    }
    if (edit.page == SettingsPage::System) {
        if (key == UiKey::Escape) {
            edit.usb_mode = false; edit.page = SettingsPage::Root; model.selection_ = SettingsSystemRow; model.changed();
        } else if (key == UiKey::Up) { --model.selection_; model.changed(); }
        else if (key == UiKey::Down) { ++model.selection_; model.changed(); }
        else if (key == UiKey::Enter && systemSettingEnabled(model.data_,edit.usb_mode,model.selection_)) {
            if (model.selection_ == 2) {
                model.dialog_.open(edit.usb_mode==2?DialogKind::EnterWifiMode:DialogKind::EnterUsbMode); model.changed();
            } else if (model.selection_ == SettingsSystemResetRow) {
                edit.page = SettingsPage::Reset; model.selection_ = 0; model.changed();
            }
        }
        return;
    }
    if (edit.page == SettingsPage::About) {
        if (key == UiKey::Escape || key == UiKey::Enter) {
            edit.page = SettingsPage::Root;
            model.selection_ = settingsRootIndex(SettingsRootItem::About); model.changed();
        }
        return;
    }
    if (key == UiKey::Escape) {
        if (edit.page == SettingsPage::Root) {
            if (model.data_.boot.maintenance) { model.dialog_.open(DialogKind::RestartLogger); model.changed(); }
            else model.action(ActionKind::ChangeScreen, ScreenId::LivePlace);
        }
        else if (edit.page == SettingsPage::Reset) { edit.page = SettingsPage::System; model.selection_ = SettingsSystemResetRow; model.changed(); }
        else { edit.page = SettingsPage::Root; model.selection_ = 0; model.changed(); }
        return;
    }
    if (edit.page == SettingsPage::Licenses) {
        const auto target = licenseTarget(model, key);
        if (target != edit.license_offset) { edit.license_offset = target; model.changed(); }
        return;
    }
    if (key == UiKey::Up) { --model.selection_; model.changed(); }
    if (key == UiKey::Down) { ++model.selection_; model.changed(); }
    if (key != UiKey::Enter) return;
    if (edit.page == SettingsPage::Root) {
        switch (static_cast<SettingsRootItem>(model.selection_)) {
            case SettingsRootItem::Operation: edit.page = SettingsPage::Operation; break;
            case SettingsRootItem::System: edit.page = SettingsPage::System; edit.usb_mode = false; break;
            case SettingsRootItem::Dataset: edit.page = SettingsPage::DatasetMenu; break;
            case SettingsRootItem::Storage: edit.page = SettingsPage::Storage; break;
            case SettingsRootItem::Licenses: edit.page = SettingsPage::Licenses; break;
            case SettingsRootItem::About: edit.page = SettingsPage::About; break;
            case SettingsRootItem::Alarm:edit.page=SettingsPage::Alarm;break;
            default: return;
        }
        model.selection_ = 0; edit.license_offset = 0;
        model.changed();
    } else if (edit.page == SettingsPage::Operation &&
               model.selection_==OperationRowCount-1 && model.data_.settings.clock_mode==SystemClockMode::Manual) {
        model.openClockInput(GpsUiModel::ClockInputSource::Settings);
    } else if (edit.page == SettingsPage::Reset && !model.data_.storage.busy) {
        model.dialog_.open(DialogKind::ResetSettings); model.changed();
    } else if (edit.page == SettingsPage::Storage && !model.data_.storage.busy) {
        if (model.selection_ == 0) { edit.card_info = true; model.changed(); }
        else if (model.selection_ == 3) { model.dialog_.open(DialogKind::FormatSd); model.changed(); }
        else if (model.selection_ == 1 || model.selection_ == 2) {
            model.action(ActionKind::Storage);
            model.action_.storage_operation = model.selection_ == 1 ? StorageOperation::Remount : StorageOperation::Unmount;
        }
    }
}




void GpsUiModel::datasetAction(DatasetAction kind,uint32_t index) {
    action(ActionKind::Dataset);action_.dataset_action=kind;
    action_.dataset_purpose=screen_resources_.settings.dataset.purpose;
    const auto& view=data_.datasets();
    action_.dataset_page=kind==DatasetAction::Open?screen_resources_.settings.dataset.page:view.page;
    switch(kind) {
        case DatasetAction::Open:action_.dataset_id=screen_resources_.settings.dataset.list_start;break;
        case DatasetAction::Older:case DatasetAction::Newer:
            if(view.count)action_.dataset_id=view.rows[kind==DatasetAction::Older?0:view.count-1].id;
            break;
        case DatasetAction::Detail:case DatasetAction::RebuildIndex:case DatasetAction::VerifyIndex:
            if(index<view.count)action_.dataset_id=view.rows[index].id;
            break;
        case DatasetAction::Clear:break;
        default:action_.dataset_id=view.id;break;
    }
    if(kind==DatasetAction::Apply) {
        const auto candidate=screen_resources_.settings.dataset.wordbook_index;
        const char* language=candidate<view.info.language_count?
            view.info.wordbook_types[candidate]:view.info.language;
        std::snprintf(action_.settings.wordbook_language,sizeof(action_.settings.wordbook_language),"%s",language);
    }
    suppressDatasetResult();
}

}  // namespace geoputer
