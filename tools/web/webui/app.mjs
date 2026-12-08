import { NUS, NusClient } from "../nus.mjs";
import { BoundaryMap } from "./map.mjs";

const $ = id => document.getElementById(id);
const buttons = selector => [...document.querySelectorAll(selector)];
const format = new Intl.NumberFormat("ja-JP");
const views = ["live", "map", "gps", "logs", "settings"];
const gpsStates = { waiting: "受信待ち", no_data: "受信なし", no_fix: "測位待ち", fix: "測位済み", unavailable: "利用不可" };
const logStates = { stopped: "STOP", starting: "WAIT", recording: "REC", paused: "PAUSE", stopping: "SAVE" };
const errors = {
  busy: "端末が処理中です", unavailable: "機能を利用できません", dataset_unavailable: "データセットを利用できません",
  stale_state: "対象が変更されました。情報を読み直してください", not_found: "対象が見つかりません",
  invalid_state: "現在の状態では操作できません", io_error: "SDの読出しまたは書込みに失敗しました",
};
const nav = buttons("[data-view]");
const record = buttons("[data-record]");
const archiveSteps = buttons("[data-step]");
const state = {};
const revisions = {};
const archive = { pages: [null], files: [], next: null, file: null, index: null, point: null };
const liveMap = new BoundaryMap($("map-canvas"));
const historyMap = new BoundaryMap($("history-canvas"));
let activeView = "live", deviceName = "", online = false, working = false, serial = 0;
let info = null, config = null, dataset = null, subscription = null, startingSubscription = null;
let playing = false, timer = null, historyVisible = false, mapAttempt = 0, clockAt = 0;

const client = new NusClient(navigator.bluetooth, {
  onMessage(message) {
    if (message.id === startingSubscription && startingSubscription !== null && message.result) {
      subscription = message.result.subscription;
      mergeState(message.result.state, message.result.revision);
    } else if (message.event && subscription !== null && message.subscription === subscription) {
      mergeState(message.data, message.data.revision);
    }
  },
  onDisconnect() {
    reset();
    notice("BLE接続が終了しました。端末を使うには再接続してください。");
  },
  onError(error) { notice(error.message); },
});

function notice(text = "") {
  $("notice").textContent = text;
  $("notice").hidden = !text;
}

const supported = name => online && info?.capabilities.includes(name);
const measurement = (value, divisor, digits, unit = "") => Number.isFinite(value)
  ? (value / divisor).toFixed(digits) + unit : "—";
const integer = value => Number.isFinite(value) ? format.format(value) : "—";
const coordinate = value => measurement(value, 1e7, 6);
const speed = value => measurement(value, 1000 / 3.6, 1, " km/h");
const time = (ms, date = false) => {
  if (!Number.isFinite(ms)) return "—";
  const local = new Date(ms + (state.system?.timezone ?? 0) * 60000);
  const iso = local.toISOString();
  return date ? iso.slice(0, 10) + " " + iso.slice(11, 19) : iso.slice(11, 19);
};
const duration = ms => Number.isFinite(ms)
  ? [Math.floor(ms / 3600000), Math.floor(ms / 60000) % 60, Math.floor(ms / 1000) % 60]
      .map(value => String(value).padStart(2, "0")).join(":") : "—";

function values(id, entries) {
  $(id).replaceChildren(...entries.map(([label, value]) => {
    const group = document.createElement("dl");
    const title = document.createElement("dt");
    const text = document.createElement("dd");
    title.textContent = label;
    text.textContent = value ?? "—";
    group.append(title, text);
    return group;
  }));
}
function measurements(gps) {
  return [["LAT", coordinate(gps?.lat)], ["LON", coordinate(gps?.lon)], ["SPD", speed(gps?.speed)],
          ["HDG", measurement(gps?.heading, 100, 0, "°")], ["ALT", measurement(gps?.altitude, 1000, 1, " m")],
          ["SAT", integer(gps?.satellites)]];
}
function placeText(place) {
  if (place?.status === "ok") return (place.lines?.filter(Boolean).length ? place.lines : place.names).filter(Boolean).join("\n");
  if (place?.status === "out_of_coverage") return "地図の範囲外";
  if (place?.status === "not_found") return "地名がありません";
  if (place?.status === "pending") return "地名を確認中";
  if (place?.reason === "dataset_unavailable") return "データセットを利用できません";
  return "";
}

