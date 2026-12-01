// TaskHearing popup: Now, today's tasks, today's calendar, quick add, parking lot, site blocker.
// Everything goes through the service worker to the helper; nothing leaves this computer.

const $ = id => document.getElementById(id);
let state = null;
let tick = null;
let shownErrorAt = Date.now();

function send(msg) {
  return chrome.runtime.sendMessage(msg).catch(() => ({ ok: false }));
}

function say(text, isErr) {
  const m = $("msg");
  m.textContent = text;
  m.className = "msg" + (isErr ? " err" : "");
  if (text) setTimeout(() => { if (m.textContent === text) m.textContent = ""; }, 4000);
}

function el(tag, cls, text) {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text !== undefined) e.textContent = text;
  return e;
}

function button(text, onClick, primary) {
  const b = el("button", primary ? "primary" : "", text);
  b.addEventListener("click", onClick);
  return b;
}

function fmt(ms) {
  const s = Math.max(0, Math.round(ms / 1000));
  return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
}

// ---------------------------------------------------------------- Now + timer

function renderNow() {
  const f = state.focus || {}, n = state.now || {};
  const label = $("nowLabel"), title = $("nowTitle"), step = $("nowStep"), btns = $("nowButtons");
  btns.replaceChildren();
  if (f.running && f.kind === "break") {
    title.textContent = "Break";
    step.textContent = "Stand up, stretch, drink some water.";
  } else if (f.running) {
    title.textContent = f.title;
    step.textContent = n.id === f.task_id && n.step ? "→ " + n.step : "";
  } else if (n.id) {
    title.textContent = n.title;
    step.textContent = n.step ? "→ " + n.step : n.first_step ? "→ " + n.first_step : "";
  } else {
    title.textContent = "Pick your tasks for today";
    step.textContent = "In the app or from “All open tasks” below.";
  }
  if (f.running) {
    btns.append(button("+5 min", () => send({ cmd: "extend_focus", minutes: 5 })),
                button("Stop", () => send({ cmd: "stop_focus" })));
    if (f.task_id) btns.append(button("Done", () => send({ cmd: "done", id: f.task_id }), true));
  } else if (n.id) {
    btns.append(button("Focus " + (state.focus_min || 25) + " min", () => send({ cmd: "start_focus", task_id: n.id }), true),
                button("Just start 5 min", () => send({ cmd: "start_focus", task_id: n.id, minutes: 5 })),
                button("Done", () => send({ cmd: "done", id: n.id })));
  }
  updateTimer();
  clearInterval(tick);
  if (f.running) tick = setInterval(updateTimer, 1000);
}

function updateTimer() {
  const f = state.focus || {};
  const ring = $("ring"), arc = $("arc"), label = $("nowLabel");
  const C = 2 * Math.PI * 18;
  arc.style.strokeDasharray = C;
  if (!f.running) {
    ring.classList.remove("over");
    arc.style.strokeDashoffset = C;
    label.textContent = "NOW";
    return;
  }
  const total = f.end_ms - f.start_ms, left = f.end_ms - Date.now();
  arc.style.strokeDashoffset = C * (1 - Math.max(0, left) / total);
  ring.classList.toggle("over", left <= 0 || f.kind === "break");
  label.textContent = (f.kind === "break" ? "BREAK · " : "FOCUS · ") + (left > 0 ? fmt(left) + " left" : "+" + fmt(-left) + (f.flow ? " in flow" : ""));
}

// ---------------------------------------------------------------- lists

