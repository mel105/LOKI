"use strict";
// Interactive line/point chart on a canvas, no external libraries (works offline).
// Drag = zoom box, wheel = zoom x around the cursor, double click = reset,
// hover = crosshair with the nearest value of every series, legend click = hide.

const CHART_COLORS = ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"];
const MJD_UNIX_EPOCH = 40587;          // MJD of 1970-01-01
const MS_PER_DAY = 86400000;
const PAD = { l: 64, r: 14, t: 12, b: 34 };
const TICK_TARGET_PX = 90;

class LokiChart {
  constructor(host) {
    this.host = host;
    this.series = [];
    this.opts = { xDate: false, points: false, xLabel: "" };
    this.view = null;                  // {x0,x1,y0,y1} or null = full extent
    this.canvas = el("canvas", { class: "chart-canvas" });
    this.tip = el("div", { class: "chart-tip", hidden: true });
    this.legend = el("div", { class: "chart-legend" });
    this.wrap = el("div", { class: "chart-wrap" }, this.canvas, this.tip);
    host.replaceChildren(this.wrap, this.legend);
    this.drag = null;
    this.hover = null;
    this._bind();
    this.ro = new ResizeObserver(() => this.draw());
    this.ro.observe(this.wrap);
  }

  /** series: [{name, x: number[], y: number[], color, dash}] */
  set(series, opts) {
    this.series = series.map((s) => ({ ...s, hidden: false, sorted: isSorted(s.x) }));
    Object.assign(this.opts, opts || {});
    this.view = null;
    this._legend();
    this.draw();
  }

  reset() { this.view = null; this.draw(); }

  png(name) {
    const a = el("a", { href: this.canvas.toDataURL("image/png"), download: name || "chart.png" });
    document.body.append(a);
    a.click();
    a.remove();
  }

  // ---- extent and scales ----------------------------------------------------

  _full() {
    let x0 = Infinity, x1 = -Infinity, y0 = Infinity, y1 = -Infinity;
    for (const s of this.series) {
      if (s.hidden) continue;
      for (let i = 0; i < s.x.length; i++) {
        const x = s.x[i], y = s.y[i];
        if (x === null || y === null) continue;
        if (x < x0) x0 = x; if (x > x1) x1 = x;
        if (y < y0) y0 = y; if (y > y1) y1 = y;
      }
    }
    if (!isFinite(x0)) return null;
    if (x0 === x1) { x0 -= 1; x1 += 1; }
    if (y0 === y1) { y0 -= 1; y1 += 1; }
    const m = (y1 - y0) * 0.04;
    return { x0, x1, y0: y0 - m, y1: y1 + m };
  }

  _scales() {
    const r = this.wrap.getBoundingClientRect();
    const W = Math.max(200, r.width), H = Math.max(160, r.height);
    const v = this.view || this._full();
    if (!v) return null;
    const pw = W - PAD.l - PAD.r, ph = H - PAD.t - PAD.b;
    return {
      W, H, v, pw, ph,
      sx: (x) => PAD.l + ((x - v.x0) / (v.x1 - v.x0)) * pw,
      sy: (y) => PAD.t + (1 - (y - v.y0) / (v.y1 - v.y0)) * ph,
      ix: (px) => v.x0 + ((px - PAD.l) / pw) * (v.x1 - v.x0),
      iy: (py) => v.y0 + (1 - (py - PAD.t) / ph) * (v.y1 - v.y0),
    };
  }

  // ---- drawing ---------------------------------------------------------------

