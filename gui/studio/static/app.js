"use strict";
// LOKI Studio front end: program tiles, config form generated from JSON,
// run control with live log, and result viewer (plots, chart, protocol, CSV, log).

const $ = (id) => document.getElementById(id);
const S = {
  state: null,       // /api/state
  mod: null,         // /api/module result
  defaults: null,    // default config of current module (for "changed" marks)
  config: null,      // edited config
  dir: "",           // current directory in the input browser
  run: null,         // current run snapshot
  pollTimer: 0,
  outputs: null,
  sel: { protocol: "", csv: "", log: "" },
  chart: null,       // chart tab state, see resetChart()
};

// ------------------------------------------------------------------ helpers

const hasDownload = (program) => ["gnss", "gnss_qc", "tropo", "iono"].includes(program);

async function api(path, body) {
  const opt = body === undefined ? {} : {
    method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body),
  };
  const r = await fetch(path, opt);
  const j = await r.json().catch(() => ({ error: `HTTP ${r.status}` }));
  // Errors always come with a non-2xx status; a run snapshot may carry an "error" text.
  if (!r.ok) throw new Error(j.error || `HTTP ${r.status}`);
  return j;
}

function el(tag, attrs, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs || {})) {
    if (k === "class") e.className = v;
    else if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
    else if (v !== undefined && v !== null && v !== false) e.setAttribute(k, v === true ? "" : v);
  }
  for (const k of kids.flat()) if (k !== null && k !== undefined) e.append(k);
  return e;
}

let toastTimer = 0;
function toast(msg, isErr) {
  const t = $("toast");
  t.textContent = msg;
  t.className = isErr ? "err" : "";
  t.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => (t.hidden = true), isErr ? 6000 : 2500);
}

function fmtSize(n) {
  if (n < 1024) return n + " B";
  if (n < 1048576) return (n / 1024).toFixed(1) + " kB";
  return (n / 1048576).toFixed(1) + " MB";
}

const q = encodeURIComponent;
const MAX_LOG_CHUNKS = 400;   // poll chunks kept in the Log tab (older ones are dropped)
const isObj = (v) => v !== null && typeof v === "object" && !Array.isArray(v);
const clone = (v) => JSON.parse(JSON.stringify(v));

function getAt(obj, path) {
  return path.reduce((o, k) => (o === undefined || o === null ? undefined : o[k]), obj);
}
function setAt(obj, path, val) {
  let o = obj;
  for (let i = 0; i < path.length - 1; i++) {
    if (!isObj(o[path[i]])) o[path[i]] = {};
    o = o[path[i]];
  }
  o[path[path.length - 1]] = val;
}

// ------------------------------------------------------------------ home

async function loadState() { showState(await api("/api/state")); }

function showState(state) {
  S.state = state;
  renderProjects();
  $("ver").textContent = "v" + S.state.version;
  const pr = S.state.settings.problems;
  $("problems").hidden = !pr.length;
  $("problems").textContent = pr.join("\n");
  const st = S.state.settings;
  $("paths").textContent =
    `LOKI root:  ${st.loki_root}\nBinaries:   ${st.build_dir || "(not found)"}\n` +
    `Workspace:  ${st.workspace}\nProjects:   ${st.projects_dir}\nExtra PATH: ${st.extra_path.join("; ") || "-"}\n` +
    `Change them in ${st.settings_file}`;
  const root = $("groups");
  root.replaceChildren();
  for (const g of S.state.groups) {
    const tiles = g.modules.map((m) =>
      el("button", { class: "tile", onclick: () => openModule(m.id) },
        el("span", { class: "t-title" }, m.title),
        el("span", { class: "t-desc" }, m.description),
        m.binary_found ? null : el("span", { class: "t-badge" }, "binary not built")));
    root.append(el("section", { class: "group" }, el("h2", {}, g.title), el("div", { class: "tiles" }, tiles)));
  }
}

// ------------------------------------------------------------------ projects

const DEFAULT_PROJECT = "Default workspace";

function renderProjects() {
  const cur = S.state.settings.project;
  $("projectSel").replaceChildren(...S.state.projects.map((p) =>
    el("option", { value: p.name, selected: p.name === cur }, p.name || DEFAULT_PROJECT)));
  const p = S.state.projects.find((x) => x.name === cur);
  $("projectInfo").textContent = [p?.description, S.state.settings.workspace].filter(Boolean).join("  |  ");
}

async function openProject() {
  const name = $("projectSel").value;
  try { showState(await api("/api/project/open", { name })); } catch (e) {
    toast(e.message, true);
    loadState().catch(() => {});
    return;
  }
  toast("Opened " + (name || DEFAULT_PROJECT));
}

function toggleNewProject(show) {
  $("newProject").hidden = !show;
  if (!show) return;
  $("newProject").reset();
  previewProjectPath();
  $("npName").focus();
}

