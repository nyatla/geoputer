import { LnsClient, decodeFeature, decodeLocation, hex } from "./lns.mjs";
import { NusClient, NUS } from "./nus.mjs";

const ui = Object.fromEntries(Array.from(document.querySelectorAll("[id]"), element => [element.id, element]));
const maxEntries = 200;
const entries = [];
const supported = window.isSecureContext && Boolean(navigator.bluetooth);
let working = "";
let serviceName = "";
let featureText = "";
let featureVerified = false;
let count = 0;
let lastArrival = null;

const timeFormat = new Intl.DateTimeFormat("ja-JP", {
  hour: "2-digit", minute: "2-digit", second: "2-digit", fractionalSecondDigits: 3, hourCycle: "h23",
});

function log(kind, message, detail = {}) {
  const time = new Date();
  entries.push({ time: time.toISOString(), kind, message, ...detail });
  const row = document.createElement("li");
  if (kind === "error") row.dataset.tone = "error";
  const stamp = document.createElement("time");
  stamp.className = "log-time";
  stamp.dateTime = time.toISOString();
  stamp.textContent = timeFormat.format(time);
  const body = document.createElement("span");
  body.textContent = message;
  row.append(stamp, body);
  ui.log.querySelector(".empty")?.remove();
  ui.log.prepend(row);
  if (entries.length > maxEntries) {
    entries.shift();
    ui.log.lastElementChild.remove();
  }
  ui.save.disabled = ui.clear.disabled = false;
}

function issue(message) {
  ui.issue.textContent = message;
  ui.issue.hidden = !message;
}

function render() {
  const ready = client.ready;
  const waiting = client.waitingForServices;
  ui.connection.textContent = working || (ready ? `${serviceName} に接続中`
    : waiting ? "PIN入力後にLNSを開く" : "未接続");
  ui.connection.dataset.tone = ready && !working ? "ok" : "";
  ui.service.textContent = ready ? "Read / Notify を確認" : "—";
  ui.features.textContent = featureText || "—";
  ui.subscription.textContent = client.subscribed ? "購読中" : "停止中";
  ui.connect.disabled = !supported || ready || waiting || Boolean(working);
  ui["open-lns"].disabled = !waiting || Boolean(working);
  ui.disconnect.disabled = (!ready && !waiting) || Boolean(working);
  ui.read.disabled = !ready || Boolean(working);
  ui["test-nus"].disabled = !ready || !featureVerified || Boolean(working);
  ui.start.disabled = !ready || client.subscribed || Boolean(working);
  ui.stop.disabled = !ready || !client.subscribed || Boolean(working);
}

function updateFix(label, tone = "") {
  if (ui.fix.textContent !== label) ui.fix.textContent = label;
  ui.fix.dataset.tone = tone;
}

function resetPacket() {
  count = 0;
  lastArrival = null;
  ui.count.textContent = "0";
  for (const name of ["latitude", "longitude", "interval", "received", "flags", "raw"])
    ui[name].textContent = "—";
  updateFix("受信待ち");
}

function receive(view) {
  const now = performance.now();
  const interval = lastArrival === null ? null : Math.round(now - lastArrival);
  lastArrival = now;
  const raw = hex(view);
  ui.count.textContent = String(++count);
  ui.received.textContent = timeFormat.format(new Date());
  ui.interval.textContent = interval === null ? "—" : `${interval} ms`;
  ui.raw.textContent = raw;
  ui.latitude.textContent = ui.longitude.textContent = "—";
  ui.flags.textContent = view.byteLength < 2 ? "—" :
    `0x${view.getUint16(0, true).toString(16).padStart(4, "0").toUpperCase()}`;
  try {
    const position = decodeLocation(view);
    if (position.fixed) {
      const lat = position.latitude.toFixed(7);
      const lon = position.longitude.toFixed(7);
      updateFix("FIX", "ok");
      ui.latitude.textContent = lat;
      ui.longitude.textContent = lon;
      log("location", `FIX ${lat}, ${lon} / ${raw}`, { raw, intervalMs: interval, ...position });
    } else {
      updateFix("測位待ち");
      log("location", `測位待ち / ${raw}`, { raw, intervalMs: interval, ...position });
    }
  } catch (error) {
    updateFix("通知エラー", "error");
    log("error", `${error.message} / ${raw}`, { raw, intervalMs: interval });
  }
}

