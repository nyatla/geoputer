#include "GpsUiScreens.h"
#include "AlarmText.h"
#include "SettingsText.h"
#include "LicenseText.h"
#include "SettingsLayout.h"
#include "DatasetDetailLayout.h"
#include "SettingsAvailability.h"
#include "ScreenNavigation.h"
#include "../../utils/CivilTime.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace geoputer {

void SettingsScreen::guide(const GpsUiModel& model, UiKeyGuide& guide) {
    const auto& settings = model.screen_resources_.settings;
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
            const auto& view=model.data_.datasets();
            const bool ready=view.detail && !view.loading && !view.applying;
            const auto last=ready ? DatasetDetailLayout(view,
                model.data_.settings.language==UiLanguage::Japanese).lastFirstRow() : 0;
            guide.vertical=guide.horizontal=true;
            guide.up=guide.left=ready && settings.dataset.detail_first_row>0;
            guide.down=guide.right=ready && settings.dataset.detail_first_row<last;
        } else if (settings.page==SettingsPage::DatasetList) {
            const auto& view=model.data_.datasets();guide.vertical=true;
            const bool ready=model.datasetListLoaded() && datasetViewReady(model.data_);
            guide.up=ready && (model.selection_>0 || view.has_older);guide.down=ready && (model.selection_+1u<view.count || view.has_newer);
        } else if (settings.page!=SettingsPage::About && settings.page!=SettingsPage::Reset && settings.page!=SettingsPage::DatasetIndex) {
            const auto& view=model.data_.datasets();
            const bool ready=settings.page==SettingsPage::DatasetChoice || settings.page==SettingsPage::DatasetCache
                ? view.detail && !view.loading && !view.applying : !dataset_wait;
            list(ready?selectionCount(model):0);
            if (!ready) guide.up=guide.down=false;
            if(ready && settings.page==SettingsPage::DatasetChoice &&
               model.selection_==DatasetWordbook && datasetWordbookEditable(model.data_))
                guide.horizontal=guide.left=guide.right=true;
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
    if(settings.page==SettingsPage::Clock &&
       model.data_.clock_acquire==ClockAcquireState::Waiting)
        guide.up=guide.down=guide.left=guide.right=guide.system=false;
}

