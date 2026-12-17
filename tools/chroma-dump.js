// Reference for src/chroma_read.c: reads the Chroma data of beatmap files the way PC Chroma 2.9.20 /
// CustomJSONData 2.6.8 do (docs/recon/pc-chroma.md section 3), written separately from the C code, and prints the same
// dump as tests/host/chroma_test.c. tests/host/run.sh compares the two over the whole library.
//
// Usage: node tools/chroma-dump.js list <CustomLevels dir>      beatmap files of maps that name Chroma in Info.dat
//        node tools/chroma-dump.js dump <CustomLevels dir> < list  dump of each listed file (hashes per kind)
//        node tools/chroma-dump.js full <CustomLevels dir> < list  the same with every record that has Chroma data
'use strict';
const fs = require('fs');
const path = require('path');

// ---- JSON with Newtonsoft's number types: integers are longs, anything with . e E a double ----
class Num {
  constructor(v, isLong) { this.v = v; this.isLong = isLong; }
}
const parseValue = text => JSON.parse(text, (k, v, ctx) =>
  typeof v === 'number' ? new Num(v, !/[.eE]/.test(ctx.source) && Number.isSafeInteger(v)) : v);

// A root key that appears twice: CustomJSONData adds a repeated array to the same list (`case "bombNotes":
// DeserializeBombNoteArray(reader, list4)`), so arrays are concatenated; other values: the last one. JSON.parse keeps
// only the last, so the root's members are split out first and parsed one by one.
const parse = text => {
  const root = parseValue(text);
  if (root === null || typeof root !== 'object' || Array.isArray(root)) return root;
  const members = []; // [key, value text]
  let i = text.indexOf('{') + 1, depth = 1, key = null, start = -1;
  while (i < text.length && depth > 0) {
    const ch = text[i];
    if (ch === '"') {
      let j = i + 1;
      while (text[j] !== '"') j += text[j] === '\\' ? 2 : 1;
      if (depth === 1 && key === null) key = JSON.parse(text.slice(i, j + 1));
      i = j + 1;
      continue;
    }
    if (depth === 1 && ch === ':' && start < 0) start = i + 1;
    else if (ch === '{' || ch === '[') depth++;
    else if (ch === '}' || ch === ']') {
      if (--depth === 0) break;
    } else if (depth === 1 && ch === ',') {
      members.push([key, text.slice(start, i)]);
      key = null, start = -1;
    }
    i++;
  }
  if (key !== null) members.push([key, text.slice(start, i)]);
  const keys = members.map(m => m[0]);
  if (new Set(keys).size === keys.length) return root;
  const out = {};
  for (const [k, t] of members) {
    const v = parseValue(t);
    out[k] = Array.isArray(out[k]) && Array.isArray(v) ? out[k].concat(v) : v;
  }
  return out;
};

const kind = v => v === undefined ? 'absent' : v === null ? 'null' : v instanceof Num ? (v.isLong ? 'long' : 'double')
  : typeof v === 'boolean' ? 'bool' : typeof v === 'string' ? 'string' : Array.isArray(v) ? 'array' : 'object';

class Bad extends Error {} // PC throws: the object's Chroma data is dropped
const bad = () => { throw new Bad(); };
const f32 = x => Math.fround(x);

