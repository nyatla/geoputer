import { NUS, NusClient } from "../nus.mjs";
import { BoundaryMap, bindMapControls } from "./map.mjs";
import { MapBlockCache, paintBlock, sameDataset } from "./map-cache.mjs";
import { SampleDevice } from "./sample.mjs";
import { bindLocale, locale, t } from "./locale.mjs";

const $ = id => document.getElementById(id);
const buttons = selector => [...document.querySelectorAll(selector)];
let format = new Intl.NumberFormat(locale());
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
let sample = null;
let activeView = "live", deviceName = "", online = false, working = false, closing = false, serial = 0;
let connectionMessage = "";
let info = null, config = null, dataset = null, subscription = null, startingSubscription = null;
let playing = false, timer = null, historyVisible = false, clockAt = 0;
let mapPlace = null, pointPlace = null;
let blockCache = null, rectangleOnly = false, cachedWordbook = "";
const placeNames = new Map();
const trailPoints = new Map();

function onMessage(message) {
  if (message.id === startingSubscription && startingSubscription !== null && message.result) {
    subscription = message.result.subscription;
    mergeState(message.result.state, message.result.revision);
  } else if (message.event && subscription !== null && message.subscription === subscription) {
    mergeState(message.data, message.data.revision);
  }
}
const client = new NusClient(navigator.bluetooth, {
  onMessage,
  onStep(step) { console.info("[Geoputer BLE]", step); },
  onDisconnect() {
    if (sample || closing) return;
    reset();
    notice(t("BLE接続が終了しました。端末を使うには再接続してください。"));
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
  if (place?.status === "out_of_coverage") return t("地図の範囲外");
  if (place?.status === "not_found") return t("地名がありません");
  if (place?.status === "pending") return t("地名を確認中");
  if (place?.reason === "dataset_unavailable") return t("データセットを利用できません");
  return "";
}

function renderLookup(id, place) {
  const output = $(id);
  output.hidden = place === null;
  if (!output.hidden) output.textContent = placeText(sample && Number.isInteger(place.code) ? sample.place(place.code) : place) || t("地名がありません");
}

function updateClock() {
  const clock = state.system?.clock;
  $("clock").textContent = Number.isFinite(clock) ? time(clock + performance.now() - clockAt) : "--:--:--";
}

function render() {
  const { logger, gps, system, place } = state;
  const card = { unknown: t("確認中"), no_card: t("なし"), mounted: t("利用可"), unmounted: t("未マウント"),
                 unsupported: t("非対応"), failed: t("エラー"), needs_setup: t("要初期化") };
  $("connection").textContent = sample ? t("サンプルデータ") :
    t(connectionMessage) || (online ? deviceName : t("未接続"));
  $("sample").disabled = working || Boolean(sample);
  $("connect").hidden = !sample && (online || Boolean(connectionMessage) || closing);
  $("connect").disabled = working || closing || !navigator.bluetooth;
  $("disconnect").hidden = !closing && !client.ready && !client.waitingForServices;
  $("disconnect").disabled = closing;
  $("disconnect-text").textContent = t(online || closing ? "切断" : "接続をキャンセル");
  $("record-state").textContent = logStates[logger?.state] ?? "—";
  updateClock();
  $("card").textContent = "SD " + (card[system?.sd] ?? "—");
  $("battery").textContent = Number.isFinite(system?.battery)
    ? t("電池 ") + system.battery + "%" + (system.charging ? " ＋" : "") : t("電池 —");
  $("live-context").textContent = t(gpsStates[gps?.reception]) ?? "GPS";
  $("live-place").textContent = online
    ? (gps?.fix ? placeText(place) || t("地名なし") : (t(gpsStates[gps?.reception]) ?? t("測位待ち")))
    : t("端末を接続してください");
  values("live-values", measurements(gps));
  $("live-recording").textContent = logger
    ? t("記録 ") + duration(logger.elapsed) + t(" / 保存 ") + integer(logger.saved) + t(" 点") : t("記録 —");
  values("gps-values", [...measurements(gps), [t("受信"), t(gpsStates[gps?.reception])],
    ["HDOP", measurement(gps?.hdop, 100, 2)], [t("GPS時刻"), time(gps?.timestamp)],
    [t("最終受信から"), measurement(gps?.age, 1000, 1, t(" 秒"))]]);
  values("log-values", [[t("記録時間"), duration(logger?.elapsed)], [t("保存"), integer(logger?.saved)],
    ["RAM", logger ? logger.buffered + " / " + logger.capacity : "—"], [t("欠落"), integer(logger?.dropped)],
    [t("ファイル"), logger?.filename], [t("記録エラー"), t(errors[logger?.fault]) ?? logger?.fault]]);
  $("refresh").disabled = !online || working;
  const mapsAvailable = supported("geo_rect") || supported("geo_block");
  $("map-follow").disabled = !mapsAvailable || !gps?.fix || !system?.dataset;
  $("history-follow").disabled = !mapsAvailable || !archive.point || !system?.dataset;
  for (const [map, prefix] of [[liveMap, "map"], [historyMap, "history"]]) {
    $(prefix + "-zoom-in").disabled = !map.grid || map.step === 1;
    $(prefix + "-zoom-out").disabled = !map.grid || map.step === 4;
  }
  for (const button of record) button.disabled = working || !supported("logger") || !logger?.actions.includes(button.dataset.record);
  $("reboot").disabled = working || !supported("reboot") || logger?.state !== "stopped";
  $("settings-refresh").disabled = working || !online;
  $("list-refresh").disabled = working || !canList();
  $("folder").disabled = working;
  $("folder").querySelector('option[value="export"]').disabled = Boolean(sample);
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
  $("point-lookup").disabled = working || (!supported("geo_lookup") && !supported("geo_names")) || !system?.dataset;
  $("point-map").disabled = working || !mapsAvailable || !system?.dataset;
  $("play").disabled = !points || (working && !playing);
  $("play").textContent = playing ? t("一時停止") : t("再生");
  liveMap.locate(gps?.fix ? gps : null);
}

function renderSettings() {
  const link = info?.ble;
  const phyName = { 1: "1M", 2: "2M", 3: "Coded" };
  const phy = link?.txphy && link?.rxphy ? phyName[link.txphy] + " / " + phyName[link.rxphy] : null;
  values("device-values", [[t("ファーム"), info?.firmware], ["API", info ? info.major + "." + info.minor : "—"],
    ["ATT MTU", link?.mtu], ["PHY (TX / RX)", phy], [t("通知上限"), measurement(link?.payload, 1, 0, " B")],
    [t("接続間隔"), measurement(link?.period, 1000, 1, " ms")]]);
  values("settings-values", [[t("記録周期"), measurement(config?.logging, 1000, 1, t(" 秒"))],
    [t("SD保存周期"), measurement(config?.flush, 1000, 1, t(" 秒"))],
    [t("時刻同期"), { gps: "GPS", manual: t("手動") }[config?.sync]],
    [t("UTC差"), measurement(config?.timezone, 60, 0, t(" 時間"))]]);
  values("dataset-values", [[t("名称"), dataset?.title], [t("識別名"), dataset?.id], [t("辞書"), dataset?.wordbook],
    [t("利用可能な辞書"), dataset?.wordbooks.join(" / ")]]);
}

function mergeState(snapshot, revision) {
  const previousDataset = state.system?.dataset;
  for (const key of ["gps", "logger", "system", "place"]) {
    if (snapshot?.[key] && Number.isFinite(revision) && revision >= (revisions[key] ?? 0)) {
      state[key] = snapshot[key];
      if (key === "system") clockAt = performance.now();
      revisions[key] = revision;
    }
  }
  if (previousDataset && !sameDataset(previousDataset, state.system?.dataset)) {
    clearGeography();
    invalidateLiveMap();
    historyMap.clear();
    pointPlace = null;
    renderLookup("point-place", pointPlace);
  }
  const place = state.place;
  if (place?.status === "ok" && sameDataset(place.dataset, state.system?.dataset)) {
    useWordbook(place.wordbook);
    rememberName(place);
  }
  render();
  queueLiveMap();
}

function reset() {
  sample?.close();
  sample = null;
  online = false;
  connectionMessage = "";
  info = config = dataset = null;
  subscription = startingSubscription = null;
  for (const key of Object.keys(state)) delete state[key];
  for (const key of Object.keys(revisions)) delete revisions[key];
  stopPlayback();
  archive.files = [];
  archive.pages = [null];
  archive.next = null;
  chooseFile(null);
  clearGeography();
  invalidateLiveMap();
  drawFileList();
  renderSettings();
  render();
}

async function run(action) {
  if (working || closing) return;
  working = true;
  notice();
  render();
  try {
    await action();
  } catch (error) {
    if (error.name !== "AbortError") notice(error.message || String(error));
  } finally {
    working = false;
    if (!sample && online && !client.ready) reset();
    render();
    queueLiveMap();
  }
}

async function rpc(method, params, options, id = ++serial) {
  const reply = await (sample ?? client).exchange(JSON.stringify({ jsonrpc: "2.0", id, method, params }), options);
  if (reply.error) {
    const reason = reply.error.data?.reason;
    throw Object.assign(new Error(t(errors[reason]) ?? reply.error.message), { reason });
  }
  return reply.result;
}

function topics() {
  return ["gps", "system", ...(info.capabilities.includes("logger") ? ["logger"] : []), ...(info.capabilities.includes("geo_lookup") ? ["place"] : [])];
}
async function refresh() {
  const data = await rpc("live.get", { topics: topics() });
  mergeState(data.state, data.revision);
}

async function begin(infoReply) {
  if (infoReply.major !== 4 || !Array.isArray(infoReply.capabilities)) {
    client.disconnect();
    reset();
    throw new Error(t("この画面にはNUS API 4のファームが必要です。"));
  }
  info = infoReply;
  startingSubscription = ++serial;
  try {
    const initial = await rpc("live.sub", { topics: topics() }, undefined, startingSubscription);
    if (!sample && !client.ready) throw new DOMException("BLE disconnected", "AbortError");
    online = true;
    subscription = initial.subscription;
    mergeState(initial.state, initial.revision);
  } finally {
    startingSubscription = null;
  }
  renderSettings();
  if (activeView === "logs" && canList()) await loadFiles([null]);
  if (activeView === "settings") await loadSettings();
}

async function useSample() {
  if (client.ready) await closeRemote();
  reset();
  $("folder").value = "logs";
  sample = new SampleDevice(onMessage, locale);
  await begin(await rpc("sys.info"));
}
$("sample").onclick = () => run(useSample);
$("connect").onclick = () => run(async () => {
  const name = await client.connect({ firstService: NUS, waitForPin: true });
  if (!name) return;
  reset();
  deviceName = name;
  connectionMessage = "BLEサービスを取得中";
  notice(t("本体にPINが表示されたら入力してください。"));
  render();
  const stages = {
    services: ["BLEサービスを取得中", "BLEサービスの取得がタイムアウトしました。"],
    probe: ["通信を確認中", "NUSからの応答がタイムアウトしました。"],
  };
  let stage = "services";
  let reply;
  try {
    reply = await client.confirmNusAuthentication(++serial, {
      onStage(next) {
        if (stage === next) return;
        stage = next;
        connectionMessage = stages[stage][0];
        console.info("[Geoputer BLE]", connectionMessage);
        render();
      },
      onRetry(error) {
        console.info("[Geoputer BLE] 同じ接続で再試行", error.name, error.message);
      },
    });
  } catch (error) {
    client.disconnect();
    reset();
    if (error.name === "TimeoutError") throw new Error(t(stages[stage][1]));
    throw error;
  }
  connectionMessage = "接続中";
  notice();
  render();
  try {
    if (reply.error) throw new Error(reply.error.message);
    connectionMessage = "";
    await begin(reply.result);
  } catch (error) {
    if (!online) {
      client.disconnect();
      reset();
    }
    throw error;
  }
});

async function closeRemote() {
  if (closing) return;
  closing = true;
  const id = subscription;
  subscription = startingSubscription = null;
  stopPlayback();
  render();
  let timer;
  try {
    if (online && client.idle) {
      const cleanup = async () => {
        if (id !== null) {
          try { await rpc("live.unsub", { subscription: id }, { keepConnectionOnError: true }); }
          catch { /* Still try to turn off GATT notifications. */ }
        }
        if (closing) await client.stopNotifications();
      };
      await Promise.race([
        cleanup(),
        new Promise(resolve => { timer = setTimeout(resolve, 1500); }),
      ]);
    }
  } catch {
    // GATT may already be down. Its local session is still cleared below.
  } finally {
    clearTimeout(timer);
    client.disconnect();
    closing = false;
    reset();
    notice();
  }
}

$("disconnect").onclick = () => { void closeRemote(); };
window.addEventListener("pagehide", () => {
  client.disconnect();
  if (!sample) {
    reset();
    notice();
  }
});
$("refresh").onclick = () => run(refresh);

function showView(view) {
  activeView = view;
  for (const item of views) $(item).hidden = item !== view;
  for (const button of nav) {
    if (button.dataset.view === view) button.setAttribute("aria-current", "page");
    else button.removeAttribute("aria-current");
  }
  if (view !== "logs") stopPlayback();
  if (view === "map" || (view === "logs" && historyVisible)) queueLiveMap();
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
  if (action === "stop" && !window.confirm(t("記録を停止し、保存しますか？"))) return;
  const target = { start: "recording", pause: "paused", resume: "recording", stop: "stopped" }[action];
  const params = { state: target };
  if (action !== "start") params.session = logger.session;
  await rpc("log.set", params);
  await refresh();
});

function clearGeography() {
  blockCache = null;
  rectangleOnly = false;
  cachedWordbook = "";
  placeNames.clear();
}

function useWordbook(wordbook) {
  if (wordbook && wordbook !== cachedWordbook) {
    placeNames.clear();
    cachedWordbook = wordbook;
  }
}

function rememberName(place) {
  if (!place?.code || !["ok", "not_found"].includes(place.status)) return;
  placeNames.delete(place.code);
  placeNames.set(place.code, place);
  if (placeNames.size > 4096) placeNames.delete(placeNames.keys().next().value);
}

async function readNames(ref, codes) {
  const wanted = [...new Set(codes)].filter(code => code && !placeNames.has(code));
  const limit = Math.max(1, Math.min(16, info?.limits?.lookups || 16));
  for (let i = 0; i < wanted.length; i += limit) {
    const batch = wanted.slice(i, i + limit);
    const items = [];
    const result = await rpc("geo.names", { dataset: ref, codes: batch }, {
      onIntermediate: ({ params }) => { items[params.index] = params.place; },
    });
    if (!sameDataset(ref, state.system?.dataset) || items.length !== batch.length ||
        result.count !== batch.length || batch.some((code, index) => items[index]?.code !== code))
      throw new Error(t("地名がありません"));
    useWordbook(result.wordbook);
    for (const place of items) rememberName(place);
  }
}

function invalidateLiveMap() {
  liveMap.clear();
  $("map-placeholder").hidden = false;
  $("map-status").textContent = "";
  mapPlace = null;
  renderLookup("map-place", mapPlace);
}

function renderMapStatus(map, status) {
  const { width, height, dataset, east } = map.grid;
  const latitude = (map.center?.lat ?? map.point?.lat ?? 0) / 1e7;
  const meters = east * width * 111320 / 1e9 * Math.cos(latitude * Math.PI / 180);
  const distance = meters >= 1000 ? (meters / 1000).toFixed(1) + " km" : Math.round(meters) + " m";
  status.textContent = width + " × " + height + t(" セル · ") + (dataset?.id ?? "") + " · " + distance;
}

async function readRectangle(map, point, width, height, status, current) {
  const codes = new Uint32Array(width * height);
  let grid = null, rows = 0;
  const reply = await rpc("geo.rect", { lat: point.lat, lon: point.lon, width, height }, {
    timeoutMs: 15 * 60 * 1000,
    onRectRow(header, y, row) {
      if (!current()) return;
      if (header.width !== width || header.height !== height || y !== rows || row.length !== width)
        throw new Error(t("地図の受信が途中で終了しました。"));
      grid = header;
      codes.set(row, y * width);
      ++rows;
    },
  });
  if (!current()) return;
  if (reply.cells !== width * height || rows !== height)
    throw new Error(t("地図の受信が途中で終了しました。"));
  map.replace({ grid, codes });
  renderMapStatus(map, status);
}

async function readBlocks(map, point, { width, height }, status, current) {
  const ref = state.system?.dataset;
  if (!blockCache || !sameDataset(blockCache.ref, ref)) {
    const created = new MapBlockCache(ref, sample ? null : client.deviceId);
    blockCache = created;
    await created.restore();
    if (!current() || blockCache !== created) return false;
  }
  const cache = blockCache;
  const fetch = target => sample ? cache.addLocal(sample.mapBlock(target)) : cache.fetch(target, rpc);
  if (!cache.invX && !await fetch(point)) return false;
  if (!current()) return false;
  const view = cache.viewport(point, width, height, map.step);
  const frame = cache.createFrame(view);
  const redraw = () => {
    map.replace(frame);
    if (map === liveMap) $("map-placeholder").hidden = true;
    renderMapStatus(map, status);
  };

  // Copy each restored tile before another restore can evict it.
  for (const tile of cache.visible(view)) {
    const decoded = await cache.restoreTile(tile);
    if (!current()) return false;
    if (decoded) paintBlock(view, frame, decoded);
  }
  redraw();

  // Probe the centre, edges and interior. Existing block extents cover all
  // their cells, so moving inside a cached area produces no transfer.
  const columns = [0, ...Array.from({ length: Math.floor((width - 1) / 32) }, (_, i) => (i + 1) * 32), width - 1];
  const rows = [0, ...Array.from({ length: Math.floor((height - 1) / 32) }, (_, i) => (i + 1) * 32), height - 1];
  const probes = [[Math.floor(width / 2), Math.floor(height / 2)], ...rows.flatMap(row => columns.map(col => [col, row]))];
  probes.sort(([x, y], [u, v]) =>
    Math.hypot(x - width / 2, y - height / 2) - Math.hypot(u - width / 2, v - height / 2));
  let misses = 0;
  for (const [col, row] of probes) {
    if (!current() || (map === liveMap ? activeView !== "map" : activeView !== "logs")) break;
    if (frame.known[row * width + col]) continue;
    const target = cache.point(view.left + col * view.step, view.top - row * view.step);
    if (Math.abs(target.lat) > 900000000 || Math.abs(target.lon) > 1800000000 || cache.isOutside(target)) continue;
    const tile = await fetch(target);
    if (!current()) break;
    if (tile) {
      paintBlock(view, frame, tile);
      redraw();
    } else if (++misses >= 6) break;
  }
  return true;
}

async function loadMap(map) {
  const live = map === liveMap;
  const point = live ? state.gps : archive.point;
  const ref = state.system?.dataset;
  if (!point || !ref || !map.displaySize.width) return;
  const status = $(live ? "map-status" : "history-status");
  if (map.follow || !map.center) map.center = point;
  map.dirty = false;
  map.retryAt = Date.now() + 5000;
  map.locate(point);
  map.scheduleDraw();
  const revision = map.revision;
  const current = () => map.revision === revision && sameDataset(ref, state.system?.dataset);
  let loaded = false;
  status.textContent = t("地図を取得中…");
  try {
    if (!rectangleOnly && (sample || supported("geo_block"))) {
      map.rectangleLimit = Infinity;
      try { loaded = await readBlocks(map, map.center, map.viewSize, status, current); }
      catch (error) {
        if (!current()) return;
        if (error.reason !== "unsupported" || !supported("geo_rect")) throw error;
        rectangleOnly = true;
      }
    }
    if (!current()) return;
    if (!loaded) {
      if (supported("geo_rect")) {
        map.rectangleLimit = 512;
        const { width, height } = map.viewSize;
        map.scheduleDraw();
        await readRectangle(map, map.center, width * map.step, height * map.step, status, current);
      } else status.textContent = t("地図の範囲外");
    }
    if (current() && live) $("map-placeholder").hidden = Boolean(map.grid);
  } catch (error) {
    if (!current()) return;
    if (!map.grid && live) $("map-placeholder").hidden = false;
    throw error;
  }
}

function queueLiveMap() {
  if (working || closing || !state.system?.dataset || (!supported("geo_rect") && !supported("geo_block"))) return;
  const map = activeView === "map" && state.gps?.fix ? liveMap :
    activeView === "logs" && historyVisible && archive.point ? historyMap : null;
  if (map && (map.dirty || ((!map.grid || (map.follow && !map.position())) && Date.now() >= (map.retryAt ?? 0))))
    run(() => loadMap(map));
}

function updateMap(map) {
  ++map.revision;
  map.dirty = true;
  map.scheduleDraw();
  queueLiveMap();
}

function restoreFollowing(map) {
  map.follow = true;
  map.center = map.point;
  updateMap(map);
}

function selectOnMap(map, event) {
  const code = map.codeAt(event);
  if (working || code === null || !supported("geo_names")) return;
  map.highlight(code);
  run(async () => {
    await readNames(map.grid.dataset, [code]);
    const place = code ? placeNames.get(code) ?? {} : { status: "out_of_coverage" };
    if (map === liveMap) {
      mapPlace = place;
      renderLookup("map-place", mapPlace);
    } else {
      pointPlace = place;
      renderLookup("point-place", pointPlace);
    }
  });
}

for (const [map, prefix] of [[liveMap, "map"], [historyMap, "history"]]) {
  bindMapControls(map, () => updateMap(map), event => selectOnMap(map, event));
  $(prefix + "-zoom-in").onclick = () => { if (map.zoomBy(-1)) updateMap(map); };
  $(prefix + "-zoom-out").onclick = () => { if (map.zoomBy(1)) updateMap(map); };
  $(prefix + "-follow").onclick = () => restoreFollowing(map);
}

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
      ? Number.isInteger(file.records) ? integer(file.records) + t(" 点") : integer(file.size) + " B"
      : t("使用中");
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
    ? t("ページ ") + integer(archive.pages.length) : canList() ? t("ファイルがありません") : t("SDまたは接続の状態を確認してください");
}