function previewProjectPath() {
  $("npWhere").textContent = S.state ? `${S.state.settings.projects_dir}/${$("npName").value.trim()}` : "";
}

async function createProject(ev) {
  ev.preventDefault();
  const name = $("npName").value.trim();
  try {
    showState(await api("/api/project/create",
      { name, description: $("npDesc").value, gnss: $("npGnss").checked }));
  } catch (e) { toast(e.message, true); return; }
  toggleNewProject(false);
  toast(`Project ${name} created. Copy your data into its INPUT folder.`);
}

async function openFolder(which) {
  try { await api("/api/folder", { which, project: S.state.settings.project }); } catch (e) { toast(e.message, true); }
}

function showHome() {
  stopPolling();
  $("mod").hidden = true;
  $("home").hidden = false;
  history.replaceState(null, "", "/");
  loadState().catch((e) => toast(e.message, true));
}

// ------------------------------------------------------------------ program view

async function openModule(id) {
  try {
    S.mod = await api("/api/module?id=" + q(id));
  } catch (e) { toast(e.message, true); return; }
  S.defaults = clone(S.mod.config);
  S.config = clone(S.mod.config);
  S.run = null;
  S.outputs = null;
  $("home").hidden = true;
  $("mod").hidden = false;
  history.replaceState(null, "", "#" + id);
  const m = S.mod.module;
  $("modProject").textContent = S.mod.project || DEFAULT_PROJECT;
  $("modTitle").textContent = m.title;
  $("modDesc").textContent = m.description;
  $("cfgSrc").textContent = "config/" + m.config;
  $("cfgSrc").title = m.config_path;
  $("btnRun").disabled = !m.binary_found;
  $("btnDownload").hidden = !hasDownload(id);
  $("btnDownload").disabled = !m.binary_found;
  $("btnRun").title = m.binary_found ? m.binary : "Not built: " + m.binary;
  $("inKey").textContent = m.input_key ? "sets " + m.input_key : "file is set in the form";
  fillSaved(S.mod.saved);
  setStatus("", "");
  $("log").textContent = "";
  renderForm();
  renderOutputs();
  resetChart();
  loadChartSources(false);
  selectTab("plots");
  S.obsSpans = new Map();     // input value -> {start, end} from the RINEX header
  $("obsWarn").hidden = true;
  $("dateRow").hidden = $("obsRow").hidden = !m.rinex_input;
  $("obsFilter").value = "";
  $("obsOther").checked = false;
  const cur = selectedInputs()[0];
  showSelected();
  $("preview").textContent = "";
  await browse(S.mod.input_start);
  if (cur) previewFile(absInput(cur));
}

function fillSaved(list) {
  const sel = $("savedSel");
  sel.replaceChildren(el("option", { value: "" }, list.length ? "saved configs..." : "no saved configs"),
    ...list.map((n) => el("option", { value: n }, n)));
}

// ------------------------------------------------------------------ input browser

function absInput(rel) {
  if (/^([A-Za-z]:)?[\\/]/.test(rel)) return rel;
  return S.mod.input_base + "/" + rel;
}

// The input key holds one path, or a list when several RINEX files are joined.
function selectedInputs() {
  const key = S.mod.module.input_key;
  const v = key ? getAt(S.config, key.split(".")) : "";
  return (Array.isArray(v) ? v : [v]).filter((s) => typeof s === "string" && s);
}

function showSelected() {
  $("selFile").textContent = selectedInputs().join("\n") || "none";
}

async function browse(dir) {
  let d;
  const rinex = S.mod.module.rinex_input;
  try { d = await api("/api/files?dir=" + q(dir || "") + (rinex ? "&rinex=1" : "")); } catch (e) { toast(e.message, true); return; }
  S.dir = d.path;
  S.parent = d.parent;
  $("dirPath").value = d.path;
  S.listing = d;
  if (rinex) for (const f of d.files) if (f.obs.start) S.obsSpans.set(inputValue(d.path + "/" + f.name), f.obs);
  S.obsPrefix = rinex ? commonPrefix(d.files.filter((f) => f.obs.start).map((f) => f.name)) : "";
  renderList();
}

// Beginning shared by all names, up to the last separator. Converters put the
// name of the first file in front of every name, which would defeat the filter.
function commonPrefix(names) {
  if (names.length < 2) return "";
  let n = 0;
  while (n < names[0].length && names.every((s) => s[n] === names[0][n])) n++;
  while (n > 0 && !/[_.\- ]/.test(names[0][n - 1])) n--;
  return names[0].slice(0, n);
}

// OBS files of the current directory that match the name filter.
function shownObs() {
  const text = $("obsFilter").value.trim().toLowerCase();
  return S.listing.files.filter((f) => f.obs.start && f.name.slice(S.obsPrefix.length).toLowerCase().includes(text));
}