// Convert.ToInt32 of a number: doubles round half to even; out of range throws.
function toInt32Num(n) {
  if (n.isLong) return n.v < -2147483648 || n.v > 2147483647 ? bad() : n.v;
  const d = n.v;
  if (!(d >= -2147483648.5 && d < 2147483647.5)) bad();
  let r = Math.round(d);
  if (Math.abs(d % 1) === 0.5 && r % 2 !== 0) r -= 1; // ties to even
  return r;
}
const isWs = s => /^[ \t\n\r\v\f]*$/.test(s);
// Convert.ToInt32(object)
function toInt32Obj(v) {
  switch (kind(v)) {
    case 'null': return 0;
    case 'bool': return v ? 1 : 0;
    case 'long': case 'double': return toInt32Num(v);
    case 'string': {
      const m = /^[ \t\n\r\v\f]*([+-]?\d+)[ \t\n\r\v\f]*$/.exec(v);
      if (!m) bad();
      const n = Number(m[1]);
      return n < -2147483648 || n > 2147483647 ? bad() : n;
    }
    default: return bad();
  }
}
// Convert.ToSingle(object)
function toSingleObj(v) {
  switch (kind(v)) {
    case 'null': return 0;
    case 'bool': return v ? 1 : 0;
    case 'long': case 'double': return f32(v.v);
    case 'string': {
      const t = v.trim();
      if (!t || !/^[+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?$/.test(t)) bad();
      return f32(Number(t));
    }
    default: return bad();
  }
}
// Get<T> for the types Chroma reads; undefined = absent
const getFloat = v => { const k = kind(v); return k === 'absent' || k === 'null' ? undefined : k === 'long' || k === 'double' ? f32(v.v) : bad(); };
const getBool = v => { const k = kind(v); return k === 'absent' || k === 'null' ? undefined : k === 'bool' ? (v ? 1 : 0) : k === 'long' || k === 'double' ? (v.v !== 0 ? 1 : 0) : bad(); };
const getInt = v => { const k = kind(v); return k === 'absent' || k === 'null' ? undefined : k === 'long' || k === 'double' ? toInt32Num(v) : bad(); };
function getColor(v) {
  const k = kind(v);
  if (k === 'absent' || k === 'null') return undefined;
  if (k !== 'array') bad();
  const c = v.map(toSingleObj);
  if (c.length < 3) bad();
  return [c[0], c[1], c[2], c.length > 3 ? c[3] : 1];
}
const EASINGS = ['easeLinear', 'easeStep', 'easeInQuad', 'easeOutQuad', 'easeInOutQuad', 'easeInCubic', 'easeOutCubic',
  'easeInOutCubic', 'easeInQuart', 'easeOutQuart', 'easeInOutQuart', 'easeInQuint', 'easeOutQuint', 'easeInOutQuint',
  'easeInSine', 'easeOutSine', 'easeInOutSine', 'easeInCirc', 'easeOutCirc', 'easeInOutCirc', 'easeInExpo',
  'easeOutExpo', 'easeInOutExpo', 'easeInElastic', 'easeOutElastic', 'easeInOutElastic', 'easeInBack', 'easeOutBack',
  'easeInOutBack', 'easeInBounce', 'easeOutBounce', 'easeInOutBounce'];
function getEnum(v, names) {
  const k = kind(v);
  if (k === 'absent' || k === 'null') return undefined;
  if (k !== 'string') bad();
  const t = v.replace(/^[ \t\n\r\v\f]+|[ \t\n\r\v\f]+$/g, '');
  const i = names.indexOf(t);
  if (i >= 0) return i;
  if (/^[+-]?\d+$/.test(t) && Number(t) >= -128 && Number(t) <= 127) return Number(t);
  return bad();
}
function getString(v) {
  switch (kind(v)) {
    case 'absent': case 'null': return undefined;
    case 'string': return v;
    case 'long': return String(v.v);
    case 'double': { // shortest %.Ng that reads back, as the C side
      for (let p = 1; p <= 17; p++) { const s = cFormatG(v.v, p); if (Number(s) === v.v) return s; }
      return String(v.v);
    }
    default: return bad();
  }
}
// printf("%.*g") for the values above
function cFormatG(x, p) {
  if (x === 0) return '0';
  const e = Math.floor(Math.log10(Math.abs(x)));
  let s;
  if (e < -4 || e >= p) {
    s = x.toExponential(p - 1);
    let [m, ex] = s.split('e');
    if (m.includes('.')) m = m.replace(/0+$/, '').replace(/\.$/, '');
    const n = Number(ex);
    s = m + 'e' + (n < 0 ? '-' : '+') + String(Math.abs(n)).padStart(2, '0');
  } else {
    s = x.toFixed(Math.max(0, p - 1 - e));
    if (s.includes('.')) s = s.replace(/0+$/, '').replace(/\.$/, '');
  }
  return s;
}

// ---- per object ----
const obj = v => (v && typeof v === 'object' && !Array.isArray(v) && !(v instanceof Num)) ? v : {};
const num = v => v instanceof Num ? v.v : 0;

function objectData(custom, v2, noteLike) {
  const cd = obj(custom);
  try {
    const d = { color: getColor(cd[v2 ? '_color' : 'color']) };
    if (noteLike) {
      let s = getBool(cd.spawnEffect);
      if (s === undefined) { const ds = getBool(cd._disableSpawnEffect); if (ds !== undefined) s = ds ? 0 : 1; }
      d.spawn = s;
      d.debris = getBool(cd.disableDebris);
    }
    return d.color === undefined && d.spawn === undefined && d.debris === undefined ? null : d;
  } catch (e) {
    if (e instanceof Bad) return 'ERR';
    throw e;
  }
}

function idArray(v) { return v.map(toInt32Obj); }

function eventData(custom, v2) {
  const cd = obj(custom);
  const K = k => cd[k];
  try {
    const d = {};
    d.color = getColor(K(v2 ? '_color' : 'color'));
    if (v2) {
      const p = K('_propID');
      if (kind(p) === 'array') {
        d.propList = true;
        try { d.propID = idArray(p); d.propBad = false; } catch (e) {
          if (!(e instanceof Bad)) throw e;
          d.propID = p.flatMap(x => { try { return [toInt32Obj(x)]; } catch (e2) { return []; } });
          d.propBad = true;
        }
      } else if (kind(p) === 'long') { d.propList = false; d.propID = [p.v | 0]; d.propBad = false; }
    }
    d.easing = getEnum(K(v2 ? '_easing' : 'easing'), EASINGS);
    d.lerp = getEnum(K(v2 ? '_lerpType' : 'lerpType'), ['RGB', 'HSV']);
    d.lock = getBool(K(v2 ? '_lockPosition' : 'lockRotation')) || 0;
    d.name = getString(K(v2 ? '_nameFilter' : 'nameFilter'));
    d.direction = getInt(K(v2 ? '_direction' : 'direction'));
    if (v2) { d.counterSpin = getBool(K('_counterSpin')); d.reset = getBool(K('_reset')); }
    d.step = getFloat(K(v2 ? '_step' : 'step'));
    d.prop = getFloat(K(v2 ? '_prop' : 'prop'));
    d.speed = getFloat(K(v2 ? '_speed' : 'speed'));
    if (d.speed === undefined && v2) d.speed = getFloat(K('_preciseSpeed'));
    d.rotation = getFloat(K(v2 ? '_rotation' : 'rotation'));
    d.stepMult = v2 ? (getFloat(K('_stepMult')) ?? 1) : 1;
    d.propMult = v2 ? (getFloat(K('_propMult')) ?? 1) : 1;
    d.speedMult = v2 ? (getFloat(K('_speedMult')) ?? 1) : 1;
    if (v2) {
      const g = K('_lightGradient');
      const gk = kind(g);
      if (gk !== 'absent' && gk !== 'null') {
        if (gk !== 'object') bad();
        d.gradient = {
          duration: getFloat(g._duration) ?? 0,
          start: getColor(g._startColor) ?? [1, 1, 1, 1],
          end: getColor(g._endColor) ?? [1, 1, 1, 1],
          easing: getEnum(g._easing, EASINGS) ?? 0,
        };
      }
    }
    const l = K(v2 ? '_lightID' : 'lightID');
    if (kind(l) === 'array') d.lightID = idArray(l);
    else if (kind(l) === 'long') d.lightID = [l.v | 0];
    return d;
  } catch (e) {
    if (e instanceof Bad) return 'ERR';
    throw e;
  }
}

const isEmptyEvent = d => d.color === undefined && d.propID === undefined && d.easing === undefined &&
  d.lerp === undefined && !d.lock && d.name === undefined && d.direction === undefined && d.counterSpin === undefined &&
  d.reset === undefined && d.step === undefined && d.prop === undefined && d.speed === undefined &&
  d.rotation === undefined && d.stepMult === 1 && d.propMult === 1 && d.speedMult === 1 && d.gradient === undefined &&
  d.lightID === undefined;

// ---- file ----
const KINDS = ['note', 'bomb', 'wall', 'arc', 'chain'];

function readFile(text) {
  if (text.charCodeAt(0) === 0xFEFF) text = text.slice(1);
  const root = parse(text);
  // "version" (v3) decides if it's a string; else v2, with "_version" if there is one.
  const v3 = typeof root.version === 'string';
  let major = v3 ? 0 : 2, minor = 0;
  const ver = v3 ? root.version : typeof root._version === 'string' ? root._version : null;
  const m = ver === null ? null : /^\s*([+-]?\d+)(?:\.\s*([+-]?\d+))?/.exec(ver);
  if (m) { major = Number(m[1]); minor = m[2] !== undefined ? Number(m[2]) : 0; }
  const out = { major, minor, objs: KINDS.map(() => []), events: [], dropped: 0 };
  if (major >= 4) return out;
  if (major < 2 || major > 3) throw new Error(`unknown version ${major}.${minor}`);
  const v2 = major === 2;
  const arr = a => Array.isArray(a) ? a : [];
  const put = (k, f, custom) => out.objs[k].push({ f, data: objectData(custom, v2, k !== 2) });
  const putEvent = (beat, type, value, fvalue, custom) => {
    let d = eventData(custom, v2);
    if (d !== 'ERR' && isEmptyEvent(d)) d = null;
    out.events.push({ beat: f32(beat), type: Math.trunc(type) | 0, value: Math.trunc(value) | 0, fvalue: f32(fvalue), data: d });
  };
  if (v2) {
    for (const n of arr(root._notes)) {
      const o = obj(n), t = Math.trunc(num(o._type));
      if (t === 0 || t === 1) put(0, [num(o._time), 0, num(o._lineIndex), num(o._lineLayer), t, num(o._cutDirection), 0, 0], o._customData);
      else if (t === 3) put(1, [num(o._time), 0, num(o._lineIndex), num(o._lineLayer), 0, 0, 0, 0], o._customData);
      else out.dropped++;
    }
    for (const w of arr(root._obstacles)) {
      const o = obj(w), high = Math.trunc(num(o._type)) === 1;
      put(2, [num(o._time), num(o._duration), num(o._lineIndex), high ? 2 : 0, num(o._width), high ? 3 : 5, 0, 0], o._customData);
    }
    for (const s of arr(root._sliders)) {
      const o = obj(s);
      put(3, [num(o._headTime), num(o._tailTime), num(o._headLineIndex), num(o._headLineLayer), num(o._colorType),
        num(o._headCutDirection), num(o._tailLineIndex), num(o._tailLineLayer)], o._customData);
    }
    for (const e of arr(root._events)) {
      const o = obj(e);
      putEvent(num(o._time), num(o._type), num(o._value), num(o._floatValue), o._customData);
    }
    applyLegacy(out);
  } else {
    for (const n of arr(root.colorNotes)) { const o = obj(n); put(0, [num(o.b), 0, num(o.x), num(o.y), num(o.c), num(o.d), 0, 0], o.customData); }
    for (const n of arr(root.bombNotes)) { const o = obj(n); put(1, [num(o.b), 0, num(o.x), num(o.y), 0, 0, 0, 0], o.customData); }
    for (const n of arr(root.obstacles)) { const o = obj(n); put(2, [num(o.b), num(o.d), num(o.x), num(o.y), num(o.w), num(o.h), 0, 0], o.customData); }
    for (const n of arr(root.sliders)) { const o = obj(n); put(3, [num(o.b), num(o.tb), num(o.x), num(o.y), num(o.c), num(o.d), num(o.tx), num(o.ty)], o.customData); }
    for (const n of arr(root.burstSliders)) { const o = obj(n); put(4, [num(o.b), num(o.tb), num(o.x), num(o.y), num(o.c), num(o.d), num(o.tx), num(o.ty)], o.customData); }
    for (const e of arr(root.basicBeatmapEvents)) { const o = obj(e); putEvent(num(o.b), num(o.et), num(o.i), num(o.f), o.customData); }
  }
  return out;
}

// LegacyLightHelper (v2): an event without a color takes the color of the latest RGB event (value >= 2e9) of its type
// at or before its time; ties: last in file order.
function applyLegacy(out) {
  const basic = e => e.type !== 5 && e.type !== 100;
  const rgb = out.events.map((e, i) => ({ e, i })).filter(x => basic(x.e) && x.e.value >= 2000000000);
  if (!rgb.length) return;
  out.legacy = 0;
  for (const e of out.events) {
    if (e.data === 'ERR' || !basic(e)) continue;
    if (e.data && e.data.color !== undefined) continue;
    let best = null;
    for (const x of rgb) if (x.e.type === e.type && x.e.beat <= e.beat && (!best || x.e.beat >= best.e.beat)) best = x;
    if (!best) continue;
    const v = best.e.value - 2000000000;
    if (!e.data) e.data = { stepMult: 1, propMult: 1, speedMult: 1, lock: 0 };
    e.data.color = [((v >> 16) & 255) / 255, ((v >> 8) & 255) / 255, (v & 255) / 255, 1].map(f32);
    e.data.legacy = true;
    out.legacy++;
  }
}

// ---- dump (same text as tests/host/chroma_test.c) ----
const fbuf = new DataView(new ArrayBuffer(4));
const bits = x => { fbuf.setFloat32(0, x); return fbuf.getUint32(0).toString(16).padStart(8, '0'); };
const i32 = x => Math.trunc(x) | 0;
function fnv(lines) {
  let h = 0xcbf29ce484222325n;
  for (const line of lines) for (const b of Buffer.from(line, 'utf8')) { h ^= BigInt(b); h = (h * 0x100000001b3n) & 0xffffffffffffffffn; }
  return h.toString(16).padStart(16, '0');
}
const col = c => c.map(bits).join(',');

// full: print every record with Chroma data; else one hash per kind (the full text is ~1 GB for the library).
function dump(rel, text, full) {
  let m;
  try { m = readFile(text); } catch (e) { return `FILE ${rel} ERROR\n`; }
  const lines = [`FILE ${rel} v${m.major}.${m.minor}`];
  const errors = m.objs.flat().filter(o => o.data === 'ERR').length + m.events.filter(e => e.data === 'ERR').length;
  lines.push(`COUNTS ${m.objs.map(a => a.length).join(' ')} ${m.events.length} ${m.dropped} ${errors} ${m.legacy || 0}`);
  m.objs.forEach((a, k) => lines.push(`HASH ${KINDS[k]} ${fnv(a.map(o => `${bits(f32(o.f[0]))} ${bits(f32(o.f[1]))} ${o.f.slice(2).map(i32).join(' ')}\n`))}`));
  lines.push(`HASH event ${fnv(m.events.map(e => `${bits(e.beat)} ${e.type} ${e.value} ${bits(e.fvalue)}\n`))}`);
  const data = [...KINDS, 'event'].map(() => []);
  m.objs.forEach((a, k) => a.forEach((o, i) => {
    if (!o.data) return;
    if (o.data === 'ERR') return data[k].push(`O ${KINDS[k]} ${i} ERR`);
    const p = [];
    if (o.data.color !== undefined) p.push('c=' + col(o.data.color));
    if (o.data.spawn !== undefined) p.push('s=' + o.data.spawn);
    if (o.data.debris !== undefined) p.push('d=' + o.data.debris);
    data[k].push(`O ${KINDS[k]} ${i} ${p.join(' ')}`);
  }));
  m.events.forEach((e, i) => {
    if (!e.data) return;
    if (e.data === 'ERR') return data[5].push(`E ${i} ERR`);
    const d = e.data, p = [];
    if (d.color !== undefined) p.push((d.legacy ? 'L=' : 'c=') + col(d.color));
    if (d.lightID !== undefined) p.push('id=' + d.lightID.join(','));
    if (d.propID !== undefined) p.push(`pid${d.propList ? 'l' : 's'}${d.propBad ? '!' : ''}=` + d.propID.join(','));
    if (d.easing !== undefined) p.push('ease=' + d.easing);
    if (d.lerp !== undefined) p.push('lerp=' + d.lerp);
    if (d.lock) p.push('lock');
    if (d.name !== undefined) p.push('name=' + JSON.stringify(d.name));
    if (d.direction !== undefined) p.push('dir=' + d.direction);
    if (d.counterSpin !== undefined) p.push('cs=' + d.counterSpin);
    if (d.reset !== undefined) p.push('reset=' + d.reset);
    for (const [k, n] of [['step', 'step'], ['prop', 'prop'], ['speed', 'speed'], ['rotation', 'rot']])
      if (d[k] !== undefined) p.push(`${n}=${bits(d[k])}`);
    for (const [k, n] of [['stepMult', 'sm'], ['propMult', 'pm'], ['speedMult', 'spm']])
      if (d[k] !== 1) p.push(`${n}=${bits(d[k])}`);
    if (d.gradient) p.push(`g=${bits(d.gradient.duration)},${col(d.gradient.start)},${col(d.gradient.end)},${d.gradient.easing}`);
    data[5].push(`E ${i} ${p.join(' ')}`);
  });
  [...KINDS, 'event'].forEach((k, i) => {
    if (full) lines.push(...data[i]);
    else lines.push(`DATA ${k} ${data[i].length} ${fnv(data[i].map(l => l + '\n'))}`);
  });
  return lines.join('\n') + '\n';
}

// ---- main ----
const [mode, root] = process.argv.slice(2);
if (mode === 'list') {
  for (const dir of fs.readdirSync(root).sort()) {
    let info;
    try { info = JSON.parse(fs.readFileSync(path.join(root, dir, 'Info.dat'), 'utf8').replace(/^\uFEFF/, '')); } catch { continue; }
    if (!JSON.stringify(info).includes('"Chroma')) continue;
    const files = new Set();
    for (const set of info._difficultyBeatmapSets || [])
      for (const d of set._difficultyBeatmaps || []) if (typeof d._beatmapFilename === 'string') files.add(d._beatmapFilename);
    for (const d of info.difficultyBeatmaps || []) if (typeof d.beatmapDataFilename === 'string') files.add(d.beatmapDataFilename);
    for (const f of [...files].sort()) if (fs.existsSync(path.join(root, dir, f))) console.log(`${dir}/${f}`);
  }
} else if (mode === 'dump' || mode === 'full') {
  const list = fs.readFileSync(0, 'utf8').split('\n').filter(Boolean);
  for (const rel of list) process.stdout.write(dump(rel, fs.readFileSync(path.join(root, rel), 'utf8'), mode === 'full'));
} else {
  console.error('usage: chroma-dump.js list|dump|full <CustomLevels dir>');
  process.exit(2);
}
