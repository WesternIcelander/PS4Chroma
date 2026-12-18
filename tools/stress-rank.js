// PLAN.md step 12: ranks Chroma maps by how hard they should push Chroma: per Standard difficulty, the most light
// changes (events x the lights each names) in any 10 s, gradients, colored objects and file size.
// Usage: node tools/stress-rank.js <CustomLevels folder> <maps.json> [top n]
'use strict';
const fs = require('fs');
const path = require('path');
const [dir, mapsFile, topArg] = process.argv.slice(2);
const rows = [];
for (const m of JSON.parse(fs.readFileSync(mapsFile, 'utf8'))) {
  const info = JSON.parse(fs.readFileSync(path.join(dir, m.folder, 'Info.dat'), 'utf8'));
  const bpm = info._beatsPerMinute || 120;
  for (const set of info._difficultyBeatmapSets || []) {
    if (set._beatmapCharacteristicName !== 'Standard') continue;
    for (const b of set._difficultyBeatmaps) {
      const file = path.join(dir, m.folder, b._beatmapFilename);
      let j;
      try { j = JSON.parse(fs.readFileSync(file, 'utf8')); } catch { continue; }
      const ev = j._events || j.basicBeatmapEvents || [];
      const times = [];
      let grad = 0, chroma = 0;
      for (const e of ev) {
        const c = e._customData || e.customData || {};
        const ids = c._lightID ?? c.lightID;
        const n = Array.isArray(ids) ? ids.length : 1;
        if (Object.keys(c).length) chroma++;
        if (c._lightGradient) grad++;
        times.push([(e._time ?? e.b ?? 0) * 60 / bpm, n]);
      }
      times.sort((a, b) => a[0] - b[0]);
      let peak = 0, sum = 0, lo = 0;
      for (let hi = 0; hi < times.length; hi++) {
        sum += times[hi][1];
        while (times[hi][0] - times[lo][0] > 10) sum -= times[lo++][1];
        if (sum > peak) peak = sum;
      }
      const objs = [...(j._notes || j.colorNotes || []), ...(j._obstacles || j.obstacles || [])];
      const colored = objs.filter(o => (o._customData || o.customData || {})._color || (o.customData || {}).color).length;
      rows.push({ id: m.id, song: m.song, author: m.author, diff: b._difficulty, rank: b._difficultyRank,
        peak10s: peak, events: ev.length, chroma, grad, colored, kb: Math.round(fs.statSync(file).size / 1024) });
    }
  }
}
// One row per map: its heaviest difficulty.
const best = {};
for (const r of rows) if (!best[r.id] || r.peak10s > best[r.id].peak10s) best[r.id] = r;
const list = Object.values(best).sort((a, b) => b.peak10s - a.peak10s);
console.log(JSON.stringify(list.slice(0, +topArg || 10), null, 0).replace(/\},\{/g, '},\n{'));
const byKb = Object.values(best).sort((a, b) => b.kb - a.kb).slice(0, 3);
console.log('largest files:', byKb.map(r => `${r.id} ${r.song} ${r.diff} ${r.kb} KB`).join('; '));