function renderList() {
  const d = S.listing;
  let files = d.files;
  const chosen = new Set(selectedInputs().map((s) => absInput(s).replace(/\\/g, "/")));
  if (S.mod.module.rinex_input) {
    const obs = shownObs();
    const n = obs.filter((f) => chosen.has(d.path + "/" + f.name)).length;
    $("obsCount").textContent = `(${n} of ${obs.length})`;
    $("obsAll").disabled = !obs.length;
    $("obsAll").checked = n > 0 && n === obs.length;
    $("obsAll").indeterminate = n > 0 && n < obs.length;
    showOverlap();
    files = $("obsOther").checked ? d.files.filter((f) => !f.obs.start || obs.includes(f)) : obs;
  }
  const items = [
    ...d.dirs.map((n) => el("div", { class: "item dir", ondblclick: () => browse(d.path + "/" + n),
      onclick: () => browse(d.path + "/" + n) }, n)),
    ...files.map((f) => {
      const p = d.path + "/" + f.name;
      const short = f.obs?.start && S.obsPrefix ? "..." + f.name.slice(S.obsPrefix.length) : f.name;
      return el("div", { title: f.name, class: "item" + (chosen.has(p) ? " sel" : ""), onclick: () => pickFile(p) },
        el("span", {}, short), el("span", { class: "sz" }, fmtSize(f.size)));
    }),
  ];
  $("dirList").replaceChildren(...(items.length ? items : [el("div", { class: "item muted" }, files === d.files ? "(empty)" : "(no RINEX observation files)")]));
}

async function previewFile(p) {
  try {
    const r = await api("/api/preview?path=" + q(p));
    $("preview").textContent = r.lines.join("\n");
    return r;
  } catch (e) { $("preview").textContent = e.message; }
  return null;
}

// Path as written to the config: relative to input_base when the file is inside it.
function inputValue(p) {
  const inDir = S.mod.input_base + "/";
  // Windows paths may differ in letter case (c: vs C:).
  const win = /^[A-Za-z]:/.test(p);
  const under = win ? p.toLowerCase().startsWith(inDir.toLowerCase()) : p.startsWith(inDir);
  return under ? p.slice(inDir.length) : p;
}

function pickFile(p) {
  const key = S.mod.module.input_key;
  const val = inputValue(p);
  if (S.mod.module.rinex_input) { pickRinex(p, val); return; }
  if (key) {
    setAt(S.config, key.split("."), val);
    renderForm();
  }
  if (key) showSelected();
  else $("selFile").textContent = p + "  (not used - set the file in the form)";
  browse(S.dir);
  previewFile(p);
}

// Click adds an observation file to the session, a second click removes it.
async function pickRinex(p, val) {
  const mod = S.mod;
  const r = await previewFile(p);
  if (S.mod !== mod) return;
  const old = selectedInputs();
  if (!old.includes(val) && !r?.obs.start) {
    toast("Not a RINEX observation file - it was not selected.", true);
    return;
  }
  if (r?.obs.start) S.obsSpans.set(val, r.obs);
  setRinex(old.includes(val) ? old.filter((s) => s !== val) : [...old, val]);
}

// Selects all listed OBS files, or clears them when all are selected already.
function pickAllRinex() {
  const vals = shownObs().map((f) => inputValue(S.dir + "/" + f.name));
  const rest = selectedInputs().filter((s) => !vals.includes(s));
  setRinex($("obsAll").checked ? [...rest, ...vals] : rest);
}

function setRinex(list) {
  const now = [...list].sort();
  setAt(S.config, S.mod.module.input_key.split("."), now.length > 1 ? now : now[0] || "");
  const starts = now.map((s) => S.obsSpans.get(s)?.start).filter(Boolean).sort();
  if (starts.length) setObsDate(starts[0].slice(0, 10));
  renderForm();
  showSelected();
  renderList();
}

const SAME_START_MS = 60000;   // without an end time: files that start together overlap

// Files recorded at the same time come from two antennas and must not be joined.
function overlappingPair() {
  const f = selectedInputs().map((s) => ({ name: s.split("/").pop(), ...S.obsSpans.get(s) }))
    .filter((x) => x.start).map((x) => ({ name: x.name, t0: Date.parse(x.start), t1: x.end ? Date.parse(x.end) : NaN }))
    .sort((a, b) => a.t0 - b.t0);
  for (let i = 0; i < f.length; i++) {
    for (let j = i + 1; j < f.length; j++) {
      if (f[j].t0 < f[i].t1 || f[j].t0 - f[i].t0 < SAME_START_MS) return [f[i].name, f[j].name];
    }
  }
  return null;
}

function showOverlap() {
  const pair = overlappingPair();
  $("obsWarn").hidden = !pair;
  if (!pair) return;
  const cut = pair[0].startsWith(S.obsPrefix) && pair[1].startsWith(S.obsPrefix) ? S.obsPrefix.length : 0;
  $("obsWarn").textContent = "Two antennas? These selected files were recorded at the same time: "
    + pair.map((n) => n.slice(cut)).join(" and ") + ". Select files of one antenna only.";
}