  draw() {
    const c = this.canvas, dpr = window.devicePixelRatio || 1;
    const k = this._scales();
    const r = this.wrap.getBoundingClientRect();
    c.width = Math.round(r.width * dpr);
    c.height = Math.round(r.height * dpr);
    c.style.width = r.width + "px";
    c.style.height = r.height + "px";
    const g = c.getContext("2d");
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.fillStyle = "#ffffff";
    g.fillRect(0, 0, r.width, r.height);
    if (!k) {
      g.fillStyle = "#5b6876";
      g.font = "13px sans-serif";
      g.fillText("No numeric data to show.", PAD.l, PAD.t + 20);
      return;
    }
    this._axes(g, k);
    g.save();
    g.beginPath();
    g.rect(PAD.l, PAD.t, k.pw, k.ph);
    g.clip();
    for (const s of this.series) if (!s.hidden) this._series(g, k, s);
    this._overlay(g, k);
    g.restore();
  }

  _axes(g, k) {
    const { v } = k;
    g.font = "11px " + getComputedStyle(document.body).fontFamily;
    g.lineWidth = 1;
    const yt = niceTicks(v.y0, v.y1, Math.max(2, Math.round(k.ph / 50)));
    const xt = this.opts.xDate
      ? dateTicks(v.x0, v.x1, Math.max(2, Math.round(k.pw / TICK_TARGET_PX)))
      : niceTicks(v.x0, v.x1, Math.max(2, Math.round(k.pw / TICK_TARGET_PX))).map((t) => ({ v: t, s: fmtNum(t) }));
    g.strokeStyle = "#e6eaef";
    g.fillStyle = "#5b6876";
    g.textAlign = "right";
    g.textBaseline = "middle";
    for (const t of yt) {
      const y = Math.round(k.sy(t)) + 0.5;
      g.beginPath(); g.moveTo(PAD.l, y); g.lineTo(PAD.l + k.pw, y); g.stroke();
      g.fillText(fmtNum(t), PAD.l - 6, y);
    }
    g.textAlign = "center";
    g.textBaseline = "top";
    for (const t of xt) {
      const x = Math.round(k.sx(t.v)) + 0.5;
      if (x < PAD.l - 1 || x > PAD.l + k.pw + 1) continue;
      g.beginPath(); g.moveTo(x, PAD.t); g.lineTo(x, PAD.t + k.ph); g.stroke();
      g.fillText(t.s, x, PAD.t + k.ph + 5);
    }
    g.strokeStyle = "#9aa7b5";
    g.strokeRect(PAD.l + 0.5, PAD.t + 0.5, k.pw, k.ph);
    if (this.opts.xLabel) {
      g.textAlign = "right";
      g.fillText(this.opts.xLabel, PAD.l + k.pw, PAD.t + k.ph + 19);
    }
  }

  _series(g, k, s) {
    const { v } = k;
    let i0 = 0, i1 = s.x.length - 1;
    if (s.sorted) {                    // draw only the visible part
      i0 = Math.max(0, lowerBound(s.x, v.x0) - 1);
      i1 = Math.min(s.x.length - 1, lowerBound(s.x, v.x1) + 1);
    }
    g.strokeStyle = g.fillStyle = s.color;
    if (this.opts.points) {
      for (let i = i0; i <= i1; i++) {
        if (s.x[i] === null || s.y[i] === null) continue;
        g.fillRect(k.sx(s.x[i]) - 1.5, k.sy(s.y[i]) - 1.5, 3, 3);
      }
      return;
    }
    g.lineWidth = 1.5;
    g.setLineDash(s.dash ? [6, 4] : []);
    g.beginPath();
    let pen = false, col = NaN, mn = 0, mx = 0, last = 0;
    const flush = () => {              // min/max per pixel column keeps spikes visible
      if (isNaN(col)) return;
      g.lineTo(col, k.sy(mn)); g.lineTo(col, k.sy(mx)); g.lineTo(col, k.sy(last));
    };
    for (let i = i0; i <= i1; i++) {
      const x = s.x[i], y = s.y[i];
      if (x === null || y === null) { flush(); col = NaN; pen = false; continue; }
      const px = Math.round(k.sx(x));
      if (!pen) { g.moveTo(px, k.sy(y)); pen = true; col = px; mn = mx = last = y; continue; }
      if (s.sorted && px === col) { if (y < mn) mn = y; if (y > mx) mx = y; last = y; continue; }
      flush();
      col = px; mn = mx = last = y;
      g.lineTo(px, k.sy(y));
    }
    flush();
    g.stroke();
    g.setLineDash([]);
  }