function updateClock() {
  const clock = state.system?.clock;
  $("clock").textContent = Number.isFinite(clock) ? time(clock + performance.now() - clockAt) : "--:--:--";
}

function render() {
  const { logger, gps, system, place } = state;
  const card = { unknown: "確認中", no_card: "なし", mounted: "利用可", unmounted: "未マウント",
                 unsupported: "非対応", failed: "エラー", needs_setup: "要初期化" };
  $("connection").textContent = online ? deviceName : client.waitingForServices ? "PIN入力待ち" : "未接続";
  $("connect").hidden = online || client.ready || client.waitingForServices;
  $("connect").disabled = working || !navigator.bluetooth;
  $("open").hidden = online || (!client.ready && !client.waitingForServices);
  $("open").disabled = working;
  $("disconnect").hidden = !client.ready && !client.waitingForServices;
  $("record-state").textContent = logStates[logger?.state] ?? "—";
  updateClock();
  $("card").textContent = "SD " + (card[system?.sd] ?? "—");
  $("battery").textContent = Number.isFinite(system?.battery)
    ? "電池 " + system.battery + "%" + (system.charging ? " ＋" : "") : "電池 —";
  $("live-context").textContent = gpsStates[gps?.reception] ?? "GPS";
  $("live-place").textContent = online
    ? (gps?.fix ? placeText(place) || "地名なし" : (gpsStates[gps?.reception] ?? "測位待ち"))
    : "端末を接続してください";
  values("live-values", measurements(gps));
  $("live-recording").textContent = logger
    ? "記録 " + duration(logger.elapsed) + " / 保存 " + integer(logger.saved) + " 点" : "記録 —";
  values("gps-values", [...measurements(gps), ["受信", gpsStates[gps?.reception]],
    ["HDOP", measurement(gps?.hdop, 100, 2)], ["GPS時刻", time(gps?.timestamp)],
    ["最終受信から", measurement(gps?.age, 1000, 1, " 秒")]]);
  values("log-values", [["記録時間", duration(logger?.elapsed)], ["保存", integer(logger?.saved)],
    ["RAM", logger ? logger.buffered + " / " + logger.capacity : "—"], ["欠落", integer(logger?.dropped)],
    ["ファイル", logger?.filename], ["記録エラー", errors[logger?.fault] ?? logger?.fault]]);
  $("refresh").disabled = !online || working;
  $("map-refresh").disabled = !supported("geo_rect") || working || !gps?.fix || !system?.dataset;
  $("map-size").disabled = working;
  for (const button of record) button.disabled = working || !supported("logger") || !logger?.actions.includes(button.dataset.record);
  $("reboot").disabled = working || !supported("reboot") || logger?.state !== "stopped";
  $("settings-refresh").disabled = working || !online;
  $("list-refresh").disabled = working || !canList();
  $("folder").disabled = working;
  for (const button of $("file-list").querySelectorAll("button")) button.disabled = working;
  $("list-prev").disabled = working || !canList() || archive.pages.length <= 1;
  $("list-next").disabled = working || !canList() || archive.next === null;
  $("download").disabled = working || !archive.file?.readable || !supported("files_read");
  const points = canReadPoint();
  $("point-controls").hidden = !points;
  $("point-more").hidden = !archive.point;
  $("point-index").max = archive.file?.records ?? 1;
  $("point-form").querySelector("button").disabled = working || !points;
  for (const button of archiveSteps) button.disabled = !points || working || playing;
  $("point-lookup").disabled = working || !supported("geo_lookup") || !system?.dataset;
  $("point-map").disabled = working || !supported("geo_rect") || !system?.dataset;
  $("play").disabled = !points || (working && !playing);
  $("play").textContent = playing ? "一時停止" : "再生";
  liveMap.locate(gps?.fix ? gps : null);
}