void SettingsScreen::appendEnter(const GpsUiModel& model, UiShortcutGuide& row, bool accepting) {
    bool enabled = true;
    const auto& settings=model.screen_resources_.settings;
    if(!settings.card_info) switch(settings.page) {
        case SettingsPage::Root:
            if (model.selection_==settingsRootIndex(SettingsRootItem::Dataset))
                enabled=!model.data_.storage.busy && !model.data_.datasets().applying;
            break;
        case SettingsPage::Licenses:return;
        case SettingsPage::Alarm:if(!model.editDirty())return;enabled=alarmSettingEnabled(model.data_,model.selection_);break;
        case SettingsPage::DatasetCache:
            enabled=model.data_.datasets().detail && datasetCacheBlock(model.data_)==DatasetError::None;break;
        case SettingsPage::DatasetList: {
            const auto& view=model.data_.datasets();
            enabled=!view.loading && !view.applying && (view.error!=DatasetError::None ||
                (model.datasetListLoaded() && model.selection_<view.count &&
                 datasetRowBlock(model.data_,model.selection_)==DatasetError::None));break;
        }
        case SettingsPage::DatasetChoice: {
            const auto& view = model.data_.datasets();
            if (view.loading || view.applying || !view.detail) return;
            switch (model.selection_) {
                case DatasetInformation: break;
                case DatasetApply: enabled=datasetChoiceCanApply(model.data_,settings.dataset.wordbook_index);break;
                case DatasetCacheMenu: enabled=datasetCacheBlock(model.data_)==DatasetError::None;break;
                default: return;
            }
            break;
        }
        case SettingsPage::DatasetDetail:return;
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
        case SettingsPage::Clock: return ClockEditor::rowCount(true,model.clockPrompt());
        case SettingsPage::System: return SettingsSystemCount;
        case SettingsPage::Storage: return SettingsStorageCount;
        case SettingsPage::Reset: return 1;
        case SettingsPage::Alarm:return AlarmRows;
        case SettingsPage::DatasetCache: return DatasetCacheRows;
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
    settings.clock_gps_fallback=source==ClockInputSource::GpsFallback;
    editor.offset_hours=data_.settings.utc_offset_hours;
    editor.field=0;
    settings.clock_initial_time=editor.time;
    settings.clock_initial_offset=editor.offset_hours;
    selection_=0;changed();
}

void GpsUiModel::closeClockInput() {
    auto& edit=screen_resources_.settings;
    edit.page=SettingsPage::Operation;
    selection_=OperationRowCount-1;
    changed();
}

void GpsUiModel::leaveEditableSettings() {
    auto& edit=screen_resources_.settings;
    if(settingsSavePending(data_)) {
        edit.leave_after_save=true;
        return;
    }
    edit.leave_after_save=false;
    selection_=settingsRootIndex(edit.page==SettingsPage::Alarm ? SettingsRootItem::Alarm : SettingsRootItem::Operation);
    edit.page=SettingsPage::Root;
    changed();
}

void SettingsScreen::alarmKeyPressed(GpsUiModel& model, UiKey key) {
    if(key==UiKey::Escape) {model.leaveEditableSettings();return;}
    if(key==UiKey::Up){--model.selection_;model.changed();}else if(key==UiKey::Down){++model.selection_;model.changed();}
}

void DatasetSettingsScreen::keyPressed(GpsUiModel& model, UiKey key) {
    auto& settings = model.screen_resources_.settings;
    if (isDatasetBrowserPage(settings.page)) {
        const auto& view = model.data_.datasets();
        if (view.applying) return;
        if (key == UiKey::Escape) {
            if (settings.page == SettingsPage::DatasetChoice) {
                if(datasetWordbookChanged(model.data_,settings.dataset.wordbook_index)) {
                    model.dialog_.open(DialogKind::DiscardDatasetEdits);
                    model.changed();
                } else model.returnToDatasetList();
                return;
            }
            model.suppressDatasetResult();
            if (settings.page == SettingsPage::DatasetDetail) {
                settings.page = SettingsPage::DatasetChoice;
                model.selection_ = DatasetInformation;
            } else {
                settings.page = SettingsPage::Root;
                model.selection_ = settingsRootIndex(SettingsRootItem::Dataset);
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
            if(!model.datasetListLoaded())return;
            if (key == UiKey::Up) {
                if (model.selection_) { --model.selection_;model.changed(); }
                else if (view.has_older) model.datasetAction(DatasetAction::Older);
            } else if (key == UiKey::Down) {
                if (model.selection_+1 < view.count) { ++model.selection_;model.changed(); }
                else if (view.has_newer) model.datasetAction(DatasetAction::Newer);
            } else if (key == UiKey::Enter && view.count && datasetRowBlock(model.data_,model.selection_)==DatasetError::None) {
                settings.dataset.dialog_id=view.rows[model.selection_].id;
                if(!settings.dataset.dialog_id) {model.dialog_.open(DialogKind::ClearDataset);model.changed();}
                else model.datasetAction(DatasetAction::Detail);
            }
            return;
        }
        if(settings.page==SettingsPage::DatasetChoice) {
            if(key==UiKey::Left || key==UiKey::Right) {
                if(model.selection_==DatasetWordbook && datasetWordbookEditable(model.data_)){
                    auto& candidate=settings.dataset.wordbook_index;
                    const auto count=view.info.language_count;
                    candidate=static_cast<uint8_t>((candidate+count+(key==UiKey::Right?1:count-1))%count);
                    model.changed();
                }
            } else if(key==UiKey::Up){if(model.selection_){--model.selection_;model.changed();}}
            else if(key==UiKey::Down){if(unsigned(model.selection_)+1<DatasetChoiceRows){++model.selection_;model.changed();}}
            else if(key==UiKey::Enter){
                if(model.selection_==DatasetInformation){
                    settings.page=SettingsPage::DatasetDetail;
                    settings.dataset.detail_first_row=0;
                    model.selection_=0;model.changed();
                } else if(model.selection_==DatasetApply && datasetChoiceCanApply(model.data_,settings.dataset.wordbook_index)) {
                    model.datasetAction(DatasetAction::Apply);
                } else if(model.selection_==DatasetCacheMenu && datasetCacheBlock(model.data_)==DatasetError::None) {
                    settings.page=SettingsPage::DatasetCache;model.selection_=0;model.changed();
                }
            }
            return;
        }
        if (!view.detail) return;
        const bool japanese=model.data_.settings.language==UiLanguage::Japanese;
        const DatasetDetailLayout layout(view,japanese);
        auto& first=settings.dataset.detail_first_row;
        constexpr auto page=SettingsLayout::VisibleRows;
        const auto last=layout.lastFirstRow();
        unsigned next=first;
        if (key==UiKey::Up && next>0) --next;
        else if (key==UiKey::Down && next<last) ++next;
        else if (key==UiKey::Left) next=next>page ? next-page : 0;
        else if (key==UiKey::Right) next=std::min(next+page,last);
        if (next!=first) {
            first=static_cast<uint8_t>(next);
            model.changed();
        }
        return;
    }
    const auto& view=model.data_.datasets();
    if (view.loading || view.applying) return;
    if (settings.page==SettingsPage::DatasetCache) {
        if (key==UiKey::Escape) {
            settings.page=SettingsPage::DatasetChoice;model.selection_=DatasetCacheMenu;model.changed();return;
        }
        if (key==UiKey::Up) {--model.selection_;model.changed();}
        if (key==UiKey::Down) {++model.selection_;model.changed();}
        if (key==UiKey::Enter && datasetCacheBlock(model.data_)==DatasetError::None) {
            model.dialog_.open(model.selection_==0?DialogKind::RebuildIndex:DialogKind::VerifyIndex);
            model.changed();
        }
    } else if (settings.page==SettingsPage::DatasetIndex && (key==UiKey::Escape || key==UiKey::Enter) &&
               !model.data_.storage.busy) {
        settings.page=SettingsPage::DatasetCache;
        model.datasetAction(DatasetAction::Detail);
    }
}

void GpsClockScreen::keyPressed(GpsUiModel& model, UiKey key) {
    auto& edit = model.screen_resources_.settings;
    if(model.data_.clock_acquire==ClockAcquireState::Waiting) {
        if(key==UiKey::Escape)model.action(ActionKind::CancelGpsClock);
        return;
    }
    const auto& editor=edit.clock_editor;
    const auto submit=[&] {
        model.action(ActionKind::SetClock);
        model.action_.clock_input=editor.time;
        model.action_.clock_offset_hours=editor.offset_hours;
        model.action_.clock_gps_fallback=edit.clock_gps_fallback;
    };
    if(key==UiKey::Escape) {
        if(edit.clock_prompt) {
            if(edit.clock_gps_fallback)model.action(ActionKind::BootClock,ScreenId::Boot);
            return;
        }
        const auto& t=editor.time;
        const auto& initial=edit.clock_initial_time;
        if(editor.offset_hours!=edit.clock_initial_offset || t.year!=initial.year ||
           t.month!=initial.month || t.day!=initial.day || t.hour!=initial.hour || t.minute!=initial.minute)
            submit();
        else model.closeClockInput();
        return;
    }
    switch(edit.clock_editor.key(key,model.selection_,true,edit.clock_prompt)) {
        case ClockEditResult::Changed:
            model.changed();break;
        case ClockEditResult::GetGpsTime:
            if(edit.clock_gps_fallback) {
                model.action(ActionKind::BootClock,ScreenId::Boot);
            } else {
                model.action(ActionKind::AcquireGpsClock);
                model.action_.clock_offset_hours=editor.offset_hours;
            }
            break;
        case ClockEditResult::Submit:
            submit();
            break;
        case ClockEditResult::Ignored:break;
    }
}

void SettingsScreen::keyPressed(GpsUiModel& model, UiKey key) {
    auto& edit=model.screen_resources_.settings;
    if(edit.leave_after_save)return;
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
        else if (edit.page == SettingsPage::Operation) model.leaveEditableSettings();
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
            case SettingsRootItem::Dataset:
                if(model.data_.storage.busy || model.data_.datasets().applying)return;
                edit.dataset={};edit.page=SettingsPage::DatasetList;model.selection_=0;
                model.datasetAction(DatasetAction::Open);return;
            case SettingsRootItem::Storage: edit.page = SettingsPage::Storage; break;
            case SettingsRootItem::Licenses: edit.page = SettingsPage::Licenses; break;
            case SettingsRootItem::About: edit.page = SettingsPage::About; break;
            case SettingsRootItem::Alarm:edit.page=SettingsPage::Alarm;break;
            default: return;
        }
        model.selection_ = 0; edit.license_offset = 0;
        model.changed();
    } else if (edit.page == SettingsPage::Operation &&
               model.selection_==OperationRowCount-1 && operationSettingEnabled(model.data_,model.selection_)) {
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




void GpsUiModel::returnToDatasetList() {
    auto& settings=screen_resources_.settings;
    settings.page=SettingsPage::DatasetList;
    settings.dataset.wordbook_index=0;
    selection_=0;
    datasetAction(DatasetAction::Open);
}

void GpsUiModel::datasetAction(DatasetAction kind) {
    if(datasetListing(kind))screen_resources_.settings.dataset.list_loaded=false;
    action(ActionKind::Dataset);action_.dataset_action=kind;
    action_.dataset_purpose=kind==DatasetAction::RebuildIndex?DatasetPurpose::Rebuild:
        kind==DatasetAction::VerifyIndex?DatasetPurpose::Verify:DatasetPurpose::Select;
    const auto& view=data_.datasets();
    action_.dataset_page=kind==DatasetAction::Open?screen_resources_.settings.dataset.page:view.page;
    switch(kind) {
        case DatasetAction::Open:action_.dataset_id=screen_resources_.settings.dataset.list_start;break;
        case DatasetAction::Older:case DatasetAction::Newer:
            if(view.count)action_.dataset_id=view.rows[kind==DatasetAction::Older?0:view.count-1].id;
            break;
        case DatasetAction::Detail:case DatasetAction::RebuildIndex:case DatasetAction::VerifyIndex:
            action_.dataset_id=screen_resources_.settings.dataset.dialog_id;break;
        case DatasetAction::Clear:break;
        default:action_.dataset_id=view.id;break;
    }
    if(kind==DatasetAction::Apply) {
        const auto candidate=screen_resources_.settings.dataset.wordbook_index;
        const char* language=datasetInUse(data_,view.id)?datasetWordbookType(view,candidate):view.info.language;
        std::snprintf(action_.settings.wordbook_language,sizeof(action_.settings.wordbook_language),"%s",language);
    }
    suppressDatasetResult();
}

}  // namespace geoputer
