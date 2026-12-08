import { LNS, LnsClient, decodeFeature, hex } from "./lns.mjs";
import { NusClient, NUS } from "./nus.mjs";

const ui = Object.fromEntries(Array.from(document.querySelectorAll("[id]"), node => [node.id, node]));
const commands = document.querySelectorAll("[data-method]");
const targets = document.querySelectorAll("[data-target]");
const supported = window.isSecureContext && Boolean(navigator.bluetooth);
const testParams = new URLSearchParams(window.location.search);
const nusFirstOptionalServices = testParams.get("optional-services") !== "lns-first";
const firstService = testParams.get("primary-service") === "lns" ? LNS : NUS;
ui["filter-lns"].checked = testParams.get("filter") === "lns";
ui["connection-tests"].open = ["filter", "optional-services", "primary-service"]
  .some(parameter => testParams.has(parameter));
let working = false;
let name = "";
let verified = false;
let id = 0;
let subscription = null;
let logger = null;
let logFiles = [];
let logCursors = [];
let olderLogs = null;
let logPointsSupported = null;
let geoSupported = false, rebootSupported = false, maxLookupPoints = 0;
let rectOptions = null;
let pollTrial = null;

function activeLog() {
  const file = logFiles[ui["archive-file"].selectedIndex];
  return file?.readable && file.records > 0 ? file : null;
}

function resetLogList() {
  logFiles = [];
  logCursors = [];
  olderLogs = null;
  logPointsSupported = null;
  ui["archive-file"].replaceChildren();
  ui["archive-point"].hidden = true;
}

function setIssue(message) {
  ui.issue.textContent = message;
  ui.issue.hidden = !message;
}

function log(label, line) {
  const row = document.createElement("li");
  const type = document.createElement("span");
  const text = document.createElement("code");
  row.dataset.time = new Date().toISOString();
  type.textContent = label;
  text.textContent = line;
  row.append(type, text);
  ui.log.prepend(row);
  if (ui.log.childElementCount > 200) ui.log.lastElementChild.remove();
  ui.save.disabled = ui.clear.disabled = false;
}

function render() {
  const ready = client.ready && !pollTrial;
  const lnsReady = lns.ready || lns.waitingForServices;
  const waitingForPin = client.waitingForServices;
  ui.connection.textContent = ready ? `${name || "BLE端末"} / ${verified ? "NUS応答を確認" : "接続中"}`
    : lnsReady ? `${name || "BLE端末"} / LNS接続中`
    : pollTrial?.status ? "NUS再試行テスト"
    : waitingForPin ? "PIN入力後にNUSを開く"
    : working ? "接続中…" : "未接続";
  ui.connection.dataset.tone = ready ? "ok" : "";
  ui.connect.disabled = ui["connect-lns"].disabled = ui["lns-connect"].disabled = ui["connect-poll"].disabled =
    !supported || ready || lnsReady || waitingForPin || working || Boolean(pollTrial);
  ui["filter-lns"].disabled = ui.connect.disabled;
  ui["lns-open-nus"].disabled = !lnsReady || working;
  ui["open-direct-nus"].disabled = !waitingForPin || working || Boolean(pollTrial);
  ui.disconnect.disabled = !client.ready && !lnsReady && !waitingForPin;
  ui["poll-controls"].hidden = !pollTrial?.status;
  ui["poll-status"].textContent = pollTrial?.status ?? "";
  ui["poll-wait"].disabled = working || !pollTrial?.canRetry || (!waitingForPin && !client.ready);
  for (const button of commands) button.disabled = !ready || working;
  ui.send.disabled = !ready || working;
  ui["geo-dataset"].disabled = ui["geo-lookup"].disabled = !ready || working || !geoSupported;
  ui["geo-batch"].disabled = ui["geo-lookup"].disabled || !maxLookupPoints;
  ui.reboot.disabled = !ready || working || !rebootSupported;
  ui.place.disabled = !ready || working || !geoSupported;
  ui["rect-read"].disabled = !ready || working || !rectOptions;
  ui.unsubscribe.disabled = !ready || working || subscription === null;
  ui.subscription.textContent = subscription === null ? "購読なし" : `購読ID ${subscription}`;
  ui["logger-state"].textContent = logger ? `${logger.state} / session ${logger.session ?? "—"}` : "記録状態を読み出してください";
  const browse = ready && !working && logPointsSupported !== false;
  ui["archive-load"].disabled = !browse;
  ui["archive-previous"].disabled = !browse || logCursors.length < 2;
  ui["archive-next"].disabled = !browse || olderLogs === null;
  ui["archive-page"].textContent = logPointsSupported === false ? "このファームウェアはログ閲覧に未対応です"
    : logCursors.length ? logFiles.length ? logCursors.length + " ページ目" : "ログがありません" : "";
  ui["archive-file"].disabled = !browse || !logFiles.length;
  const selected = activeLog();
  const index = ui["archive-index"];
  index.disabled = !browse || !selected;
  index.max = selected ? selected.records : 1;
  const readable = browse && Boolean(selected);
  ui["archive-first"].disabled = !readable || index.valueAsNumber <= 1;
  ui["archive-back"].disabled = !readable || !index.checkValidity() || index.valueAsNumber <= 1;
  ui["archive-read"].disabled = !readable || !index.checkValidity();
  ui["archive-forward"].disabled = !readable || !index.checkValidity() || index.valueAsNumber >= selected?.records;
  ui["archive-last"].disabled = !readable || index.valueAsNumber >= selected?.records;
  for (const button of targets) {
    const action = button.dataset.target === "recording" ? logger?.state === "paused" ? "resume" : "start"
      : button.dataset.target === "paused" ? "pause" : "stop";
    button.disabled = !ready || working || !logger?.actions?.includes(action);
  }
}