function renderSettings() {
  const link = info?.ble;
  values("device-values", [["ファーム", info?.firmware], ["API", info ? info.major + "." + info.minor : "—"],
    ["ATT MTU", link?.mtu], ["通知上限", measurement(link?.payload, 1, 0, " B")],
    ["接続間隔", measurement(link?.period, 1000, 1, " ms")]]);
  values("settings-values", [["記録周期", measurement(config?.logging, 1000, 1, " 秒")],
    ["SD保存周期", measurement(config?.flush, 1000, 1, " 秒")],
    ["時刻同期", { gps: "GPS", manual: "手動" }[config?.sync]],
    ["UTC差", measurement(config?.timezone, 60, 0, " 時間")]]);
  values("dataset-values", [["名称", dataset?.title], ["識別名", dataset?.id], ["辞書", dataset?.wordbook],
    ["利用可能な辞書", dataset?.wordbooks.join(" / ")]]);
}

function mergeState(snapshot, revision) {
  for (const key of ["gps", "logger", "system", "place"]) {
    if (snapshot?.[key] && Number.isFinite(revision) && revision >= (revisions[key] ?? 0)) {
      state[key] = snapshot[key];
      if (key === "system") clockAt = performance.now();
      revisions[key] = revision;
    }
  }
  if (liveMap.grid && !sameDataset(liveMap.grid.dataset, state.system?.dataset)) invalidateLiveMap();
  render();
  queueLiveMap();
}

function reset() {
  online = false;
  info = config = dataset = null;
  subscription = startingSubscription = null;
  for (const key of Object.keys(state)) delete state[key];
  for (const key of Object.keys(revisions)) delete revisions[key];
  stopPlayback();
  archive.files = [];
  archive.pages = [null];
  archive.next = null;
  chooseFile(null);
  invalidateLiveMap();
  drawFileList();
  renderSettings();
  render();
}

async function run(action) {
  if (working) return;
  working = true;
  notice();
  render();
  try {
    await action();
  } catch (error) {
    if (error.name !== "AbortError") notice(error.message || String(error));
  } finally {
    working = false;
    render();
    queueLiveMap();
  }
}

async function rpc(method, params, options, id = ++serial) {
  const reply = await client.exchange(JSON.stringify({ jsonrpc: "2.0", id, method, params }), options);
  if (reply.error) throw new Error(errors[reply.error.data?.reason] ?? reply.error.message);
  return reply.result;
}

function topics() {
  return ["gps", "system", ...(supported("logger") ? ["logger"] : []), ...(supported("geo_lookup") ? ["place"] : [])];
}
async function refresh() {
  const data = await rpc("live.get", { topics: topics() });
  mergeState(data.state, data.revision);
}

$("connect").onclick = () => run(async () => {
  deviceName = await client.connect({ lnsFilter: false, firstService: NUS, nusFirstOptionalServices: true, waitForPin: true });
  if (deviceName) notice("端末のPINを入力してから「PIN入力済み・開く」を押してください。");
});
$("open").onclick = () => run(async () => {
  try {
    if (!client.ready) await client.openServices({ keepConnectionOnError: true });
    const reply = await client.exchange("/sys.info", { keepConnectionOnError: true });
    if (reply.error) throw new Error(reply.error.message);
    info = reply.result;
  } catch (error) {
    if (client.ready || client.waitingForServices)
      throw new Error("認証後に「PIN入力済み・開く」をもう一度押してください。 " + error.message);
    throw error;
  }
  if (info.major !== 4 || !Array.isArray(info.capabilities)) {
    client.disconnect();
    reset();
    throw new Error("この画面にはNUS API 4のファームが必要です。");
  }
  online = true;
  renderSettings();
  startingSubscription = ++serial;
  try {
    const initial = await rpc("live.sub", { topics: topics() }, undefined, startingSubscription);
    subscription = initial.subscription;
    mergeState(initial.state, initial.revision);
  } finally {
    startingSubscription = null;
  }
});
$("disconnect").onclick = () => { client.disconnect(); reset(); notice(); };
$("refresh").onclick = () => run(refresh);