function renderLists() {
  const top = $("top3");
  top.replaceChildren();
  for (const t of state.top3 || []) {
    const li = el("li", t.done ? "done" : "");
    const cb = el("input");
    cb.type = "checkbox";
    cb.checked = t.done;
    cb.addEventListener("change", () => send({ cmd: "done", id: t.id, undo: !cb.checked }));
    li.append(cb, el("span", "t", t.title));
    if (t.due) li.append(el("span", "chip", t.due));
    if (!t.done && !(state.focus && state.focus.running)) li.append(button("Focus", () => send({ cmd: "start_focus", task_id: t.id })));
    top.append(li);
  }
  if (!(state.top3 || []).length) top.append(el("li", "muted", "Nothing picked yet. Choose some below."));

  const all = $("all");
  all.replaceChildren();
  const inTop = new Set((state.top3 || []).map(t => t.id));
  for (const t of state.tasks || []) {
    const li = el("li");
    const cb = el("input");
    cb.type = "checkbox";
    cb.addEventListener("change", () => send({ cmd: "done", id: t.id }));
    li.append(cb, el("span", "t", t.title));
    if (t.due) li.append(el("span", "chip" + (t.overdue ? " overdue" : ""), t.due));
    if (!inTop.has(t.id)) li.append(button("+ Today", () => send({ cmd: "top3_add", id: t.id })));
    all.append(li);
  }
  if (!(state.tasks || []).length) all.append(el("li", "muted", "No open tasks."));

  const today = $("today");
  today.replaceChildren();
  for (const e of state.today || []) {
    const li = el("li", e.past ? "past" : "");
    li.append(el("span", "chip time", e.time), el("span", "t", e.title));
    today.append(li);
  }
  if (!(state.today || []).length) today.append(el("li", "muted", "Nothing on the calendar today."));
}

// The header pill: a meeting recording (red) or the app listening (sea green), as on the icon.
function renderLive() {
  const live = $("live"), m = state.meeting || {};
  live.hidden = !m.on && !state.listening;
  live.className = "live" + (m.on ? " rec" : "");
  live.textContent = m.on ? "Recording" : state.listening ? "Listening" : "";
  live.title = m.on ? "Meeting: " + (m.title || "Meeting") : state.listening ? "TaskHearing is listening" : "";
}

function renderFooter() {
  $("appOff").hidden = !!state.app;
  $("inbox").textContent = state.inbox ? state.inbox + " suggested task" + (state.inbox === 1 ? "" : "s") + " in the app's Inbox" : "";
  const b = state.block || { on: false, sites: [] };
  $("blockOn").checked = b.on;
  $("blockInfo").textContent = b.sites.length
    ? (b.on ? "Blocked while focusing: " : "Your list: ") + b.sites.join(", ")
    : "Add sites to block in the app: Settings → Brave.";
  $("listen").disabled = !state.app;
}

function render(s) {
  const connected = s.connected && s.state;
  $("conn").classList.toggle("on", !!connected);
  $("conn").title = connected ? "Connected to TaskHearing" : "Not connected";
  $("setup").hidden = !!connected;
  $("main").hidden = !connected;
  if (!connected) {
    $("setupErr").textContent = s.error || "";
    return;
  }
  state = s.state;
  if (s.lastError && s.lastErrorAt > shownErrorAt && Date.now() - s.lastErrorAt < 5000) {
    shownErrorAt = s.lastErrorAt;
    say(s.lastError, true);
  }
  renderLive();
  renderNow();
  renderLists();
  renderFooter();
}

// ---------------------------------------------------------------- events

$("addForm").addEventListener("submit", async e => {
  e.preventDefault();
  const title = $("addTitle").value.trim();
  if (!title) return;
  const due = $("addDue").value.trim();
  await send({ cmd: "add_task", title, due });
  $("addTitle").value = "";
  $("addDue").value = "";
  say("Added to your tasks" + (due ? " and calendar" : "") + ".");
});
$("parkForm").addEventListener("submit", async e => {
  e.preventDefault();
  const text = $("parkText").value.trim();
  if (!text) return;
  await send({ cmd: "park", text });
  $("parkText").value = "";
  say("Parked. It'll be in the app's parking lot.");
});
$("blockOn").addEventListener("change", async () => {
  const on = $("blockOn").checked;
  // Ask once for permission to show a friendly "blocked" page instead of an error page.
  if (on) await chrome.permissions.request({ origins: ["<all_urls>"] }).catch(() => false);
  send({ cmd: "set_blocking", on });
});
$("listen").addEventListener("click", async () => {
  await send({ cmd: "listen_tab" });
  say("TaskHearing will listen to Brave's sound only. Remember to tell the others you're transcribing.");
});
$("retry").addEventListener("click", () => send({ cmd: "reconnect" }));

chrome.storage.onChanged.addListener((_c, area) => {
  if (area === "session") chrome.storage.session.get(null).then(render);
});
chrome.storage.session.get(null).then(render);
send({ cmd: "state" });  // wakes the worker, connects, and asks for fresh state