function disconnected(deviceName) {
  pollTrial = null;
  verified = false;
  ui["ble-link"].hidden = true;
  geoSupported = rebootSupported = false;
  maxLookupPoints = 0;
  rectOptions = null;
  subscription = null;
  logger = null;
  resetLogList();
  log("切断", deviceName);
  name = "";
  render();
}

const client = new NusClient(navigator.bluetooth, {
  onDisconnect: deviceName => {
    if (pollTrial) log("再試行テスト", "ブラウザから切断イベントを受信");
    disconnected(deviceName);
  },
  onStep: message => log("接続試験", message),
  onMessage: (message, line) => {
    log(message?.event ? "Notify" : Number.isInteger(message?.params?.index) ? "途中結果" : "応答", line);
    const state = message?.data?.logger || message?.result?.state?.logger;
    if (state) { logger = state; render(); }
  },
  onError: error => {
    log("受信エラー", `${error.name}: ${error.message}`);
    setIssue(error.message);
  },
});

const lns = new LnsClient(navigator.bluetooth, {
  onDisconnect: disconnected,
  onStep: message => log("接続試験", message),
});

async function run(action) {
  if (working) return;
  working = true;
  setIssue("");
  render();
  try {
    await action();
  } catch (error) {
    if (error.name !== "AbortError") {
      const message = error.message || String(error);
      log("エラー", `${error.name}: ${message}`);
      setIssue(message);
    }
  } finally {
    if (!client.ready) { subscription = null; logger = null; resetLogList(); }
    working = false;
    render();
  }
}

async function send(line, options) {
  log("送信", line);
  const message = await client.exchange(line, options);
  if (Number.isInteger(message.result?.subscription)) subscription = message.result.subscription;
  if (message.result?.unsubscribed) subscription = null;
  if (Array.isArray(message.result?.capabilities)) {
    const { ble } = message.result;
    const link = ui["ble-link"];
    link.hidden = !ble;
    if (ble) {
      link.textContent = `ATT MTU ${ble.mtu} B · 通知上限 ${ble.payload} B · 接続間隔 ${ble.period / 1000} ms · レイテンシ ${ble.latency} · 監視タイムアウト ${ble.timeout} ms`;
    }
    const capabilities = message.result.capabilities;
    logPointsSupported = capabilities.includes("log_points");
    geoSupported = capabilities.includes("geo_lookup");
    rebootSupported = capabilities.includes("reboot");
    maxLookupPoints = message.result.limits?.lookups ?? 0;
    rectOptions = capabilities.includes("geo_rect") ? message.result.map?.rect : null;
    if (rectOptions) {
      ui["rect-width"].max = rectOptions.columns;
      ui["rect-height"].max = rectOptions.rows;
      for (const option of ui["rect-encoding"].options) option.disabled = !rectOptions.encodings.includes(option.value);
      if (ui["rect-encoding"].selectedOptions[0]?.disabled) ui["rect-encoding"].value = "raw";
    }
  }
  return message;
}