function showView(view) {
  activeView = view;
  for (const item of views) $(item).hidden = item !== view;
  for (const button of nav) {
    if (button.dataset.view === view) button.setAttribute("aria-current", "page");
    else button.removeAttribute("aria-current");
  }
  if (view !== "logs") stopPlayback();
  if (view === "map") queueLiveMap();
  if (view === "logs" && canList() && !archive.files.length && !working) run(() => loadFiles([null]));
  if (view === "settings" && online && !config && !working) run(loadSettings);
  render();
}
for (const button of nav) button.onclick = () => showView(button.dataset.view);
for (const button of buttons("[data-go]")) button.onclick = () => showView(button.dataset.go);
document.addEventListener("keydown", event => {
  if (event.defaultPrevented || event.ctrlKey || event.altKey || event.metaKey || event.target.closest("input,select,textarea")) return;
  const keyViews = { 1: "live", 2: "map", 3: "gps", 4: "logs", 0: "settings" };
  if (keyViews[event.key]) showView(keyViews[event.key]);
});

for (const button of record) button.onclick = () => run(async () => {
  const action = button.dataset.record;
  const logger = state.logger;
  if (!logger?.actions.includes(action)) return;
  if (action === "stop" && !window.confirm("記録を停止し、保存しますか？")) return;
  const target = { start: "recording", pause: "paused", resume: "recording", stop: "stopped" }[action];
  const params = { state: target };
  if (action !== "start") params.session = logger.session;
  await rpc("log.set", params);
  await refresh();
});

function sameDataset(a, b) { return Boolean(a && b && a.id === b.id && a.rev === b.rev); }
function invalidateLiveMap() {
  liveMap.clear();
  $("map-placeholder").hidden = false;
  $("map-status").textContent = "";
  $("map-place").hidden = true;
  mapAttempt = 0;
}

async function readMap(map, point, width, height, status) {
  map.begin(width, height);
  map.locate(point);
  status.textContent = "地図を取得中…";
  try {
    const reply = await rpc("geo.rect", { lat: point.lat, lon: point.lon, width, height }, {
      timeoutMs: 15 * 60 * 1000,
      onRectRow(grid, y, codes, bytes) {
        map.append(grid, y, codes);
        if (y % 8 === 0 || y + 1 === height) status.textContent = (y + 1) + " / " + height + " 行 · " + integer(bytes) + " B";
      },
    });
    if (reply.cells !== width * height || map.rows !== height) throw new Error("地図の受信が途中で終了しました。");
    status.textContent = width + " × " + height + " セル · " + (map.grid?.dataset?.id ?? "");
  } catch (error) {
    map.clear();
    status.textContent = "";
    throw error;
  }
}
async function loadLiveMap() {
  mapAttempt = Date.now();
  const width = Number($("map-size").value);
  $("map-placeholder").hidden = true;
  $("map-place").hidden = true;
  try {
    await readMap(liveMap, state.gps, width, Math.round(width * 2 / 3), $("map-status"));
    liveMap.locate(state.gps?.fix ? state.gps : null);
  } catch (error) {
    $("map-placeholder").hidden = false;
    mapAttempt = Date.now();
    throw error;
  }
}
function queueLiveMap() {
  if (working || activeView !== "map" || !supported("geo_rect") || !state.gps?.fix || !state.system?.dataset) return;
  if (!liveMap.position() && Date.now() - mapAttempt > 5000) run(loadLiveMap);
}
$("map-refresh").onclick = () => run(loadLiveMap);
$("map-size").onchange = () => {
  invalidateLiveMap();
  queueLiveMap();
};
$("map-canvas").onclick = event => {
  const code = liveMap.codeAt(event);
  if (code === null || !supported("geo_names")) return;
  run(async () => {
    let place;
    await rpc("geo.names", { dataset: liveMap.grid.dataset, codes: [code] }, {
      onIntermediate: frame => { place = frame.params.place; },
    });
    $("map-place").textContent = placeText(place) || "地名がありません";
    $("map-place").hidden = false;
  });
};