function renderFile() {
  const file = archive.file;
  if (!file) return;
  $("file-name").textContent = file.name;
  values("file-values", [[t("記録件数"), integer(file.records)], [t("サイズ"), integer(file.size) + " B"],
    [t("更新日時"), time(file.modified, true)], [t("読出し"), file.readable ? t("利用可") : t("使用中")]]);
}

function renderPoint() {
  const point = archive.point;
  if (!point) return;
  values("point-values", [[t("日時"), time(point.time, true)], ...measurements(point), ["HDOP", measurement(point.hdop, 100, 2)]]);
}

function chooseFile(file) {
  stopPlayback();
  archive.file = file;
  archive.index = archive.point = null;
  historyVisible = false;
  historyMap.clear();
  trailPoints.clear();
  $("file-detail").hidden = !file;
  $("point-index").value = 1;
  $("point-values").hidden = true;
  pointPlace = null;
  renderLookup("point-place", pointPlace);
  $("history-stage").hidden = $("history-status").hidden = $("history-controls").hidden = true;
  renderFile();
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
  trailPoints.set(index, point);
  if (trailPoints.size > 2048) trailPoints.delete(trailPoints.keys().next().value);
  let first = index;
  while (trailPoints.has(first - 1)) --first;
  historyMap.track = [];
  for (let i = first; trailPoints.has(i); ++i) historyMap.track.push(trailPoints.get(i));
  $("point-index").value = index + 1;
  pointPlace = null;
  renderLookup("point-place", pointPlace);
  $("point-values").hidden = false;
  renderPoint();
  if (historyVisible) {
    historyMap.locate(point);
    historyMap.scheduleDraw();
    if (!historyMap.grid || (historyMap.follow && !historyMap.position())) await loadHistoryMap();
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
  const code = blockCache?.codeAt(archive.point) ?? historyMap.codeAtPoint(archive.point);
  if (code === 0) pointPlace = { status: "out_of_coverage" };
  else if (code != null && supported("geo_names")) {
    await readNames(state.system.dataset, [code]);
    pointPlace = placeNames.get(code) ?? {};
  } else if (supported("geo_lookup")) {
    const { place } = await rpc("geo.lookup", { lat, lon });
    pointPlace = place ?? {};
    if (sameDataset(place?.dataset, state.system?.dataset)) {
      useWordbook(place.wordbook);
      rememberName(place);
    }
  } else pointPlace = {};
  renderLookup("point-place", pointPlace);
});