const DAY_MS = 86400000;

function setObsDate(iso) {
  const year = Number(iso.slice(0, 4));
  setAt(S.config, ["gnss", "year"], year);
  setAt(S.config, ["gnss", "doy"], Math.round((Date.parse(iso) - Date.UTC(year, 0, 1)) / DAY_MS) + 1);
}

// Calendar date of gnss.year / gnss.doy, kept in step with the form.
function syncObsDate() {
  const g = S.config.gnss;
  if (!S.mod.module.rinex_input || !g) return;
  const t = new Date(Date.UTC(g.year, 0, g.doy));
  const ok = g.year >= 1994 && g.doy >= 1 && t.getUTCFullYear() === g.year;
  if (document.activeElement !== $("obsDate")) $("obsDate").value = ok ? t.toISOString().slice(0, 10) : "";
  $("obsDoy").textContent = ok ? `year ${g.year}, day ${g.doy}` : "invalid year or doy in the form";
}

// ------------------------------------------------------------------ config form

const OTHER = "\u0000other";
const OPTION_LABEL = { "": "(empty)", " ": "space", "\t": "tab", ";": "; semicolon", ",": ", comma" };

function hint(path) { return S.mod.hints[path.join(".")] || {}; }

function arrayKind(arr) {
  if (!arr.length) return "empty";   // type unknown: decided by what the user enters
  if (arr.every((v) => typeof v === "number")) return "num";
  if (arr.every((v) => typeof v === "string")) return "str";
  return "json";
}

function markChanged(row, path) {
  const now = JSON.stringify(getAt(S.config, path));
  const def = JSON.stringify(getAt(S.defaults, path));
  row.classList.toggle("changed", now !== def);
  updateJson();
}

function fieldRow(key, path, val) {
  const h = hint(path);
  const id = "f_" + path.join("__");
  const label = el("label", { for: id, title: (h.help ? h.help + "\n\n" : "") + path.join(".") }, key);
  if (h.help) label.classList.add("has-help");
  let input;
  const row = el("div", { class: "field" });
  const commit = (v) => { setAt(S.config, path, v); markChanged(row, path); };

  if (typeof val === "boolean") {
    input = el("input", { type: "checkbox", id });
    input.checked = val;
    input.addEventListener("change", () => commit(input.checked));
  } else if (typeof val === "number") {
    input = el("input", { type: "number", id, step: "any", value: String(val) });
    input.addEventListener("input", () => {
      const ok = input.value.trim() !== "" && Number.isFinite(Number(input.value));
      input.classList.toggle("bad", !ok);
      if (ok) commit(Number(input.value));
    });
  } else if (typeof val === "string" && h.options) {
    // Options come from the documentation, which may miss values the program
    // accepts: "other value..." lets the user type any string.
    const opts = h.options.includes(val) ? [...h.options] : [val, ...h.options];
    const fill = () => input.replaceChildren(
      ...opts.map((o) => el("option", { value: o }, OPTION_LABEL[o] || o)),
      el("option", { value: OTHER }, "other value..."));
    input = el("select", { id });
    fill();
    input.value = val;
    let last = val;
    input.addEventListener("change", () => {
      if (input.value === OTHER) {
        const v = prompt(`Value for ${path.join(".")}:`, last);
        if (v === null) { input.value = last; return; }
        if (!opts.includes(v)) { opts.unshift(v); fill(); }
        input.value = v;
      }
      last = input.value;
      commit(input.value);
    });
  } else if (typeof val === "string") {
    input = el("input", { type: "text", id, value: val, spellcheck: "false" });
    input.addEventListener("input", () => commit(input.value));
  } else if (Array.isArray(val) && arrayKind(val) !== "json") {
    const kind = arrayKind(val);
    input = el("input", { type: "text", id, value: val.join(", "), spellcheck: "false",
      title: kind === "num" ? "Comma-separated numbers" : "Comma-separated values" });
    input.addEventListener("input", () => {
      const parts = input.value.split(",").map((s) => s.trim()).filter((s) => s !== "");
      const nums = parts.map(Number);
      const asNum = kind === "num" || (kind === "empty" && nums.every(Number.isFinite));
      const ok = !asNum || nums.every(Number.isFinite);
      input.classList.toggle("bad", !ok);
      if (ok) commit(asNum ? nums : parts);
    });
  } else {
    // arrays of objects, null and anything else: raw JSON
    input = el("textarea", { id, spellcheck: "false" });
    input.value = JSON.stringify(val, null, 1);
    input.addEventListener("input", () => {
      try { commit(JSON.parse(input.value)); input.classList.remove("bad"); }
      catch { input.classList.add("bad"); }
    });
  }
  if (h.readonly) input.disabled = true;
  row.append(label, input);
  markChanged(row, path);
  return row;
}

