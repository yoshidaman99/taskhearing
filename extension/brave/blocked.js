// The page shown instead of a blocked site during Focus Time.
const site = decodeURIComponent(location.hash.slice(1));
if (site) document.getElementById("site").textContent = site + " can wait";
document.getElementById("back").addEventListener("click", () => {
  if (history.length > 1) history.back();
  else window.close();
});

function show(s) {
  const f = s.state && s.state.focus;
  if (!f || !f.running) {
    document.getElementById("task").textContent = "Focus Time is over. The site is open again.";
    document.getElementById("left").textContent = "";
    return;
  }
  document.getElementById("task").textContent = f.title;
  const left = Math.max(0, Math.round((f.end_ms - Date.now()) / 1000));
  document.getElementById("left").textContent = Math.floor(left / 60) + ":" + String(left % 60).padStart(2, "0") + " left";
}
chrome.storage.session.get(null).then(s => {
  show(s);
  setInterval(() => chrome.storage.session.get(null).then(show), 1000);
}).catch(() => {});
