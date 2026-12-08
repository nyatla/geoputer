#include "SettingsText.h"
#include <cstdio>
#include <cstring>

namespace geoputer {
namespace {
struct Translation { const char* japanese; const char* english; };
const char* select(UiLanguage language, const Translation& text) {
    return language == UiLanguage::English ? text.english : text.japanese;
}
template <size_t N>
const char* at(UiLanguage language, const Translation (&table)[N], unsigned row) {
    return row < N ? select(language, table[row]) : "--";
}
}

const char* settingsRootLabel(UiLanguage language, unsigned row) {
    static const Translation values[] = {{"動作設定", "Operation"}, {"システム設定", "System settings"}, {"アラート", "Alerts"}, {"データセット", "Datasets"}, {"ストレージ操作", "Storage"},
        {"バージョン情報", "About"}, {"ライセンス情報", "Licenses"}};
    return at(language, values, row);
}
const char* settingsModeValue(UiLanguage language, uint8_t usb) {
    return usb==3 ? "BLE" : usb==2 ? "Wi-Fi" : usb ? "USB" : language == UiLanguage::Japanese ? "GPSロガー" : "GPS logger";
}
const char* settingsSystemLabel(UiLanguage language, unsigned row) {
    static const Translation values[] = {{"モード", "Mode"}, {"GPS接続", "GPS source"},
        {"保存して再起動", "Save and restart"}, {"初期化", "Reset"}};
    return at(language, values, row);
}
const char* systemModeBlockText(const UiData& data, bool changed, UiLanguage language) {
    const bool ja = language == UiLanguage::Japanese;
    if (!loggerStopped(data.recording, data.storage.log)) return ja ? "先に記録を停止" : "Stop logger first";
    if (data.storage.busy || data.datasets().loading || data.datasets().applying) return ja ? "処理中です" : "Storage busy";
    if (data.storage.settings_state == SettingsState::Unavailable) return ja ? "設定を保存できません" : "Settings unavailable";
    if (!changed) return ja ? "変更はありません" : "No changes";
    return "";
}
const char* settingsOperationLabel(UiLanguage language, unsigned row) {
    static const Translation values[] = {{"表示言語", "Language"}, {"記録間隔", "Log interval"},
        {"SD保存間隔", "SD flush interval"}, {"消灯時間", "Screen timeout"}, {"明るさ", "Brightness"},
        {"省電力", "Power saving"}, {"タイムゾーン", "Time zone"},
        {"時計同期", "Clock sync"}, {"時刻を設定", "Set clock"}};
    return row < OperationRowCount ? at(language, values, row) : "--";
}
const char* settingsStorageLabel(UiLanguage language, unsigned row) {
    static const Translation values[] = {{"カード情報", "Card information"}, {"再マウント", "Remount"},
        {"安全な取り外し", "Safely remove"}, {"FAT32フォーマット", "Format as FAT32"}};
    return at(language, values, row);
}
const char* settingsLabel(UiLanguage language, SettingsLabel label) {
    static const Translation values[] = {{"FAT32初期化?", "Format as FAT32?"}, {"設定を初期化?", "Restore defaults?"},
        {"M5Launcherも消去", "Erase all SD files"}, {"Geoputer設定のみ", "Geoputer settings only"},
        {"SDデータは保持", "Keep SD data"}, {"取消", "Cancel"}, {"実行", "Confirm"},
        {"設定を初期値に戻す", "Restore defaults"}, {"カード容量", "Card size"}, {"総容量", "Total"},
        {"空き容量", "Free"}, {"非対応", "UNSUPPORTED"}, {"処理中です", "STORAGE WORKING..."},
        {"設定エラー", "SETTINGS ERROR"}};
    return at(language, values, static_cast<unsigned>(label));
}
const char* settingsCardState(UiLanguage language, CardState state) {
    static const Translation values[] = {{"確認中", "WAITING"}, {"カードなし", "NO CARD"},
        {"接続済", "MOUNTED"}, {"取外し可能", "SAFE TO REMOVE"}, {"FAT32が必要", "FAT32 REQUIRED"},
        {"SD異常", "SD ERROR"}, {"初期構成が必要", "SETUP REQUIRED"}};
    return at(language, values, static_cast<unsigned>(state));
}
const char* settingsMessage(UiLanguage language, const char* message) {
    if (language != UiLanguage::Japanese) return message;
    static const Translation values[] = {{"設定を保存しました", "SETTINGS SAVED"},
        {"時刻を設定しました", "CLOCK SET"},
        {"設定エラー", "SETTINGS ERROR"}, {"SD操作に失敗", "SD OPERATION FAILED"},
        {"取り外し可能です", "SAFE TO REMOVE SD"}, {"FAT32初期化完了", "FAT32 FORMAT COMPLETE"},
        {"SD接続完了", "SD MOUNTED"}, {"処理中です", "STORAGE BUSY"},
        {"設定を変更できません", "SETTING NOT AVAILABLE"}, {"先に記録を停止", "STOP LOGGER FIRST"},
        {"SD操作が不正です", "INVALID SD OPERATION"}, {"設定を保存できません", "SETTINGS SAVE REJECTED"},
        {"SD操作を開始できません", "SD OPERATION REJECTED"}, {"設定を保存中", "SAVING SETTINGS..."},
        {"SD処理中", "SD WORKING..."}, {"ストレージ使用不可", "STORAGE UNAVAILABLE"},
        {"動作モード変更失敗", "MODE SWITCH FAILED"}, {"動作モード切替不可", "MODE SWITCH REJECTED"},
        {"SDの準備に失敗しました", "SD SETUP FAILED"}, {"GPSを利用できません", "GPS UNAVAILABLE"},
        {"GPS時刻を取得できません", "GPS TIMEOUT"}, {"タイムゾーンを保存できません", "TIME ZONE SAVE FAILED"},
        {"時刻の入力候補を保存できません", "CLOCK PRESET NOT SAVED"}, {"日時を確認してください", "INVALID TIME"},
        {"GPSの操作に失敗しました", "GPS CONTROL FAILED"}, {"有効な時刻が必要です", "TIME INVALID"},
        {"操作に失敗しました", "OPERATION FAILED"}, {"書き出しを開始できません", "EXPORT UNAVAILABLE"},
        {"書き出しに失敗しました", "Export failed"},
        {"SDの読み出しに失敗しました", "SD READ FAILED"}, {"ログ名が不正です", "INVALID LOG NAME"},
        {"ログのヘッダーが不正です", "INVALID LOG HEADER"}, {"未対応のログ形式です", "UNSUPPORTED LOG FORMAT"},
        {"ログの記録データが破損しています", "RECORD CRC / DATA ERROR"},
        {"記録範囲が不正です", "INVALID RECORD RANGE"}, {"ファイルが変更されました", "FILE CHANGED; RELOAD"},
        {"SDカードが利用できません", "SD NOT AVAILABLE"}, {"保存に失敗し読み出しを中止しました", "SAVE FAILED; READ CANCELLED"},
        {"ログは使用中です", "LOG IS IN USE"}, {"削除が確定していません", "DELETE NOT CONFIRMED"},
        {"ログを削除できません", "SD DELETE FAILED"}, {"ログが見つかりません", "LOG FILE NOT FOUND"},
        {"ログ末尾が不完全です", "INCOMPLETE LOG TAIL"}, {"ログに測位点がありません", "LOG HAS NO POINTS"},
        {"出力ファイルは既にあります", "OUTPUT ALREADY EXISTS"}, {"PCで部分ファイルを削除してください", "REMOVE STALE .PART ON PC"},
        {"SDへの書き込みに失敗しました", "SD WRITE / SYNC FAILED"}, {"出力フォルダを準備できません", "EXPORT DIRECTORY ERROR"},
        {"FAT32のファイル容量を超えます", "EXPORT EXCEEDS FAT32 LIMIT"}, {"ログ時刻が範囲外です", "LOG TIME OUT OF RANGE"},
        {"USBを再接続できません", "USB REPUBLISH FAILED"}, {"ファイルを閉じられません", "FILE CLOSE FAILED"},
        {"メモリが不足しています", "NOT ENOUGH MEMORY"}, {"音声を利用できません", "AUDIO UNAVAILABLE"},
        {"SDの書き込み待ちが満杯です", "SD BUFFER FULL"}, {"SDへの書き込みに失敗しました", "SD WRITE FAILED"},
        {"ログの容量上限に達しました", "SD FILE LIMIT"}, {"ログは作成済みです", "LOG SESSION EXISTS"},
        {"ログの処理中です", "LOG SESSION BUSY"}, {"ログの要求が不正です", "INVALID LOG REQUEST"},
        {"ログ操作に失敗しました", "LOG ERROR"}, {"読み出しを中止しました", "CANCELLED"},
        {"ログを読み込めません", "LOG READ ERROR"}};
    for (const auto& value : values) if (std::strcmp(message, value.english) == 0) return value.japanese;
    return message;
}
void settingsValueText(UiLanguage language, unsigned row, uint8_t choice, char* out, size_t size) {
    if (choice >= settingChoices(row)) { std::snprintf(out, size, "--"); return; }
    switch (static_cast<SettingId>(row)) {
        case SettingId::Language: std::snprintf(out, size, "%s", choice ? "English" : "日本語"); break;
        case SettingId::LogInterval: case SettingId::FlushInterval: case SettingId::ScreenTimeout: {
            const auto seconds = row == static_cast<unsigned>(SettingId::LogInterval) ? LogIntervals[choice] :
                row == static_cast<unsigned>(SettingId::FlushInterval) ? FlushIntervals[choice] : ScreenTimeouts[choice];
            if (row == static_cast<unsigned>(SettingId::ScreenTimeout) && !seconds)
                std::snprintf(out, size, "%s", language == UiLanguage::English ? "Never" : "消灯しない");
            else std::snprintf(out, size, language == UiLanguage::English ? "%u s" : "%u秒", seconds);
            break;
        }
        case SettingId::Brightness: std::snprintf(out, size, "%u%%", Brightnesses[choice]); break;
        case SettingId::Dataset:
            if(choice) std::snprintf(out, size, "%s", language == UiLanguage::English ? "Selected" : "選択中");
            else std::snprintf(out, size, "%s", language == UiLanguage::English ? "None" : "未選択");
            break;
        case SettingId::PowerSaving: {
            static constexpr const char* ja[]={"しない","通常","最大限"};
            static constexpr const char* en[]={"Off","Normal","Maximum"};
            std::snprintf(out,size,"%s",language==UiLanguage::Japanese?ja[choice]:en[choice]);break;
        }
        case SettingId::GpsMode: std::snprintf(out, size, "%s", choice ?
            (language == UiLanguage::English ? "External" : "外付け") :
            (language == UiLanguage::English ? "Mesh Kit" : "MESH")); break;
        case SettingId::UtcOffset: {
            const int hours=int(choice)-12;
            std::snprintf(out,size,"UTC%c%02d:00",hours<0?'-':'+',hours<0?-hours:hours);
            break;
        }
        case SettingId::ClockMode: std::snprintf(out,size,"%s",choice==0?
            (language==UiLanguage::Japanese?"GPS":"GPS"):
            (language==UiLanguage::Japanese?"手動":"Manual"));break;
        case SettingId::AlertVolume: case SettingId::Count: std::snprintf(out, size, "--"); break;
    }
}

}  // namespace geoputer