function section(key, path, obj, open) {
  const body = el("div", { class: "sec-body" });
  for (const [k, v] of Object.entries(obj)) {
    const p = [...path, k];
    body.append(isObj(v) ? section(k, p, v, false) : fieldRow(k, p, v));
  }
  const h = hint(path);
  return el("details", { class: "sec", open }, el("summary", { title: h.help || path.join(".") }, key), body);
}

function renderForm() {
  const form = $("form");
  const openKeys = new Set([...form.querySelectorAll(":scope > details[open] > summary")].map((s) => s.textContent));
  const first = !form.childElementCount;
  form.replaceChildren();
  const loose = el("div", { class: "sec-body" });
  for (const [k, v] of Object.entries(S.config)) {
    if (isObj(v)) {
      const open = first ? (k === "input" || k === S.mod.module.id) : openKeys.has(k);
      form.append(section(k, [k], v, open));
    } else {
      loose.append(fieldRow(k, [k], v));
    }
  }
  if (loose.childElementCount) form.prepend(el("details", { class: "sec" }, el("summary", {}, "general"), loose));
  updateJson();
}

function updateJson() {
  $("json").textContent = JSON.stringify(S.config, null, 4);
  syncObsDate();
}

// ------------------------------------------------------------------ run

function setStatus(cls, text) {
  const s = $("runStatus");
  s.className = "status " + cls;
  s.textContent = text;
}

async function runProgram(download) {
  if (S.mod.module.rinex_input && overlappingPair()
      && !confirm("Selected OBS files overlap in time, probably two antennas. Continue anyway?")) return;
  if ($("form").querySelector(".bad")) { toast("Fix the fields marked red first.", true); return; }
  try {
    S.run = await api("/api/run", {
      module: S.mod.module.id, config: S.config, project: S.mod.project, download,
    });
  } catch (e) { toast(e.message, true); return; }
  $("log").textContent = "";
  S.outputs = null;
  renderOutputs();
  selectTab("log");
  handleSnapshot(S.run);
}

function handleSnapshot(snap) {
  S.run = snap;
  if (snap.lines.length) {
    const log = $("log");
    const atBottom = log.parentElement.scrollTop + log.parentElement.clientHeight >= log.parentElement.scrollHeight - 20;
    log.append(snap.lines.join("\n") + "\n");   // text node: no re-render of the whole log
    while (log.childNodes.length > MAX_LOG_CHUNKS) log.firstChild.remove();
    if (atBottom) log.parentElement.scrollTop = log.parentElement.scrollHeight;
  }
  const running = snap.status === "running" || snap.status === "starting";
  $("btnRun").hidden = running;
  $("btnDownload").hidden = running || !hasDownload(S.mod.module.id);
  $("btnStop").hidden = !running;
  if (!running) $("btnStop").disabled = false;
  if (running) {
    if (!$("btnStop").disabled) setStatus("running", `running ${snap.elapsed.toFixed(0)} s`);
    S.pollTimer = setTimeout(poll, 500);
    return;
  }
  const label = { done: "finished", failed: "failed", stopped: "stopped" }[snap.status] || snap.status;
  setStatus(snap.status, `${label} in ${snap.elapsed} s`);
  if (snap.error) {
    $("log").append("\n[LOKI Studio] " + snap.error + "\n");
    if (snap.status !== "done") toast(snap.error, true);
  }
  if (snap.download) {       // nothing computed: show the new files, keep the log open
    browse(S.dir);
    if (snap.status === "done") toast("Input files are ready.");
    return;
  }
  S.outputs = snap.outputs || null;
  renderOutputs();
  loadChartSources(true);
  const o = S.outputs;
  if (snap.status === "done" && o && o.images.length) selectTab("plots");
}

async function poll() {
  if (!S.run) return;
  try {
    handleSnapshot(await api(`/api/run?id=${q(S.run.id)}&from=${S.run.next}`));
  } catch (e) {
    toast(e.message, true);
    S.pollTimer = setTimeout(poll, 2000);
  }
}

function stopPolling() { clearTimeout(S.pollTimer); S.pollTimer = 0; }

async function stopRun() {
  if (!S.run) return;
  $("btnStop").disabled = true;
  setStatus("running", "stopping...");
  try { await api("/api/stop", { id: S.run.id }); } catch (e) { toast(e.message, true); }
}

// ------------------------------------------------------------------ results

function selectTab(t) {
  for (const b of $("tabs").children) b.classList.toggle("on", b.dataset.t === t);
  for (const p of document.querySelectorAll(".tab")) p.hidden = p.id !== "t-" + t;
  if (t === "chart") S.chart?.view?.draw();
}

function setCount(t, n) {
  const b = $("tabs").querySelector(`[data-t="${t}"]`);
  b.querySelector(".cnt")?.remove();
  if (n) b.append(el("span", { class: "cnt" }, String(n)));
}