  _overlay(g, k) {
    if (this.drag && this.drag.moved) {
      const d = this.drag;
      g.fillStyle = "rgba(15,95,191,0.12)";
      g.strokeStyle = "#0f5fbf";
      g.lineWidth = 1;
      const x = Math.min(d.x0, d.x1), y = Math.min(d.y0, d.y1);
      g.fillRect(x, y, Math.abs(d.x1 - d.x0), Math.abs(d.y1 - d.y0));
      g.strokeRect(x + 0.5, y + 0.5, Math.abs(d.x1 - d.x0), Math.abs(d.y1 - d.y0));
    }
    if (this.hover) {
      g.strokeStyle = "#5b6876";
      g.lineWidth = 1;
      g.beginPath();
      g.moveTo(Math.round(this.hover.px) + 0.5, PAD.t);
      g.lineTo(Math.round(this.hover.px) + 0.5, PAD.t + k.ph);
      g.stroke();
      for (const h of this.hover.hits) {
        g.fillStyle = "#ffffff";
        g.beginPath(); g.arc(k.sx(h.x), k.sy(h.y), 5, 0, 2 * Math.PI); g.fill();
        g.fillStyle = h.s.color;
        g.beginPath(); g.arc(k.sx(h.x), k.sy(h.y), 3.5, 0, 2 * Math.PI); g.fill();
      }
    }
  }

  // ---- legend and tooltip ----------------------------------------------------

  _legend() {
    this.legend.replaceChildren(...this.series.map((s) => {
      const item = el("button", { class: "lg-item", title: "Click to hide or show" },
        el("span", { class: "lg-sw" + (s.dash ? " dash" : ""), style: `--c:${s.color}` }), s.name);
      item.onclick = () => { s.hidden = !s.hidden; item.classList.toggle("off", s.hidden); this.draw(); };
      return item;
    }));
  }

  _hoverAt(px, py) {
    const k = this._scales();
    if (!k || px < PAD.l || px > PAD.l + k.pw || py < PAD.t || py > PAD.t + k.ph) {
      this.hover = null;
      this.tip.hidden = true;
      return;
    }
    const xq = k.ix(px);
    const hits = [];
    for (const s of this.series) {
      if (s.hidden) continue;
      const i = nearest(s, xq);
      if (i < 0) continue;
      if (Math.abs(k.sx(s.x[i]) - px) > 30) continue;
      hits.push({ s, x: s.x[i], y: s.y[i] });
    }
    this.hover = { px, hits };
    if (!hits.length) { this.tip.hidden = true; return; }
    const xs = this.opts.xDate ? fmtDate(hits[0].x) : fmtNum(hits[0].x, 8);
    this.tip.replaceChildren(el("div", { class: "tip-x" }, (this.opts.xLabel ? this.opts.xLabel + " " : "") + xs),
      ...hits.map((h) => el("div", { class: "tip-row" },
        el("span", { class: "lg-sw" + (h.s.dash ? " dash" : ""), style: `--c:${h.s.color}` }),
        el("span", { class: "tip-n" }, h.s.name), el("b", {}, fmtNum(h.y, 8)))));
    this.tip.hidden = false;
    const tw = this.tip.offsetWidth, W = k.W;
    this.tip.style.left = (px + 14 + tw > W ? px - 14 - tw : px + 14) + "px";
    this.tip.style.top = Math.max(4, py - 10) + "px";
  }

