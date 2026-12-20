// Static labels use MaChML on GitHub Pages. These strings are rendered by the
// running UI and follow the same document locale.
const english = {
  "受信待ち": "Waiting for GPS",
  "受信なし": "No GPS data",
  "測位待ち": "Waiting for a fix",
  "測位済み": "GPS fix",
  "利用不可": "Unavailable",
  "端末が処理中です": "Device busy",
  "機能を利用できません": "Feature unavailable",
  "データセットを利用できません": "Mapset unavailable",
  "対象が変更されました。情報を読み直してください": "The item changed. Reload its details.",
  "対象が見つかりません": "Item not found",
  "現在の状態では操作できません": "Action unavailable in this state",
  "SDの読出しまたは書込みに失敗しました": "Could not read or write the SD card",
  "BLE接続が終了しました。端末を使うには再接続してください。": "Bluetooth disconnected. Reconnect to use the device.",
  "地図の範囲外": "Outside map coverage",
  "地名がありません": "No place name",
  "地名を確認中": "Looking up place name",
  "確認中": "Checking",
  "なし": "Absent",
  "利用可": "Ready",
  "未マウント": "Unmounted",
  "非対応": "Unsupported",
  "エラー": "Error",
  "要初期化": "Setup required",
  "本体にPINが表示されたら入力してください。": "Enter the PIN if one appears on the device.",
  "接続中": "Connecting",
  "BLEサービスを取得中": "Discovering BLE services",
  "通信を確認中": "Checking NUS communication",
  "接続をキャンセル": "Cancel connection",
  "切断": "Disconnect",
  "BLEサービスの取得がタイムアウトしました。": "BLE service discovery timed out.",
  "NUSからの応答がタイムアウトしました。": "The NUS response timed out.",
  "未接続": "Disconnected",
  "サンプルデータ": "Sample data",
  "電池 ": "Battery ",
  "電池 —": "Battery —",
  "地名なし": "No place name",
  "端末を接続してください": "Connect a device",
  "記録 ": "Recording ",
  " / 保存 ": " / Saved ",
  " 点": " points",
  "記録 —": "Recording —",
  "受信": "Reception",
  "GPS時刻": "GPS time",
  "最終受信から": "Last received",
  " 秒": " s",
  "記録時間": "Duration",
  "保存": "Saved",
  "欠落": "Dropped",
  "ファイル": "File",
  "記録エラー": "Recording error",
  "一時停止": "Pause",
  "再生": "Play",
  "ファーム": "Firmware",
  "通知上限": "Notification limit",
  "接続間隔": "Connection interval",
  "記録周期": "Logging interval",
  "SD保存周期": "SD flush interval",
  "時刻同期": "Time sync",
  "手動": "Manual",
  "UTC差": "UTC offset",
  " 時間": " h",
  "名称": "Name",
  "識別名": "Mapset ID",
  "辞書": "Wordbook",
  "利用可能な辞書": "Available Wordbooks",
  "この画面にはNUS API 4のファームが必要です。": "This page requires firmware with NUS API 4.",
  "記録を停止し、保存しますか？": "Stop recording and save the log?",
  "地図を取得中…": "Loading map…",
  "地図の受信が途中で終了しました。": "Map transfer ended early.",
  " セル · ": " cells · ",
  "使用中": "In use",
  "ページ ": "Page ",
  "ファイルがありません": "No files",
  "SDまたは接続の状態を確認してください": "Check the SD card or connection",
  "記録件数": "Points",
  "サイズ": "Size",
  "更新日時": "Modified",
  "読出し": "Read access",
  "日時": "Date and time",
  "ダウンロードのサイズが一致しません。": "Download size does not match.",
  "ファイルを最後まで受信できませんでした。": "The file transfer ended early.",
  "取得完了 · ": "Downloaded · ",
  "Geoputerを再起動しますか？": "Restart Geoputer?",
  "再起動を受け付けました。端末の起動後に接続してください。": "Restart accepted. Reconnect when the device has started.",
};

export const locale = () => document.documentElement.lang === "en" ? "en" : "ja";
export const t = ja => locale() === "en" ? (english[ja] ?? ja) : ja;

export function bindLocale(onChange) {
  window.addEventListener("machml:localechange", onChange);
  if (window.GaluchatLocale) return;
  // The standalone developer UI can also run without the Pages checkout.
  const options = document.querySelectorAll("[data-machml-locale]");
  for (const button of options) {
    button.addEventListener("click", () => {
      document.documentElement.lang = button.dataset.machmlLocale;
      const lang = locale();
      for (const element of document.querySelectorAll("ml-text")) element.textContent = element.getAttribute(lang);
      for (const element of document.querySelectorAll("[data-aria-ja][data-aria-en]"))
        element.setAttribute("aria-label", element.getAttribute("data-aria-" + lang));
      for (const option of options) option.setAttribute("aria-pressed", String(option.dataset.machmlLocale === lang));
      onChange();
    });
  }
}