function renderOutputs() {
  const o = S.outputs || { images: [], protocols: [], csv: [], logs: [] };
  setCount("plots", o.images.length);
  setCount("protocol", o.protocols.length);
  setCount("csv", o.csv.length);

  const plots = $("t-plots");
  if (!S.outputs) plots.replaceChildren(el("div", { class: "muted" }, "Run the program to see its plots."));
  else if (!o.images.length) plots.replaceChildren(el("div", { class: "muted" }, "No new PNG/SVG files in OUTPUT/IMG."));
  else {
    const stamp = Date.now();
    plots.replaceChildren(el("div", { class: "gallery" }, o.images.map((f) =>
      el("div", { class: "thumb", onclick: () => openViewer(f, stamp) },
        el("img", { src: `/api/output?path=${q(f.path)}&t=${stamp}`, loading: "lazy", alt: f.name }),
        el("div", { class: "cap" }, f.name)))));
  }
  fileTab("protocol", o.protocols, showText);
  fileTab("csv", o.csv, showCsv);
}

function fileTab(t, files, show) {
  const box = $("t-" + t);
  if (!files.length) {
    box.replaceChildren(el("div", { class: "muted" }, S.outputs ? "No new files." : "Run the program first."));
    return;
  }
  const content = el("div", {});
  const bar = el("div", { class: "filebar" });
  const pick = (f) => {
    S.sel[t] = f.path;
    for (const b of bar.children) b.classList.toggle("on", b.dataset.p === f.path);
    show(f, content);
  };
  for (const f of files) bar.append(el("button", { class: "btn small", "data-p": f.path, onclick: () => pick(f) }, f.name));
  box.replaceChildren(bar, content);
  pick(files.find((f) => f.path === S.sel[t]) || files[0]);
}

async function showText(f, box) {
  try {
    const r = await api("/api/text?path=" + q(f.path));
    box.replaceChildren(el("pre", { class: "proto" }, r.text));
  } catch (e) { box.replaceChildren(el("div", { class: "muted" }, e.message)); }
}

async function showCsv(f, box) {
  try {
    const r = await api("/api/csv?path=" + q(f.path));
    const t = el("table", { class: "csv" },
      el("thead", {}, el("tr", {}, r.header.map((h) => el("th", {}, h)))),
      el("tbody", {}, r.rows.map((row) => el("tr", {}, row.map((c) => el("td", {}, c))))));
    box.replaceChildren(t, r.truncated ? el("div", { class: "muted" }, "Showing the first rows only.") : "");
  } catch (e) { box.replaceChildren(el("div", { class: "muted" }, e.message)); }
}

function openViewer(f, stamp) {
  $("viewerImg").src = `/api/output?path=${q(f.path)}&t=${stamp}`;
  $("viewerName").textContent = f.name;
  $("viewer").hidden = false;
}

// ------------------------------------------------------------------ chart

const MAX_Y = CHART_COLORS.length;
const X_NAME_RE = /mjd|time|^t$|^index$|^x$|epoch|period|^lag/i;

function resetChart() {
  S.chart = {
    runs: [], current: [],   // archived runs, files now in OUTPUT/CSV
    src: "", file: "", x: -1, ys: [], cmp: "", points: false, xDate: false,
    cache: new Map(),        // path -> /api/series result
    view: null,              // LokiChart
  };
  $("t-chart").replaceChildren(el("div", { class: "muted" }, "Loading..."));
  setCount("chart", 0);
}

async function loadChartSources(newest) {
  const C = S.chart, modId = S.mod.module.id;
  try {
    const r = await api("/api/history?id=" + q(modId));
    if (S.chart !== C || S.mod.module.id !== modId) return;
    C.runs = r.runs;
    C.current = r.current;
  } catch (e) { $("t-chart").replaceChildren(el("div", { class: "muted" }, e.message)); return; }
  C.cache.clear();           // a new run may have overwritten files
  const ids = C.runs.map((x) => x.id);
  if (newest || !C.src || (C.src !== "current" && !ids.includes(C.src))) C.src = ids[0] || (C.current.length ? "current" : "");
  if (C.cmp && !ids.includes(C.cmp)) C.cmp = "";
  setCount("chart", C.runs.length);
  renderChart();
}

function chartFiles(src) {
  const C = S.chart;
  if (src === "current") return C.current;
  return C.runs.find((r) => r.id === src)?.csv || [];
}

function runLabel(src) {
  if (src === "current") return "OUTPUT/CSV";
  const r = S.chart.runs.find((x) => x.id === src);
  return r ? r.label : src;
}

async function series(path) {
  const C = S.chart;
  if (!C.cache.has(path)) C.cache.set(path, await api("/api/series?path=" + q(path)));
  return C.cache.get(path);
}