async function loadHistoryMap() {
  historyVisible = true;
  $("history-stage").hidden = $("history-status").hidden = $("history-controls").hidden = false;
  try {
    await loadMap(historyMap);
  } catch (error) {
    historyVisible = false;
    $("history-stage").hidden = $("history-status").hidden = $("history-controls").hidden = true;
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
      throw new Error(t("ダウンロードのサイズが一致しません。"));
    offset += result.bytes;
    if (result.eof) break;
  }
  if (offset !== file.size) throw new Error(t("ファイルを最後まで受信できませんでした。"));
  const url = URL.createObjectURL(new Blob(parts, { type: "application/octet-stream" }));
  const anchor = document.createElement("a");
  anchor.download = file.name;
  anchor.href = url;
  document.body.append(anchor);
  anchor.click();
  anchor.remove();
  setTimeout(() => URL.revokeObjectURL(url), 2000);
  $("file-status").textContent = t("取得完了 · ") + integer(offset) + " B";
});

async function loadSettings() {
  info = await rpc("sys.info");
  if (supported("settings_read")) config = (await rpc("cfg.get")).values;
  if (supported("geo_lookup") && state.system?.dataset) {
    dataset = await rpc("geo.dataset");
    useWordbook(dataset.wordbook);
  } else dataset = null;
  renderSettings();
}
$("settings-refresh").onclick = () => run(loadSettings);
$("reboot").onclick = () => {
  if (!window.confirm(t("Geoputerを再起動しますか？"))) return;
  run(async () => {
    await rpc("sys.reboot");
    client.disconnect();
    reset();
    notice(t("再起動を受け付けました。端末の起動後に接続してください。"));
  });
};

render();
drawFileList();
renderSettings();
setInterval(updateClock, 250);
bindLocale(() => {
  format = new Intl.NumberFormat(locale());
  sample?.publish();
  if (sample) {
    if (dataset) dataset = sample.dataset();
    useWordbook(locale());
    if (liveMap.grid) updateMap(liveMap);
    if (historyMap.grid) updateMap(historyMap);
  }
  if (liveMap.grid) renderMapStatus(liveMap, $("map-status"));
  if (historyMap.grid) renderMapStatus(historyMap, $("history-status"));
  renderLookup("map-place", mapPlace);
  renderLookup("point-place", pointPlace);
  render();
  renderSettings();
  renderFile();
  renderPoint();
  drawFileList();
});
if (document.documentElement.hasAttribute("data-sample-default")) void run(useSample);
