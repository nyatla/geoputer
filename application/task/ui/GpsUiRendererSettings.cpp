#include "GpsUiScreens.h"
#include "ScreenPainter.h"
#include "ShortcutRenderer.h"
#include "SettingsLayout.h"
#include "ClockEntryLayout.h"
#include "SettingsText.h"
#include "AlarmText.h"
#include "SettingsAvailability.h"
#include "DatasetDetailLayout.h"
#include "LivePlaceLayout.h"
#include "LicenseText.h"
#include "GpsHeaderLayout.h"
#include "../../BuildInfo.h"
#include <cstdio>
#include <cstring>

namespace geoputer {
namespace {
constexpr bool showsSettingsStatus(SettingsPage page) {
    return page == SettingsPage::Root || page == SettingsPage::Operation ||
        page == SettingsPage::System || page == SettingsPage::Storage ||
        page == SettingsPage::Reset || page == SettingsPage::DatasetChoice;
}
}

void DatasetSettingsScreen::draw(ScreenPainter& painter, const GpsUiModel& model, const UiSnapshot& content, const Settings& settings) {
    const auto& data = model.data();
    const auto language = settings.language;
    const bool japanese = language == UiLanguage::Japanese;
    const auto item_role = japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    auto item = [&](int x, int y, const char* value, uint16_t color = TFT_WHITE) {
        painter.drawText(x, y, value, item_role, color);
    };
    char line[64];

    if (isDatasetBrowserPage(content.page)) {
        const auto& view = data.datasets();
        painter.canvas().fillRect(0,0,240,SettingsLayout::HeaderBottom,TFT_BLACK);
        const char* title=content.page==SettingsPage::DatasetDetail?"DATA INFO":
            content.page==SettingsPage::DatasetChoice?"DATASET":"DATASETS";
        painter.text(4,SettingsLayout::HeaderTextY,title,TFT_WHITE);
        if (view.loading || view.applying) {
            if(view.applying) {
                item(4,27,view.progress.verifying?(japanese?"検証中です":"Verifying..."):
                    (japanese?"適用中です":"Applying..."),TFT_YELLOW);
                item(4,51,indexPhaseText(view.progress.phase,japanese),TFT_WHITE);
                painter.canvas().drawRect(4,76,232,12,TFT_LIGHTGREY);painter.canvas().fillRect(6,78,228*view.progress.percent/100,8,TFT_GREEN);
                const auto elapsed=static_cast<unsigned long>(view.progress.elapsed_ms/1000);
                std::snprintf(line,sizeof(line),"%s %u%%  %lus",view.progress.language,view.progress.percent,elapsed);
                painter.text(4,96,line);
            }
        } else if (content.page == SettingsPage::DatasetList && model.datasetListLoaded() && view.error==DatasetError::None) {
            constexpr int id_x=SettingsLayout::LabelX, check_x=228, dictionary_right=check_x-8;
            constexpr int dictionary_width=DatasetListWordbookColumns*8;
            static_assert(id_x+(DatasetId::Capacity-1)*8+8+dictionary_width<=dictionary_right);
            if (!view.count) item(4,27,japanese?"候補がありません":"No datasets",TFT_YELLOW);
            for (unsigned row=0;row<view.count;++row) {
                const int y=27+row*14;
                const auto& entry=view.rows[row];
                const bool active=datasetInUse(data,entry.id);
                const bool selected=row==content.selected_setting;
                const auto color=datasetRowBlock(data,row)!=DatasetError::None?TFT_DARKGREY:selected?TFT_CYAN:TFT_WHITE;
                if(selected)painter.text(4,y,">",color);
                painter.text(id_x,y,entry.id?entry.id.c_str():"NONE",color);
                if(active) {
                    datasetSingleLine(data.settings.wordbook_language,false,line,sizeof(line),dictionary_width);
                    painter.text(dictionary_right-PixelFont::width(line,TextRole::UI),y,line,color);
                    auto& canvas=painter.canvas();
                    canvas.drawPixel(check_x,y+3,TFT_GREEN);
                    canvas.drawPixel(check_x+1,y+4,TFT_GREEN);
                    for(int x=check_x+2;x<236;++x)canvas.drawPixel(x,y+5-(x-check_x-2),TFT_GREEN);
                }
            }
            std::snprintf(line,sizeof(line),"PAGE %u%s",unsigned(view.page)+1u,view.has_newer?"+":"");
            const int left=12+PixelFont::width(title,TextRole::UI);
            if (PixelFont::width(line,TextRole::UI)>gps_header::TitleRight-left)
                std::snprintf(line,sizeof(line),"P%u%s",unsigned(view.page)+1u,view.has_newer?"+":"");
            painter.valueText(left,gps_header::TitleRight,SettingsLayout::HeaderTextY,line,TFT_LIGHTGREY);
        } else if (content.page == SettingsPage::DatasetChoice && view.detail) {
            static_assert(DatasetChoiceRows==SettingsLayout::VisibleRows);
            const auto selected=content.selected_setting;
            const auto candidate=model.datasetWordbookIndex();
            const bool wordbook_editable=datasetWordbookEditable(data);
            const bool changed=datasetWordbookChanged(data,candidate);
            auto row=[&](DatasetChoiceRow entry,const char* name,bool enabled,bool child,bool dirty=false) {
                const int y=SettingsLayout::FirstRowY+SettingsLayout::RowStep*entry;
                const auto color=!enabled?TFT_DARKGREY:selected==entry?(dirty?TFT_YELLOW:TFT_CYAN):TFT_WHITE;
                if(selected==entry)item(4,y,">",color);
                item(SettingsLayout::LabelX,y,name,color);
                if(child)painter.childMarker(y,color);
            };
            row(DatasetInformation,japanese?"データ情報":"Data info",true,true);
            row(DatasetWordbook,japanese?"辞書":"Wordbook",wordbook_editable,false,changed);
            row(DatasetCacheMenu,japanese?"キャッシュ操作":"Cache operations",datasetCacheBlock(data)==DatasetError::None,true);
            row(DatasetApply,japanese?"適用する":"Apply",datasetChoiceCanApply(data,candidate),false);

            const auto* type=datasetInUse(data,view.id)?datasetWordbookType(view,candidate):view.info.language;
            constexpr auto role=TextRole::Ascii8x16;
            constexpr int right=SettingsLayout::ValueRight;
            constexpr int y=SettingsLayout::FirstRowY+SettingsLayout::RowStep*DatasetWordbook;
            datasetSingleLine(type[0]?type:"--",false,line,sizeof(line),136);
            painter.drawText(right-PixelFont::width(line,role),y,line,role,
                !wordbook_editable?TFT_DARKGREY:changed?TFT_YELLOW:TFT_CYAN);
        } else if (content.page==SettingsPage::DatasetDetail && view.detail) {
            const DatasetDetailLayout layout(view,japanese);
            const unsigned first=model.datasetDetailFirstRow();
            const auto rows=layout.count();
            std::snprintf(line,sizeof(line),"%u/%u",first+1,rows);
            painter.valueText(80,gps_header::TitleRight,SettingsLayout::HeaderTextY,line,TFT_LIGHTGREY);
            for (unsigned n=0;n<SettingsLayout::VisibleRows && first+n<rows;++n) {
                const int y=SettingsLayout::FirstRowY+n*SettingsLayout::RowStep;
                line[0]=0;
                const auto row=layout.row(first+n,line,sizeof(line));
                const bool heading=row.kind==DatasetInfoRowKind::Heading;
                const auto color=heading?TFT_LIGHTGREY:TFT_WHITE;
                if (row.kind==DatasetInfoRowKind::Text) {
                    item(DatasetDetailLayout::TextX,y,line,color);
                } else if (row.kind==DatasetInfoRowKind::Wordbook) {
                    constexpr auto x=DatasetDetailLayout::FieldX;
                    datasetSingleLine(row.label,false,line,sizeof(line),SettingsLayout::ValueRight-x);
                    painter.drawText(x,y,line,TextRole::Ascii8x16,color);
                } else {
                    const int x=heading ? DatasetDetailLayout::HeadingX :
                        row.nested ? DatasetDetailLayout::NestedFieldX : DatasetDetailLayout::FieldX;
                    item(x,y,row.label,color);
                    if (line[0]) {
                        const auto role=row.local_value ? item_role : TextRole::Ascii8x16;
                        painter.drawText(SettingsLayout::ValueRight-PixelFont::width(line,role),y,line,role,color);
                    }
                }
            }
        }
    } else if (content.page == SettingsPage::DatasetCache) {
        painter.canvas().fillRect(0,0,240,SettingsLayout::HeaderBottom,TFT_BLACK);
        painter.text(4,SettingsLayout::HeaderTextY,"CACHE");
        if(data.datasets().loading) return;
        const bool enabled=datasetCacheBlock(data)==DatasetError::None && data.datasets().detail;
        for(unsigned row=0;row<DatasetCacheRows;++row) {
            const bool selected=row==content.selected_setting;
            const auto color=!enabled?TFT_DARKGREY:selected?TFT_CYAN:TFT_WHITE;
            const int y=SettingsLayout::FirstRowY+row*SettingsLayout::RowStep;
            if(selected)item(4,y,">",color);
            item(20,y,datasetCacheLabel(row,japanese),color);
        }
    } else if (content.page == SettingsPage::DatasetIndex) {
        const auto& view=data.datasets();const auto& progress=view.progress;
        const bool pending=content.action.kind==ActionKind::Dataset;
        const bool verifying=pending?content.action.dataset_action==DatasetAction::VerifyIndex:view.purpose==DatasetPurpose::Verify;
        painter.canvas().fillRect(0,0,240,SettingsLayout::HeaderBottom,TFT_BLACK);
        painter.text(4,SettingsLayout::HeaderTextY,verifying?"VERIFY CACHE":"REBUILD CACHE");
        std::snprintf(line,sizeof(line),"TARGET %s / ALL LANGUAGES",view.id.c_str());painter.text(4,26,line,TFT_LIGHTGREY);
        if (view.applying) {
            item(4,43,view.purpose==DatasetPurpose::Verify?(japanese?"検証中です":"Verifying..."):(japanese?"再生成中です":"Rebuilding..."),TFT_YELLOW);
            item(4,64,indexPhaseText(progress.phase,japanese));
            painter.canvas().drawRect(4,87,232,12,TFT_LIGHTGREY);
            painter.canvas().fillRect(6,89,228*progress.percent/100,8,TFT_GREEN);
        }
        if (!pending && (view.applying || view.error==DatasetError::None)) {
            std::snprintf(line,sizeof(line),"%s %u%%  %lu.%03lus",progress.language,progress.percent,
                static_cast<unsigned long>(progress.elapsed_ms/1000),static_cast<unsigned long>(progress.elapsed_ms%1000));painter.text(4,105,line);
        }
    }
}

void GpsClockScreen::draw(ScreenPainter& painter, const GpsUiModel& model, const UiSnapshot& content, const Settings& settings) {
    const bool japanese=settings.language==UiLanguage::Japanese;
    const auto& data=model.data();
    const bool startup=model.clockPrompt();
    const char* hint=clockAcquisitionHint(data.clock_acquire);
    if (!hint) hint=startup?"TIME REQUIRED":"SECONDS = 00";
    drawClockEntry(painter,model.clockEditor(),content.selected_setting,japanese,clockGpsLabel(japanese),hint,startup);
}

void SettingsScreen::draw(ScreenPainter& painter, const GpsUiModel& model, const UiSnapshot& content, const Settings& settings) {
    const auto& data = model.data();
    const auto language = settings.language;
    const bool japanese = language == UiLanguage::Japanese;
    const auto item_role = japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    auto item = [&](int x,int y,const char* value,uint16_t color=TFT_WHITE) {
        painter.drawText(x,y,value,item_role,color);
    };
    char line[64];
    auto notice = [&](const char* value, uint16_t color = TFT_LIGHTGREY) {
        painter.canvas().fillRect(0,106,240,12,TFT_BLACK);
        painter.text(4,108,value,color);
    };
    const char* title = model.cardInfo() ? "CARD INFO" :
                        content.page == SettingsPage::Root ? (data.boot.maintenance ? "MAINTENANCE" : "SETTINGS") :
                        content.page == SettingsPage::Operation ? "OPERATION" :
                        content.page == SettingsPage::Clock ? "SET CLOCK" :
                        content.page == SettingsPage::System ? "SYSTEM" :
                        content.page == SettingsPage::Storage ? "STORAGE" :
                        content.page == SettingsPage::Alarm ? "ALERTS" :
                        content.page == SettingsPage::Reset ? "RESET" :
                        content.page == SettingsPage::About ? "ABOUT" : "LICENSES";
    auto label = [&](SettingsLabel id) { return settingsLabel(language, id); };
    if (!isDatasetSettingsPage(content.page))
        painter.text(4, SettingsLayout::HeaderTextY, title, TFT_LIGHTGREY);
    if(content.page==SettingsPage::Alarm) {
        const auto first=SettingsLayout::firstVisible(content.selected_setting,AlarmRows);
        for(unsigned visible=0;visible<SettingsLayout::VisibleRows && first+visible<AlarmRows;++visible) {
            const auto row=first+visible;const int y=SettingsLayout::FirstRowY+visible*SettingsLayout::RowStep;
            const bool selected=row==content.selected_setting;
            const bool enabled=alarmSettingEnabled(data,row);
            const auto color=!enabled?TFT_DARKGREY:selected?(model.editDirty()?TFT_YELLOW:TFT_CYAN):TFT_WHITE;
            item(4,y,selected?">":" ",TFT_CYAN);item(SettingsLayout::LabelX,y,alarmLabel(row,japanese),color);
            char value[32];alarmValueText(row,selected&&model.editing()?model.editValue():alarmValue(settings.alert,row),japanese,value,sizeof(value));
            // Keep long English choices from crossing the field label.
            painter.drawText(SettingsLayout::ValueRight-PixelFont::width(value,item_role),y,value,item_role,!enabled?TFT_DARKGREY:selected&&model.editDirty()?TFT_YELLOW:TFT_CYAN);
        }
        if(data.storage.nvs_error)notice("NVS ERROR / ALERT OFF",TFT_RED);
        else if(data.storage.busy)notice("STORAGE BUSY");
        return;
    }
    if (content.page == SettingsPage::Licenses) {
        std::snprintf(line,sizeof(line),"%lu/%lu",static_cast<unsigned long>(model.licenseOffset()+1),static_cast<unsigned long>(licenseLineCount()));
        painter.valueText(80,gps_header::TitleRight,SettingsLayout::HeaderTextY,line,TFT_LIGHTGREY);
    }
    if (isDatasetSettingsPage(content.page)) {
        DatasetSettingsScreen::draw(painter, model, content, settings);
    } else if (model.cardInfo()) {
        if (data.storage.card_state == CardState::Mounted)
            std::snprintf(line, sizeof(line), "FAT%u %s", data.storage.fat_type, settingsCardState(language, data.storage.card_state));
        else if (data.storage.fat_type)
            std::snprintf(line, sizeof(line), "FAT%u %s", data.storage.fat_type, label(SettingsLabel::Unsupported));
        else std::snprintf(line, sizeof(line), "%s", settingsCardState(language, data.storage.card_state));
        item(4, 27, line, data.storage.card_state == CardState::Mounted ? TFT_GREEN : TFT_YELLOW);
        constexpr double GiB = 1024.0 * 1024.0 * 1024.0;
        std::snprintf(line, sizeof(line), "%s %.1fG", label(SettingsLabel::CardSize), data.storage.card_bytes / GiB); item(4, 47, line);
        std::snprintf(line, sizeof(line), "%s %.1fG", label(SettingsLabel::Total), data.storage.total_bytes / GiB); item(4, 67, line);
        std::snprintf(line, sizeof(line), "%s %.1fG", label(SettingsLabel::Free), data.storage.free_bytes / GiB); item(4, 87, line);
    } else if (content.page == SettingsPage::Root) {
        const unsigned first = SettingsLayout::firstVisible(content.selected_setting, SettingsRootCount);
        for (unsigned visible = 0; visible < SettingsLayout::VisibleRows && first + visible < SettingsRootCount; ++visible) {
            const unsigned row = first + visible;
            const int y = SettingsLayout::FirstRowY + visible * SettingsLayout::RowStep;
            const bool enabled=row!=settingsRootIndex(SettingsRootItem::Dataset) ||
                (!data.storage.busy && !data.datasets().applying);
            const auto color = !enabled ? TFT_DARKGREY : row == content.selected_setting ? TFT_CYAN : TFT_WHITE;
            item(4, y, row == content.selected_setting ? ">" : " ", color);
            item(20, y, settingsRootLabel(language, row), color);
            painter.childMarker(y,color);

        }
        std::snprintf(line, sizeof(line), "%u/%u", content.selected_setting + 1u, SettingsRootCount);
        painter.text(4, LivePlaceLayout::LogY, line);
    } else if (content.page == SettingsPage::System) {
        const uint8_t usb = model.editing() ? model.editValue() : model.systemUsbMode();
        for (unsigned row = 0; row < SettingsSystemCount; ++row) {
            const int y = SettingsLayout::FirstRowY + row * SettingsLayout::RowStep;
            const bool selected = row == content.selected_setting;
            const bool enabled=systemSettingEnabled(data,model.systemUsbMode(),row);
            const auto color = !enabled ? TFT_DARKGREY : selected ? (model.editDirty()?TFT_YELLOW:TFT_CYAN) : TFT_WHITE;
            item(4,y,selected ? ">" : " ",color);
            item(SettingsLayout::LabelX,y,settingsSystemLabel(language,row),color);
            if(row==SettingsSystemResetRow)painter.childMarker(y,color);
            if (row < 2) {
                const char* value = row == 0 ? settingsModeValue(language,usb) : "MESH";
                painter.drawText(SettingsLayout::ValueRight-PixelFont::width(value,item_role),y,value,item_role,!enabled?TFT_DARKGREY:selected&&model.editDirty()?TFT_YELLOW:TFT_CYAN);
            }
        }
    } else if (content.page == SettingsPage::Clock) {
        GpsClockScreen::draw(painter, model, content, settings);
    } else if (content.page == SettingsPage::Operation) {
        const unsigned first = SettingsLayout::firstVisible(content.selected_setting, OperationRowCount);
        for (unsigned visible = 0; visible < SettingsLayout::VisibleRows && first + visible < OperationRowCount; ++visible) {
            const unsigned row = first + visible;
            const unsigned setting = operationSettingIndex(row);
            const int y = SettingsLayout::FirstRowY + visible * SettingsLayout::RowStep;
            const bool selected = row == content.selected_setting;
            const bool enabled=operationSettingEnabled(data,row);
            const uint16_t color = !enabled ? TFT_DARKGREY : selected ? (model.editDirty()?TFT_YELLOW:TFT_CYAN) : TFT_WHITE;
            item(4, y, selected ? ">" : " ", TFT_CYAN);
            item(SettingsLayout::LabelX, y, settingsOperationLabel(language, row), color);
            if(row==OperationRowCount-1)painter.childMarker(y,color);
            if(setting!=static_cast<unsigned>(SettingId::Count)) {
                char value[24];
                settingsValueText(language, setting, selected && model.editing() ? model.editValue() : settingValue(settings, setting), value, sizeof(value));
                const auto value_role = setting == static_cast<unsigned>(SettingId::Language) || setting == static_cast<unsigned>(SettingId::UtcOffset) || setting == static_cast<unsigned>(SettingId::ClockMode) ? TextRole::Ascii8x16 : item_role;
                painter.drawText(SettingsLayout::ValueRight - PixelFont::width(value, value_role), y, value, value_role, !enabled?color:selected&&model.editDirty()?TFT_YELLOW:TFT_CYAN);
            }
        }
        std::snprintf(line, sizeof(line), "%u/%u", content.selected_setting + 1u, OperationRowCount);
        painter.text(4, LivePlaceLayout::LogY, line, TFT_WHITE);
    } else if (content.page == SettingsPage::Storage) {
        const unsigned first=SettingsLayout::firstVisible(content.selected_setting,SettingsStorageCount);
        for (unsigned row = first; row < first+SettingsLayout::VisibleRows && row<SettingsStorageCount; ++row) {
            const int y = SettingsLayout::FirstRowY + (row-first) * SettingsLayout::RowStep;
            item(4, y, row == content.selected_setting ? ">" : " ", TFT_CYAN);
            item(20, y, settingsStorageLabel(language, row), row == content.selected_setting ? TFT_CYAN : TFT_WHITE);
            if(row==0)painter.childMarker(y,data.storage.busy?TFT_DARKGREY:row==content.selected_setting?TFT_CYAN:TFT_WHITE);
        }
    } else if (content.page == SettingsPage::About) {
        painter.drawText(4, 27, ProductName, TextRole::Ascii8x16, TFT_WHITE);
        std::snprintf(line, sizeof(line), "VERSION %s", ApplicationVersion);
        painter.drawText(4, 47, line, TextRole::Ascii8x16, TFT_CYAN);
        std::snprintf(line, sizeof(line), "BUILD %s", BuildDate); painter.text(4, 69, line);
        std::snprintf(line, sizeof(line), "      %s", BuildTime); painter.text(4, 79, line);
        std::snprintf(line, sizeof(line), "GIT %s%s", BuildGitRevision, buildGitSuffix());
        painter.drawText(4, 97, line, TextRole::Ascii8x16, TFT_LIGHTGREY);
    } else if (content.page == SettingsPage::Reset) {
        item(4, 27, ">", TFT_CYAN);
        item(20, 27, label(SettingsLabel::ResetAction), TFT_CYAN);
        item(4, 57, label(SettingsLabel::ResetScope), TFT_LIGHTGREY);
        item(4, 87, label(SettingsLabel::KeepSd), TFT_LIGHTGREY);
    } else {
        for (unsigned row = 0; row < SettingsLayout::LicenseRows; ++row) {
            painter.text(4, SettingsLayout::FirstRowY + row * SettingsLayout::LicenseRowStep,
                 licenseLine(model.licenseOffset() + row));
        }
    }
    if (content.page==SettingsPage::Clock && data.message[0]) {
        painter.canvas().fillRect(0,106,240,12,TFT_BLACK);
        painter.text(4,108,settingsMessage(language,data.message),TFT_YELLOW);
    } else if (!model.confirming() && showsSettingsStatus(content.page)) {
        const bool settings_error = data.storage.settings_state == SettingsState::Unavailable ||
                                    data.storage.settings_state == SettingsState::Invalid;
        if (data.storage.busy || data.message[0] || settings_error) painter.canvas().fillRect(0, 106, 240, 12, TFT_BLACK);
        if (data.storage.busy) painter.text(4, 108, label(SettingsLabel::Working), TFT_YELLOW);
        else if (data.message[0]) painter.text(4, 108, settingsMessage(language, data.message), TFT_YELLOW);
        else if (settings_error) painter.text(4, 108, label(SettingsLabel::Error), TFT_RED);
    }
}

// Native 8x8 arrow cells; no scaled glyphs or font-dependent Unicode arrows.

}  // namespace geoputer