function defaultAxes(d) {
  const num = d.header.map((h, i) => i).filter((i) => d.numeric[i]);
  const x = num.find((i) => X_NAME_RE.test(d.header[i])) ?? num[0] ?? -1;
  const ys = num.filter((i) => i !== x && !/^index$/i.test(d.header[i])).slice(0, 1);
  return { x, ys };
}

async function renderChart() {
  const C = S.chart, box = $("t-chart");
  if (!C.src) {
    box.replaceChildren(el("div", { class: "muted" },
      "No CSV output yet. Run the program; every run's CSV files are kept for comparison."));
    return;
  }
  const files = chartFiles(C.src);
  if (!files.some((f) => f.name === C.file)) { C.file = files[0]?.name || ""; C.x = -1; }
  const file = files.find((f) => f.name === C.file);

  const srcSel = el("select", { title: "Run whose CSV files are shown" },
    C.runs.map((r) => el("option", { value: r.id, selected: r.id === C.src }, `${r.label}  (${r.status})`)),
    C.current.length ? el("option", { value: "current", selected: C.src === "current" }, "OUTPUT/CSV (files now on disk)") : null);
  srcSel.onchange = () => { C.src = srcSel.value; if (C.cmp === C.src) C.cmp = ""; renderChart(); };
  const fileSel = el("select", {}, files.map((f) => el("option", { value: f.name, selected: f.name === C.file }, f.name)));
  fileSel.onchange = () => { C.file = fileSel.value; C.x = -1; renderChart(); };

  const others = C.runs.filter((r) => r.id !== C.src && r.csv.some((f) => f.name === C.file));
  const cmpSel = el("select", { title: "Overlay the same file from another run (dashed)" },
    el("option", { value: "" }, "none"),
    others.map((r) => el("option", { value: r.id, selected: r.id === C.cmp }, `${r.label}  (${r.status})`)));
  cmpSel.onchange = () => { C.cmp = cmpSel.value; drawChart(); };

  const bar = el("div", { class: "chart-bar" },
    el("label", {}, "Run ", srcSel), el("label", {}, "File ", fileSel), el("label", {}, "Compare with ", cmpSel));
  const cols = el("div", { class: "chart-cols" });
  const plot = el("div", { class: "chart-host" });
  box.replaceChildren(bar, cols, plot);
  C.view = new LokiChart(plot);
  if (!file) { plot.replaceChildren(el("div", { class: "muted" }, "This run wrote no CSV file.")); return; }

  let d;
  try { d = await series(file.path); } catch (e) { plot.replaceChildren(el("div", { class: "muted" }, e.message)); return; }
  if (C.x < 0 || !d.numeric[C.x]) Object.assign(C, defaultAxes(d));
  C.ys = C.ys.filter((i) => d.numeric[i] && i !== C.x);
  C.xDate = /mjd/i.test(d.header[C.x] || "");

  const num = d.header.map((h, i) => i).filter((i) => d.numeric[i]);
  const xSel = el("select", {}, num.map((i) => el("option", { value: i, selected: i === C.x }, d.header[i])));
  xSel.onchange = () => { C.x = +xSel.value; C.ys = C.ys.filter((i) => i !== C.x); C.xDate = /mjd/i.test(d.header[C.x]); renderChart(); };
  const dateBox = el("input", { type: "checkbox", checked: C.xDate, title: "Show MJD as calendar date (UTC)" });
  dateBox.onchange = () => { C.xDate = dateBox.checked; drawChart(); };
  const ptsBox = el("input", { type: "checkbox", checked: C.points });
  ptsBox.onchange = () => { C.points = ptsBox.checked; drawChart(); };
  const yBoxes = num.filter((i) => i !== C.x).map((i) => {
    const cb = el("input", { type: "checkbox", checked: C.ys.includes(i) });
    cb.onchange = () => {
      if (cb.checked && C.ys.length >= MAX_Y) { cb.checked = false; toast(`At most ${MAX_Y} columns at once.`, true); return; }
      C.ys = cb.checked ? [...C.ys, i] : C.ys.filter((j) => j !== i);
      drawChart();
    };
    return el("label", { class: "ycol" }, cb, d.header[i]);
  });
  cols.replaceChildren(
    el("div", { class: "chart-bar" },
      el("label", {}, "X ", xSel), el("label", {}, dateBox, " date axis"), el("label", {}, ptsBox, " points"),
      el("span", { class: "spacer" }),
      el("span", { class: "muted" }, "drag = zoom, wheel = zoom X, double click = reset"),
      el("button", { class: "btn small", onclick: () => C.view.reset() }, "Reset zoom"),
      el("button", { class: "btn small", onclick: () => C.view.png(C.file.replace(/\.csv$/i, "") + "_chart.png") }, "PNG")),
    el("div", { class: "ycols" }, el("span", { class: "muted" }, "Y "), yBoxes),
    d.truncated ? el("div", { class: "muted" }, "Only the first rows of this file are shown.") : "");
  drawChart();
}