  _bind() {
    const c = this.canvas;
    const pos = (e) => { const r = c.getBoundingClientRect(); return [e.clientX - r.left, e.clientY - r.top]; };
    c.addEventListener("mousedown", (e) => {
      if (e.button !== 0) return;
      const [x, y] = pos(e);
      this.drag = { x0: x, y0: y, x1: x, y1: y, moved: false };
    });
    window.addEventListener("mousemove", (e) => {
      if (!this.canvas.isConnected) return;
      const [x, y] = pos(e);
      if (this.drag) {
        this.drag.x1 = x; this.drag.y1 = y;
        this.drag.moved = Math.abs(x - this.drag.x0) > 4 || Math.abs(y - this.drag.y0) > 4;
        this.hover = null; this.tip.hidden = true;
      } else if (e.target === c) this._hoverAt(x, y);
      else if (this.hover) { this.hover = null; this.tip.hidden = true; } else return;
      this.draw();
    });
    window.addEventListener("mouseup", () => {
      const d = this.drag;
      this.drag = null;
      if (!d || !d.moved) return;
      const k = this._scales();
      if (!k) return;
      const xa = k.ix(Math.min(d.x0, d.x1)), xb = k.ix(Math.max(d.x0, d.x1));
      const ya = k.iy(Math.max(d.y0, d.y1)), yb = k.iy(Math.min(d.y0, d.y1));
      // A flat box zooms only x (typical for time series).
      this.view = Math.abs(d.y1 - d.y0) < 12 ? this._fitY(xa, xb) : { x0: xa, x1: xb, y0: ya, y1: yb };
      this.draw();
    });
    c.addEventListener("dblclick", () => this.reset());
    c.addEventListener("mouseleave", () => { if (!this.drag) { this.hover = null; this.tip.hidden = true; this.draw(); } });
    c.addEventListener("wheel", (e) => {
      const k = this._scales();
      if (!k) return;
      e.preventDefault();
      const [px] = pos(e);
      const xc = k.ix(px), f = e.deltaY > 0 ? 1.25 : 0.8;
      this.view = this._fitY(xc - (xc - k.v.x0) * f, xc + (k.v.x1 - xc) * f);
      this.draw();
    }, { passive: false });
  }

  /** View over [xa, xb] with the y range fitted to the visible data. */
  _fitY(xa, xb) {
    let y0 = Infinity, y1 = -Infinity;
    for (const s of this.series) {
      if (s.hidden) continue;
      for (let i = 0; i < s.x.length; i++) {
        const x = s.x[i], y = s.y[i];
        if (x === null || y === null || x < xa || x > xb) continue;
        if (y < y0) y0 = y; if (y > y1) y1 = y;
      }
    }
    if (!isFinite(y0)) { const v = this.view || this._full(); return { x0: xa, x1: xb, y0: v.y0, y1: v.y1 }; }
    if (y0 === y1) { y0 -= 1; y1 += 1; }
    const m = (y1 - y0) * 0.04;
    return { x0: xa, x1: xb, y0: y0 - m, y1: y1 + m };
  }
}

// ---- helpers -------------------------------------------------------------------

function isSorted(x) {
  let prev = -Infinity;
  for (const v of x) { if (v === null) continue; if (v < prev) return false; prev = v; }
  return true;
}

function lowerBound(x, v) {           // first index with x >= v (nulls treated as smaller)
  let lo = 0, hi = x.length;
  while (lo < hi) {
    const m = (lo + hi) >> 1;
    if (x[m] === null || x[m] < v) lo = m + 1; else hi = m;
  }
  return lo;
}

function nearest(s, xq) {
  let best = -1, bd = Infinity;
  if (s.sorted) {
    const i = lowerBound(s.x, xq);
    for (let j = Math.max(0, i - 3); j <= Math.min(s.x.length - 1, i + 3); j++) {
      if (s.x[j] === null || s.y[j] === null) continue;
      const d = Math.abs(s.x[j] - xq);
      if (d < bd) { bd = d; best = j; }
    }
    return best;
  }
  for (let j = 0; j < s.x.length; j++) {
    if (s.x[j] === null || s.y[j] === null) continue;
    const d = Math.abs(s.x[j] - xq);
    if (d < bd) { bd = d; best = j; }
  }
  return best;
}

