#include "GpsUiScreens.h"
#include "ScreenPainter.h"
#include "ShortcutRenderer.h"
#include "SettingsLayout.h"
#include "CommonSettingsLayout.h"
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
            constexpr auto role=TextRole::Ascii8x16;
            auto row=[&](DatasetChoiceRow entry,const char* name,bool enabled,bool child,bool dirty=false) {
                const int y=SettingsLayout::FirstRowY+SettingsLayout::RowStep*entry;
                const auto color=!enabled?TFT_DARKGREY:selected==entry?(dirty?TFT_YELLOW:TFT_CYAN):TFT_WHITE;
                if(selected==entry)painter.drawText(4,y,">",role,color);
                painter.drawText(SettingsLayout::LabelX,y,name,role,color);
                if(child)painter.childMarker(y,color);
            };
            row(DatasetInformation,japanese?"データ情報":"Data info",true,true);
            row(DatasetWordbook,japanese?"辞書":"Wordbook",wordbook_editable,false,changed);
            row(DatasetCacheMenu,japanese?"キャッシュ操作":"Cache operations",datasetCacheBlock(data)==DatasetError::None,true);
            row(DatasetApply,japanese?"適用する":"Apply",datasetChoiceCanApply(data,candidate),false);

            const auto* type=datasetInUse(data,view.id)?datasetWordbookType(view,candidate):view.info.language;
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
            if(selected)painter.drawText(4,y,">",TextRole::Ascii8x16,color);
            painter.drawText(20,y,datasetCacheLabel(row,japanese),TextRole::Ascii8x16,color);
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
    const auto information_role = japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    const auto item_role = model.cardInfo() ? information_role : TextRole::Ascii8x16;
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
    } else if (content.page == SettingsPage::Root || content.page == SettingsPage::System ||
               content.page == SettingsPage::Operation) {
        const auto enabled = [&](unsigned row) {
            if (content.page == SettingsPage::System) return systemSettingEnabled(data,row);
            if (content.page == SettingsPage::Operation) return operationSettingEnabled(data,row);
            return row != settingsRootIndex(SettingsRootItem::Dataset) ||
                   (!data.storage.busy && !data.datasets().applying);
        };
        const auto value = [&](unsigned row) {
            if (content.page == SettingsPage::System) return model.systemSettingValue(row);
            return row == content.selected_setting && model.editing() ? model.editValue() :
                   settingValue(settings,operationSettingIndex(row));
        };
        drawCommonSettingsRows(painter,content.page,language,content.selected_setting,model.editDirty(),enabled,value);
    } else if (content.page == SettingsPage::Clock) {
        GpsClockScreen::draw(painter, model, content, settings);
    } else if (content.page == SettingsPage::Storage) {
        const unsigned first=SettingsLayout::firstVisible(content.selected_setting,SettingsStorageCount);
        for (unsigned row = first; row < first+SettingsLayout::VisibleRows && row<SettingsStorageCount; ++row) {
            const int y = SettingsLayout::FirstRowY + (row-first) * SettingsLayout::RowStep;
            item(4, y, row == content.selected_setting ? ">" : " ", TFT_CYAN);
            item(20, y, settingsStorageLabel(language, row), row == content.selected_setting ? TFT_CYAN : TFT_WHITE);
            if(row==0)painter.childMarker(y,data.storage.busy?TFT_DARKGREY:row==content.selected_setting?TFT_CYAN:TFT_WHITE);
        }
    } else if (content.page == SettingsPage::About) {
        drawSettingsAbout(painter);
    } else if (content.page == SettingsPage::Reset) {
        item(4, 27, ">", TFT_CYAN);
        item(20, 27, label(SettingsLabel::ResetAction), TFT_CYAN);
        painter.drawText(4,57,label(SettingsLabel::ResetScope),information_role,TFT_LIGHTGREY);
        painter.drawText(4,87,label(SettingsLabel::KeepSd),information_role,TFT_LIGHTGREY);
    } else {
        drawSettingsLicenses(painter,model.licenseOffset(),gps_header::TitleRight);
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