async function verifyConnection(lnsFirst) {
  verified = false;
  const route = lnsFirst ? "LN Feature 読出し → NUS"
    : firstService === LNS ? "LNSサービス取得 → NUS" : "直接NUS";
  log("試験", route);
  name = await client.connect({
    lnsFirst, lnsFilter: ui["filter-lns"].checked, nusFirstOptionalServices, firstService,
    waitForPin: true,
  });
  if (!name) return;
  log("接続試験", "GATT接続完了。PIN入力を待つ");
}

async function verifyNus(request = () => rpc("sys.info")) {
  log("接続", name);
  const reply = await request();
  if (reply.error) throw new Error(reply.error.data?.reason ?? reply.error.message);
  verified = client.ready;
  if (verified) log("確認", "sys.info の応答を受信");
}

async function tryOpeningNus(trial) {
  ++trial.attempt;
  try {
    if (!client.ready) {
      trial.status = `NUSを取得中（${trial.attempt}回目）`;
      log("再試行テスト", trial.status);
      render();
      await client.openServices({ keepConnectionOnError: true });
    }
    trial.status = `sys.infoを確認中（${trial.attempt}回目）`;
    log("再試行テスト", trial.status);
    render();
    await verifyNus(() => send("/sys.info", { keepConnectionOnError: true }));
  } catch (error) {
    const connected = client.waitingForServices || client.ready;
    log("再試行エラー", `${trial.status} / ${error.name}: ${error.message} / GATT ${connected ? "接続中" : "未接続"}`);
    if (pollTrial !== trial || !connected) return false;
    trial.canRetry = error.name !== "TimeoutError";
    trial.status = trial.canRetry
      ? "NUSの確認に失敗しました。PINを入力しながら再試行するか、接続をキャンセルしてください。"
      : "GATT操作がタイムアウトしました。接続をキャンセルしてください。";
    render();
    return false;
  }
  pollTrial = null;
  log("再試行テスト", `${trial.attempt}回目でNUS応答を確認`);
  return true;
}

ui["connect-poll"].addEventListener("click", () => run(async () => {
  verified = false;
  log("再試行テスト", "直接NUS / 初回エラー時も接続を維持");
  name = await client.connect({
    lnsFilter: false, nusFirstOptionalServices: true, firstService: NUS, waitForPin: true,
  });
  if (!name || !client.waitingForServices) return;
  pollTrial = { attempt: 0, status: "", canRetry: false };
  await tryOpeningNus(pollTrial);
}));

ui["poll-wait"].addEventListener("click", () => run(async () => {
  const trial = pollTrial;
  if (!trial?.canRetry) return;
  log("再試行テスト", "1秒間隔の再試行を開始");
  while (pollTrial === trial && trial.canRetry && (client.waitingForServices || client.ready)) {
    trial.status = "PIN入力待ち。1秒後に再試行します。";
    render();
    await new Promise(resolve => setTimeout(resolve, 1000));
    if (pollTrial !== trial || (!client.waitingForServices && !client.ready)) return;
    if (await tryOpeningNus(trial)) return;
  }
}));

ui.connect.addEventListener("click", () => run(() => verifyConnection(false)));
ui["connect-lns"].addEventListener("click", () => run(() => verifyConnection(true)));
ui["open-direct-nus"].addEventListener("click", () => run(async () => {
  log("接続試験", "PIN入力後にNUSを開く");
  await client.openServices();
  await verifyNus();
}));

ui["lns-connect"].addEventListener("click", () => run(async () => {
  log("試験", "LNSページと同じ手順で接続");
  name = await lns.connect({ optionalServices: [NUS], waitForPin: true });
  if (name) log("接続試験", "GATT接続完了。PIN入力を待つ");
}));

ui["lns-open-nus"].addEventListener("click", () => run(async () => {
  verified = false;
  if (lns.waitingForServices) await lns.openService();
  log("接続試験", "LN Feature で認証を確認");
  const value = await lns.readFeature();
  log("応答", `LN Feature 応答 ${hex(value)}`);
  if (!decodeFeature(value).matchesGeoputer) throw new Error("GeoputerのLN Featureと異なる値を受信しました");
  log("接続試験", "認証を確認した接続でNUSを開く");
  await client.attach(lns.releaseDevice());
  await verifyNus();
}));

function cancelConnection() {
  if (!client.ready && !client.waitingForServices && !lns.ready && !lns.waitingForServices) return;
  if (pollTrial) log("再試行テスト", "利用者が接続をキャンセル");
  lns.disconnect();
  client.disconnect();
  disconnected(name);
}

ui.disconnect.addEventListener("click", cancelConnection);
ui["poll-cancel"].addEventListener("click", cancelConnection);