function canList() {
  return online && (state.system?.sd === "mounted" || state.system?.sd === "unknown") &&
    (supported("files_read") || ($("folder").value === "logs" && supported("log_points")));
}
function canReadPoint() {
  return supported("log_points") && $("folder").value === "logs" && archive.file?.readable && archive.file.records > 0;
}
function drawFileList() {
  $("file-list").replaceChildren(...archive.files.map(file => {
    const row = document.createElement("li");
    const button = document.createElement("button");
    const name = document.createElement("span");
    const detail = document.createElement("small");
    name.textContent = file.name.endsWith(".gps.dat") ? file.name.slice(0, -8) : file.name;
    detail.textContent = file.readable
      ? Number.isInteger(file.records) ? integer(file.records) + " 点" : integer(file.size) + " B"
      : "使用中";
    button.type = "button";
    button.setAttribute("aria-pressed", archive.file?.id === file.id ? "true" : "false");
    button.disabled = working;
    button.append(name, detail);
    button.onclick = () => {
      if (working) return;
      chooseFile(file);
      if (canReadPoint()) run(() => readPoint(0));
    };
    row.append(button);
    return row;
  }));
  $("file-status").textContent = archive.files.length
    ? archive.pages.length + " ページ目" : canList() ? "ファイルがありません" : "SDまたは接続の状態を確認してください";
}

function chooseFile(file) {
  stopPlayback();
  archive.file = file;
  archive.index = archive.point = null;
  historyVisible = false;
  historyMap.clear();
  $("file-detail").hidden = !file;
  $("point-index").value = 1;
  $("point-values").hidden = true;
  $("point-place").hidden = true;
  $("history-stage").hidden = $("history-status").hidden = true;
  if (file) {
    $("file-name").textContent = file.name;
    values("file-values", [["記録件数", integer(file.records)], ["サイズ", integer(file.size) + " B"],
      ["更新日時", time(file.modified, true)], ["読出し", file.readable ? "利用可" : "使用中"]]);
  }
  drawFileList();
  render();
}

async function loadFiles(pages) {
  const directory = $("folder").value;
  const result = await rpc("fs.list", { directory, cursor: pages.at(-1) });
  archive.pages = pages;
  archive.files = result.files;
  archive.next = result.continuation;
  chooseFile(null);
}
$("list-refresh").onclick = () => run(() => loadFiles([null]));
$("list-prev").onclick = () => run(() => loadFiles(archive.pages.slice(0, -1)));
$("list-next").onclick = () => run(() => loadFiles([...archive.pages, archive.next]));
$("folder").onchange = () => {
  archive.files = [];
  archive.pages = [null];
  archive.next = null;
  chooseFile(null);
  if (canList()) run(() => loadFiles([null]));
};

async function readPoint(index) {
  const file = archive.file;
  if (!canReadPoint() || !Number.isInteger(index) || index < 0 || index >= file.records) return;
  const { point } = await rpc("log.point", { file: file.id, version: file.version, index });
  archive.index = index;
  archive.point = point;
  $("point-index").value = index + 1;
  $("point-place").hidden = true;
  $("point-values").hidden = false;
  values("point-values", [["日時", time(point.time, true)], ...measurements(point), ["HDOP", measurement(point.hdop, 100, 2)]]);
  if (historyVisible) {
    historyMap.locate(point);
    if (!historyMap.position()) await loadHistoryMap();
  }
}