function niceTicks(a, b, n) {
  const span = b - a;
  if (!(span > 0)) return [a];
  const raw = span / n, p = Math.pow(10, Math.floor(Math.log10(raw)));
  const step = [1, 2, 2.5, 5, 10].map((m) => m * p).find((s) => s >= raw) || 10 * p;
  const out = [];
  for (let t = Math.ceil(a / step) * step; t <= b + step * 1e-9; t += step) out.push(Math.abs(t) < step * 1e-9 ? 0 : t);
  return out;
}

function fmtNum(v, digits) {
  if (v === null || v === undefined) return "";
  const a = Math.abs(v);
  if (a !== 0 && (a >= 1e6 || a < 1e-3)) return v.toExponential(digits ? 4 : 2);
  return String(Number(v.toPrecision(digits || 6)));
}

const mjdToDate = (mjd) => new Date((mjd - MJD_UNIX_EPOCH) * MS_PER_DAY);
const dateToMjd = (d) => d.getTime() / MS_PER_DAY + MJD_UNIX_EPOCH;
const pad2 = (n) => String(n).padStart(2, "0");

function fmtDate(mjd) {
  const d = mjdToDate(mjd);
  return `${d.getUTCFullYear()}-${pad2(d.getUTCMonth() + 1)}-${pad2(d.getUTCDate())} ` +
    `${pad2(d.getUTCHours())}:${pad2(d.getUTCMinutes())}:${pad2(d.getUTCSeconds())}`;
}

/** Ticks at round calendar dates (UTC) for an MJD axis. */
function dateTicks(a, b, n) {
  const spanDays = (b - a) / n;
  const out = [];
  const d0 = mjdToDate(a);
  if (spanDays >= 300) {               // years
    const st = [1, 2, 5, 10, 20, 50, 100].find((s) => s * 365.25 >= spanDays) || 100;
    for (let y = Math.ceil(d0.getUTCFullYear() / st) * st; ; y += st) {
      const m = dateToMjd(new Date(Date.UTC(y, 0, 1)));
      if (m > b) break;
      if (m >= a) out.push({ v: m, s: String(y) });
    }
  } else if (spanDays >= 25) {         // months
    const st = [1, 2, 3, 6].find((s) => s * 30.4 >= spanDays) || 6;
    let y = d0.getUTCFullYear(), mo = Math.ceil(d0.getUTCMonth() / st) * st;
    for (;;) {
      if (mo >= 12) { y += 1; mo -= 12; }
      const m = dateToMjd(new Date(Date.UTC(y, mo, 1)));
      if (m > b) break;
      if (m >= a) out.push({ v: m, s: `${y}-${pad2(mo + 1)}` });
      mo += st;
    }
  } else {                             // days, hours, minutes, seconds
    const steps = [1 / 86400, 5 / 86400, 15 / 86400, 1 / 1440, 5 / 1440, 15 / 1440, 1 / 24, 3 / 24, 6 / 24, 12 / 24, 1, 2, 5, 7, 14];
    const st = steps.find((s) => s >= spanDays) || 14;
    for (let m = Math.ceil(a / st) * st; m <= b; m += st) {
      const d = mjdToDate(m + 1e-9);
      const day = `${d.getUTCFullYear()}-${pad2(d.getUTCMonth() + 1)}-${pad2(d.getUTCDate())}`;
      const hm = `${pad2(d.getUTCHours())}:${pad2(d.getUTCMinutes())}`;
      out.push({ v: m, s: st >= 1 ? day : st < 1 / 1440 ? hm + ":" + pad2(d.getUTCSeconds()) : (hm === "00:00" ? day : hm) });
    }
  }
  return out;
}