function rpc(method, params) {
  return send(JSON.stringify({ jsonrpc: "2.0", id: ++id, method, params }));
}

for (const button of commands) button.addEventListener("click", () => run(() => {
  const method = button.dataset.method;
  if (!method.startsWith("live.")) return rpc(method);
  const topics = ["gps","system","logger","place"].filter(topic => ui[topic].checked && (topic !== "place" || geoSupported));
  if (method === "live.get") return rpc(method, topics.length ? { topics } : undefined);
  if (!topics.length) throw new Error("購読するトピックを選んでください");
  if (!ui.interval.checkValidity()) throw new Error("通知周期は0以上の整数で入力してください");
  const params = { topics };
  if (ui.interval.value !== "") params.interval = ui.interval.valueAsNumber;
  return rpc(method, params);
}));

ui["geo-dataset"].addEventListener("click", () => run(() => rpc("geo.dataset")));
ui["geo-form"].addEventListener("submit", event => {
  event.preventDefault();
  run(async () => {
    const points = ui["geo-points"].value.trim().split(/\n/).map(line => {
      const parts = line.split(",").map(value => value.trim());
      const [lat, lon] = parts.map(Number);
      if (parts.length !== 2 || parts.some(value => !value) ||
          !(Math.abs(lat) <= 90) || !(Math.abs(lon) <= 180)) {
        throw new Error("1行に緯度,経度を入力してください。");
      }
      return { lat: Math.round(lat * 1e7), lon: Math.round(lon * 1e7) };
    });
    if (event.submitter === ui["geo-batch"]) {
      if (points.length > maxLookupPoints) throw new Error(`最大${maxLookupPoints}点まで入力できます。`);
      await rpc("geo.batch", { points });
    } else {
      if (points.length !== 1) throw new Error("1点だけ入力してください。");
      await rpc("geo.lookup", points[0]);
    }
  });
});
ui["rect-form"].addEventListener("submit", event => {
  event.preventDefault();
  run(async () => {
    const width = ui["rect-width"].valueAsNumber, height = ui["rect-height"].valueAsNumber;
    if (!rectOptions || width * height > rectOptions.area) throw new Error("セル数が対応上限を超えています");
    const lat = Math.round(ui["rect-lat"].valueAsNumber * 1e7);
    const lon = Math.round(ui["rect-lon"].valueAsNumber * 1e7);
    const encoding = ui["rect-encoding"].value;
    const canvas = ui["rect-map"];
    canvas.width = width;
    canvas.height = height;
    canvas.hidden = false;
    const context = canvas.getContext("2d");
    const row = context.createImageData(width, 1);
    let received = 0, bytes = 0;
    ui["rect-result"].textContent = "地図を取得中…";
    const begin = performance.now();
    const request = JSON.stringify({ jsonrpc: "2.0", id: ++id, method: "geo.rect",
                                     params: { lat, lon, width, height, encoding } });
    const reply = await send(request, {
      timeoutMs: 15 * 60 * 1000,
      onRectRow(grid, y, codes, payloadBytes) {
        if (grid.width !== width || grid.height !== height) throw new Error("地図の寸法が一致しません");
        for (let x = 0; x < codes.length; ++x) {
          const code = codes[x];
          const color = code ? Math.imul(code, 2654435761) >>> 0 : 0;
          const offset = x * 4;
          row.data[offset] = color >>> 24;
          row.data[offset + 1] = (color >>> 16) & 255;
          row.data[offset + 2] = (color >>> 8) & 255;
          row.data[offset + 3] = 255;
        }
        context.putImageData(row, 0, y);
        received += codes.length;
        bytes = payloadBytes;
        ui["rect-result"].textContent = `${received} / ${width * height}セル · ${bytes} B`;
      },
    });
    if (reply.error) throw new Error(reply.error.data?.reason ?? reply.error.message);
    if (reply.result?.cells !== width * height || received !== width * height)
      throw new Error("地図の取得件数が一致しません");
    ui["rect-result"].textContent = `${received}セル · ${bytes} B · ${((performance.now() - begin) / 1000).toFixed(1)}秒`;
  });
});

ui.reboot.addEventListener("click", () => {
  if (window.confirm("Geoputerを再起動しますか？")) run(() => rpc("sys.reboot"));
});

for (const button of targets) button.addEventListener("click", () => run(async () => {
  const state = button.dataset.target;
  const params = { state };
  if (logger?.state !== "stopped" && logger?.session) params.session = logger.session;
  await rpc("log.set",params);
  await rpc("log.get");
}));