function disconnected(name) {
  featureText = "";
  featureVerified = false;
  lastArrival = null;
  updateFix("切断");
  log("connection", `${name} との接続が終了しました`);
  render();
}

const client = new LnsClient(navigator.bluetooth, { onPacket: receive, onDisconnect: disconnected });

async function run(message, action) {
  if (working) return;
  working = message;
  issue("");
  render();
  try {
    await action();
  } catch (error) {
    if (error.name !== "AbortError") {
      if (error.name === "TimeoutError" && client.connecting) {
        client.disconnect();
        disconnected(serviceName);
      }
      issue(error.message || String(error));
      log("error", error.message || String(error), { name: error.name });
    }
  } finally {
    working = "";
    render();
  }
}

ui.connect.addEventListener("click", () => run("接続中…", async () => {
  const device = await client.connect({ optionalServices: [NUS], waitForPin: true });
  if (!device) {
    log("connection", "端末の選択が終了しました");
    return;
  }
  serviceName = device;
  featureText = "";
  resetPacket();
  log("connection", `${serviceName} とGATT接続。PIN入力を待ちます`);
}));

ui["open-lns"].addEventListener("click", () => run("LNSを開いています…", async () => {
  await client.openService();
  log("connection", `${serviceName} に接続。LNS の Read / Notify を確認しました`);
}));

ui.disconnect.addEventListener("click", () => {
  client.disconnect();
  issue("");
  disconnected(serviceName);
});

ui.read.addEventListener("click", () => run("機能を読出し中…", async () => {
  featureText = "";
  featureVerified = false;
  const value = await client.readFeature();
  const raw = hex(value);
  featureText = raw;
  const feature = decodeFeature(value);
  if (feature.matchesGeoputer) {
    featureVerified = true;
    featureText += "／位置に対応";
    log("feature", `LN Feature / ${raw} / 位置に対応`, feature);
  } else {
    const message = `LN Feature が現行Geoputerの値（04 00 00 00）と異なります / ${raw}`;
    issue(message);
    log("error", message, feature);
  }
}));

ui["test-nus"].addEventListener("click", () => run("NUSを確認中…", async () => {
  if (client.subscribed) await client.stop();
  const device = client.releaseDevice();
  const nus = new NusClient(navigator.bluetooth, {
    onStep: message => log("nus", message),
    onMessage: (_message, line) => log("nus", line),
    onError: error => log("error", error.message),
    onDisconnect: () => log("error", "NUSの確認中にBLE接続が切れました"),
  });
  try {
    await nus.attach(device);
    log("nus", "NUS通知購読完了。sys.info を送信");
    const reply = await nus.exchange(JSON.stringify({ jsonrpc: "2.0", id: 1, method: "sys.info" }));
    if (reply.error) throw new Error(reply.error.data?.reason ?? reply.error.message);
    log("nus", "sys.info の応答を受信");
  } finally {
    nus.disconnect();
    disconnected(serviceName);
  }
}));

ui.start.addEventListener("click", () => run("購読を開始中…", async () => {
  lastArrival = null;
  updateFix("受信待ち");
  await client.start();
  log("subscription", "Location and Speed の購読を開始しました");
}));

ui.stop.addEventListener("click", () => run("購読を停止中…", async () => {
  await client.stop();
  updateFix("購読停止");
  log("subscription", "Location and Speed の購読を停止しました");
}));

ui.clear.addEventListener("click", () => {
  entries.length = 0;
  const item = document.createElement("li");
  item.className = "empty";
  item.textContent = "イベントがここに表示されます。";
  ui.log.replaceChildren(item);
  ui.save.disabled = ui.clear.disabled = true;
});

ui.save.addEventListener("click", () => {
  const url = URL.createObjectURL(new Blob([JSON.stringify(entries, null, 2)], { type: "application/json" }));
  const anchor = document.createElement("a");
  anchor.href = url;
  anchor.download = "geoputer-lns-log.json";
  anchor.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
});

if (!supported) {
  issue(window.isSecureContext
    ? "このブラウザーではWeb Bluetoothを利用できません。AndroidまたはPCのChromeを使用してください。"
    : "Web Bluetoothを使うにはHTTPSまたはlocalhostで開いてください。");
}
render();