async function drawChart() {
  const C = S.chart;
  const file = chartFiles(C.src).find((f) => f.name === C.file);
  if (!file || !C.view) return;
  const d = await series(file.path);
  const num = d.header.map((h, i) => i).filter((i) => d.numeric[i] && i !== C.x);
  const color = (i) => CHART_COLORS[(C.ys.length <= MAX_Y && num.length > MAX_Y ? C.ys.indexOf(i) : num.indexOf(i)) % MAX_Y];
  const out = [];
  const add = (dd, tag, dash) => {
    const xi = dd.header.indexOf(d.header[C.x]);
    for (const i of C.ys) {
      const yi = dd.header.indexOf(d.header[i]);
      if (xi < 0 || yi < 0 || !dd.numeric[yi]) continue;
      out.push({ name: d.header[i] + tag, x: dd.columns[xi], y: dd.columns[yi], color: color(i), dash });
    }
  };
  add(d, C.cmp ? `  [${runLabel(C.src)}]` : "", false);
  if (C.cmp) {
    const f2 = chartFiles(C.cmp).find((f) => f.name === C.file);
    if (f2) {
      try { add(await series(f2.path), `  [${runLabel(C.cmp)}]`, true); } catch (e) { toast(e.message, true); }
    }
  }
  if (S.chart !== C) return;
  C.view.set(out, { xDate: C.xDate, points: C.points, xLabel: d.header[C.x] });
}

// ------------------------------------------------------------------ saved configs

async function saveConfig() {
  const name = prompt("Save configuration as (letters, digits, _ - .):", S.mod.module.id + "_custom");
  if (!name) return;
  try {
    const r = await api("/api/save", { module: S.mod.module.id, name, config: S.config, project: S.mod.project });
    fillSaved(r.saved);
    $("savedSel").value = name;
    toast("Saved to " + r.path);
  } catch (e) { toast(e.message, true); }
}

async function loadConfig() {
  const name = $("savedSel").value;
  if (!name) { toast("Choose a saved configuration first.", true); return; }
  try {
    const r = await api(`/api/saved?id=${q(S.mod.module.id)}&name=${q(name)}`);
    S.config = r.config;
    $("cfgSrc").textContent = "saved: " + name;
    renderForm();
    showSelected();
    browse(S.dir);
    toast("Loaded " + name);
  } catch (e) { toast(e.message, true); }
}

function loadDefault() {
  S.config = clone(S.defaults);
  $("cfgSrc").textContent = "config/" + S.mod.module.config;
  renderForm();
  showSelected();
  browse(S.dir);
}

// ------------------------------------------------------------------ wiring

async function quitStudio() {
  const running = S.run && (S.run.status === "running" || S.run.status === "starting");
  if (running && !confirm("A program is still running. Quit LOKI Studio anyway?")) return;
  stopPolling();
  try { await api("/api/quit", {}); } catch { /* server already gone */ }
  $("stopped").hidden = false;
}

$("btnHome").onclick = showHome;
$("btnQuit").onclick = quitStudio;
$("btnQuit2").onclick = quitStudio;
$("btnSettings").onclick = () => ($("paths").hidden = !$("paths").hidden);
$("projectSel").onchange = openProject;
$("obsAll").onchange = pickAllRinex;
$("obsOther").onchange = renderList;
$("obsFilter").addEventListener("input", renderList);
$("obsDate").onchange = () => {
  if (!$("obsDate").value) return;
  setObsDate($("obsDate").value);
  renderForm();
};
$("btnNewProject").onclick = () => toggleNewProject($("newProject").hidden);
$("btnNpCancel").onclick = () => toggleNewProject(false);
$("newProject").addEventListener("submit", createProject);
$("npName").addEventListener("input", previewProjectPath);
$("btnOpenInput").onclick = () => openFolder("INPUT");
$("btnOpenOutput").onclick = () => openFolder("OUTPUT");
$("btnRun").onclick = () => runProgram(false);
$("btnDownload").onclick = () => runProgram(true);
$("btnStop").onclick = stopRun;
$("btnSave").onclick = saveConfig;
$("btnLoad").onclick = loadConfig;
$("btnDefault").onclick = loadDefault;
$("btnUp").onclick = () => browse(S.parent || S.dir);
$("dirPath").addEventListener("keydown", (e) => { if (e.key === "Enter") browse($("dirPath").value); });
$("tabs").addEventListener("click", (e) => { const b = e.target.closest("button"); if (b) selectTab(b.dataset.t); });
$("viewer").onclick = () => ($("viewer").hidden = true);
document.addEventListener("keydown", (e) => { if (e.key === "Escape") $("viewer").hidden = true; });

loadState().then(() => {
  const id = location.hash.slice(1);
  if (id) openModule(id);
}).catch((e) => toast(e.message, true));