$("point-form").onsubmit = event => {
  event.preventDefault();
  stopPlayback();
  run(() => readPoint($("point-index").valueAsNumber - 1));
};
for (const button of archiveSteps) button.onclick = () => run(() => {
  const step = button.dataset.step;
  const last = archive.file.records - 1;
  const index = step === "first" ? 0 : step === "last" ? last : (archive.index ?? 0) + Number(step);
  return readPoint(Math.min(last, Math.max(index, 0)));
});
$("point-lookup").onclick = () => run(async () => {
  const { lat, lon } = archive.point;
  const { place } = await rpc("geo.lookup", { lat, lon });
  $("point-place").textContent = placeText(place) || "地名がありません";
  $("point-place").hidden = false;
});

async function loadHistoryMap() {
  historyVisible = true;
  $("history-stage").hidden = $("history-status").hidden = false;
  try {
    await readMap(historyMap, archive.point, 128, 84, $("history-status"));
  } catch (error) {
    historyVisible = false;
    $("history-stage").hidden = $("history-status").hidden = true;
    throw error;
  }
}
$("point-map").onclick = () => run(loadHistoryMap);

function stopPlayback() {
  playing = false;
  clearTimeout(timer);
}
function playNext() {
  timer = setTimeout(async () => {
    if (!playing) return;
    if (!working) {
      if (!canReadPoint() || archive.index >= archive.file.records - 1) {
        stopPlayback();
        render();
        return;
      }
      await run(async () => {
        try {
          await readPoint((archive.index ?? -1) + 1);
        } catch (error) {
          stopPlayback();
          throw error;
        }
      });
    }
    if (playing) playNext();
  }, 850);
}
$("play").onclick = () => {
  if (playing) stopPlayback();
  else if (archive.index !== null && archive.index < archive.file.records - 1) {
    playing = true;
    playNext();
  }
  render();
};

$("download").onclick = () => run(async () => {
  stopPlayback();
  const file = archive.file;
  if (!file?.readable) return;
  const parts = [];
  let offset = 0;
  for (;;) {
    let received = 0;
    const result = await rpc("fs.read", { file: file.id, version: file.version, offset, length: 256 * 1024 }, {
      timeoutMs: 15 * 60 * 1000,
      onBinaryChunk(_header, chunk) {
        parts.push(chunk);
        received += chunk.length;
        $("file-status").textContent = integer(offset + received) + " / " + integer(file.size) + " B";
      },
    });
    if (received !== result.bytes || (!result.eof && !received) || offset + received > file.size)
      throw new Error("ダウンロードのサイズが一致しません。");
    offset += result.bytes;
    if (result.eof) break;
  }
  if (offset !== file.size) throw new Error("ファイルを最後まで受信できませんでした。");
  const url = URL.createObjectURL(new Blob(parts, { type: "application/octet-stream" }));
  const anchor = document.createElement("a");
  anchor.download = file.name;
  anchor.href = url;
  document.body.append(anchor);
  anchor.click();
  anchor.remove();
  setTimeout(() => URL.revokeObjectURL(url), 2000);
  $("file-status").textContent = "取得完了 · " + integer(offset) + " B";
});

async function loadSettings() {
  info = await rpc("sys.info");
  if (supported("settings_read")) config = (await rpc("cfg.get")).values;
  if (supported("geo_lookup") && state.system?.dataset) {
    dataset = await rpc("geo.dataset");
  } else dataset = null;
  renderSettings();
}
$("settings-refresh").onclick = () => run(loadSettings);
$("reboot").onclick = () => {
  if (!window.confirm("Geoputerを再起動しますか？")) return;
  run(async () => {
    await rpc("sys.reboot");
    client.disconnect();
    reset();
    notice("再起動を受け付けました。端末の起動後に接続してください。");
  });
};

render();
drawFileList();
renderSettings();
setInterval(updateClock, 250);
if (!navigator.bluetooth) notice("Web Bluetooth対応のChromeまたはEdgeで、localhostまたはHTTPSから開いてください。");