async function loadLogs(cursors) {
  const message = await rpc("fs.list", { directory: "logs", cursor: cursors.at(-1) });
  if (message.error) throw new Error(message.error.data?.reason ?? message.error.message);
  logFiles = message.result.files;
  logCursors = cursors;
  olderLogs = message.result.continuation;
  ui["archive-file"].replaceChildren(...logFiles.map(file => {
    const suffix = file.readable ? "" : " / 利用不可";
    const points = file.records === null ? "—" : file.records;
    return new Option(file.name + " / " + points + " 点" + suffix);
  }));
  ui["archive-index"].value = 1;
  ui["archive-point"].hidden = true;
}

async function readLogPoint(pointNumber) {
  const file = activeLog();
  if (!file || !Number.isInteger(pointNumber) || pointNumber < 1 || pointNumber > file.records) return;
  const message = await rpc("log.point", { file: file.id, version: file.version,
                                           index: pointNumber - 1 });
  if (message.error) throw new Error(message.error.data?.reason ?? message.error.message);
  ui["archive-index"].value = pointNumber;
  ui["archive-point"].textContent = JSON.stringify(message.result.point, null, 2);
  ui["archive-point"].hidden = false;
}

ui["archive-load"].addEventListener("click", () => run(() => loadLogs([null])));
ui["archive-previous"].addEventListener("click", () => run(() => loadLogs(logCursors.slice(0, -1))));
ui["archive-next"].addEventListener("click", () => run(() => loadLogs([...logCursors, olderLogs])));
ui["archive-file"].addEventListener("change", () => {
  ui["archive-index"].value = 1;
  ui["archive-point"].hidden = true;
  render();
});
ui["archive-index"].addEventListener("input", render);
ui["archive-form"].addEventListener("submit", event => {
  event.preventDefault();
  run(() => readLogPoint(ui["archive-index"].valueAsNumber));
});
ui["archive-first"].addEventListener("click", () => run(() => readLogPoint(1)));
ui["archive-back"].addEventListener("click", () => run(() => readLogPoint(ui["archive-index"].valueAsNumber - 1)));
ui["archive-forward"].addEventListener("click", () => run(() => readLogPoint(ui["archive-index"].valueAsNumber + 1)));
ui["archive-last"].addEventListener("click", () => run(() => readLogPoint(activeLog()?.records)));

ui.unsubscribe.addEventListener("click", () => run(() => rpc("live.unsub", { subscription: subscription })));
ui["raw-form"].addEventListener("submit", event => {
  event.preventDefault();
  run(async () => {
    const line = ui.command.value;
    let request;
    try { request = JSON.parse(line); } catch { /* The test console also sends invalid input. */ }
    if (!["fs.read", "geo.block"].includes(request?.method)) return send(line);
    const parts = [];
    let received = 0;
    const reply = await send(line, {
      timeoutMs: 15 * 60 * 1000,
      onBinaryChunk(_header, chunk) {
        parts.push(chunk);
        received += chunk.length;
      },
    });
    if (reply.error) throw new Error(reply.error.data?.reason ?? reply.error.message);
    if (received !== reply.result?.bytes) throw new Error("バイナリ応答のバイト数が一致しません");
    if (!received) return;
    const name = request.method === "geo.block" ? "geoputer-block.gi01" :
      (String(request.params.file).split("/").at(-1) || "geoputer-file");
    const filename = request.method === "fs.read" && (request.params.offset || !reply.result.eof)
      ? `${name}.${request.params.offset}.part` : name;
    download(new Blob(parts, { type: "application/octet-stream" }), filename);
  });
});

ui.clear.addEventListener("click", () => {
  ui.log.replaceChildren();
  ui.save.disabled = ui.clear.disabled = true;
});

ui.save.addEventListener("click", () => {
  const entries = Array.from(ui.log.children, row => ({
    utc: row.dataset.time,
    type: row.children[0].textContent,
    text: row.children[1].textContent,
  })).reverse();
  download(new Blob([JSON.stringify(entries, null, 2)], { type: "application/json" }), "geoputer-nus-log.json");
});

function download(blob, filename) {
  const url = URL.createObjectURL(blob);
  const anchor = document.createElement("a");
  anchor.href = url;
  anchor.download = filename;
  anchor.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

if (!supported) setIssue(window.isSecureContext
  ? "このブラウザーではWeb Bluetoothを利用できません。"
  : "Web Bluetoothを使うにはHTTPSまたはlocalhostで開いてください。");
render();
