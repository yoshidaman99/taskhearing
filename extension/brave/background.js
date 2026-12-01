// TaskHearing for Brave: the service worker.
// Keeps one Native Messaging connection to th_native_host.exe (stdin/stdout, no network), stores the
// latest state for the popup, sets the badge, mirrors alarms as notifications, and turns the site
// blocker on during Focus Time.

const HOST = "com.taskhearing.bridge";
let port = null;
let lastState = null;

function connect() {
  if (port) return port;
  try {
    port = chrome.runtime.connectNative(HOST);
  } catch (e) {
    setStatus(false, String(e));
    return null;
  }
  port.onMessage.addListener(onHostMessage);
  port.onDisconnect.addListener(() => {
    const err = chrome.runtime.lastError ? chrome.runtime.lastError.message : "The helper stopped";
    port = null;
    setStatus(false, err);
    chrome.action.setBadgeText({ text: "" });
    setIconKind("plain");
    applyBlocking(null);
  });
  return port;
}

function setStatus(connected, error) {
  chrome.storage.session.set({ connected, error: error || "" });
}

function onHostMessage(msg) {
  if (msg.type === "state") {
    lastState = msg;
    chrome.storage.session.set({ state: msg, connected: true, error: "", at: Date.now() });
    showLive(msg);
    applyBlocking(msg);
  } else if (msg.type === "alarm") {
    chrome.notifications.create("alarm-" + msg.reminder_id + "-" + msg.at, {
      type: "basic",
      iconUrl: "icons/icon128.png",
      title: msg.title,
      message: "Reminder from TaskHearing",
      priority: 2,
    });
  } else if (msg.type === "error") {
    chrome.storage.session.set({ lastError: msg.error, lastErrorAt: Date.now() });
  }
}

// ---------------------------------------------------------------- toolbar icon
// While a meeting records: the logo gets a red dot and the badge says REC. While the app listens:
// a sea-green dot and ON. Otherwise the plain logo with the number of tasks due today. The dot is
// drawn here, on top of the extension's own logo; nothing is downloaded.

const LIVE_RED = "#c4280b", SEA_GREEN = "#007464", PEACH_RED = "#f15a30";
let iconKind = "";

async function drawIcon(kind) {
  const out = {};
  for (const size of [16, 32]) {
    const bmp = await createImageBitmap(await (await fetch(chrome.runtime.getURL(`icons/icon${size}.png`))).blob());
    const c = new OffscreenCanvas(size, size);
    const g = c.getContext("2d");
    g.drawImage(bmp, 0, 0, size, size);
    if (kind !== "plain") {
      const r = size * 0.21, cx = size - r - 0.5, cy = size - r - 0.5;
      g.beginPath();
      g.arc(cx, cy, r + Math.max(1, size / 16), 0, 2 * Math.PI);
      g.fillStyle = "#ffffff";
      g.fill();
      g.beginPath();
      g.arc(cx, cy, r, 0, 2 * Math.PI);
      g.fillStyle = kind === "meeting" ? LIVE_RED : SEA_GREEN;
      g.fill();
    }
    out[size] = g.getImageData(0, 0, size, size);
  }
  return out;
}

async function setIconKind(kind) {
  if (kind === iconKind) return;
  iconKind = kind;
  try {
    await chrome.action.setIcon({ imageData: await drawIcon(kind) });
  } catch (e) {
    iconKind = "";   // try again with the next state
  }
}

function showLive(msg) {
  const meeting = !!(msg.meeting && msg.meeting.on), listening = !!msg.listening;
  const n = msg.due_today || 0;
  setIconKind(meeting ? "meeting" : listening ? "listening" : "plain");
  if (meeting) {
    chrome.action.setBadgeText({ text: "REC" });
    chrome.action.setBadgeBackgroundColor({ color: LIVE_RED });
  } else if (listening) {
    chrome.action.setBadgeText({ text: "ON" });
    chrome.action.setBadgeBackgroundColor({ color: SEA_GREEN });
  } else {
    chrome.action.setBadgeText({ text: n ? String(n) : "" });
    chrome.action.setBadgeBackgroundColor({ color: PEACH_RED });
  }
  if (chrome.action.setBadgeTextColor) chrome.action.setBadgeTextColor({ color: "#ffffff" });
  const live = meeting ? `\nRecording a meeting: ${msg.meeting.title}` : listening ? "\nListening" : "";
  chrome.action.setTitle({ title: "TaskHearing" + live + (n ? `\n${n} due today` : "") + (msg.now && msg.now.title ? `\nNow: ${msg.now.title}` : "") });
}

// ---------------------------------------------------------------- site blocker

function cleanSite(s) {
  return s.trim().toLowerCase().replace(/^[a-z]+:\/\//, "").replace(/^www\./, "").split(/[\/?#]/)[0];
}

async function applyBlocking(state) {
  const f = state && state.focus;
  const sites = state && state.block && state.block.on && f && f.running && f.kind === "focus"
    ? [...new Set(state.block.sites.map(cleanSite).filter(Boolean))] : [];
  const old = await chrome.declarativeNetRequest.getDynamicRules();
  const key = sites.join(",");
  if (old.length && old[0].condition && (old.map(r => r.condition.requestDomains[0]).join(",") === key)) return;
  const canRedirect = await chrome.permissions.contains({ origins: ["<all_urls>"] });
  const rules = sites.map((site, i) => ({
    id: i + 1,
    priority: 1,
    action: canRedirect ? { type: "redirect", redirect: { extensionPath: "/blocked.html#" + site } } : { type: "block" },
    condition: { requestDomains: [site], resourceTypes: ["main_frame"] },
  }));
  await chrome.declarativeNetRequest.updateDynamicRules({ removeRuleIds: old.map(r => r.id), addRules: rules });
}

// ---------------------------------------------------------------- popup commands

chrome.runtime.onMessage.addListener((msg, _sender, reply) => {
  if (msg && msg.cmd === "reconnect") {
    if (port) { try { port.disconnect(); } catch (e) {} port = null; }
    reply({ ok: !!connect() });
    return;
  }
  const p = connect();
  if (!p) { reply({ ok: false }); return; }
  try {
    p.postMessage(msg);
    reply({ ok: true });
  } catch (e) {
    reply({ ok: false, error: String(e) });
  }
});

// Stay connected: on start, on install, and every minute in case the helper went away.
chrome.runtime.onStartup.addListener(connect);
chrome.runtime.onInstalled.addListener(() => {
  chrome.alarms.create("keepalive", { periodInMinutes: 1 });
  connect();
});
chrome.alarms.onAlarm.addListener(() => connect());
chrome.notifications.onClicked.addListener(id => chrome.notifications.clear(id));
connect();
