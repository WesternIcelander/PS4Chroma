// Summarizes tools/robustness-run.js results: status counts, unmatched objects, dropped data, light id mismatches,
// read times, memory and frame times (each level's perf line comes with the next level's lines, so it is attributed
// to the map before).
// Usage: node tools/robustness-summary.js <results.jsonl>
'use strict';
const fs = require('fs');

const rows = fs.readFileSync(process.argv[2], 'utf8').split('\n').filter(Boolean).map(l => JSON.parse(l));
const status = {};
const problems = [];
const perf = [];
const reads = [];
for (let i = 0; i < rows.length; i++) {
  const r = rows[i];
  status[r.status] = (status[r.status] || 0) + 1;
  const text = r.lines.join('\n');
  for (const m of text.matchAll(/(notes|bombs|walls|arcs|chains|events)\s+file (\d+), game (\d+), matched (\d+), with Chroma data (\d+), data unmatched (\d+)/g))
    if (+m[6] > 0) problems.push(`${r.id} ${r.song}: ${m[1]} data unmatched ${m[6]}`);
  const dropped = text.match(/dropped for bad values (\d+)/);
  if (dropped && +dropped[1] > 0) problems.push(`${r.id} ${r.song}: ${dropped[1]} records dropped for bad values`);
  for (const m of text.matchAll(/lightids: (\S+): MISMATCH[^\n]*/g)) problems.push(`${r.id} ${r.song}: ${m[0]}`);
  for (const m of text.matchAll(/\((\d+) ids naming no light\)/g))
    if (+m[1] > 0 && i > 0) problems.push(`${rows[i - 1].id} ${rows[i - 1].song}: ${m[1]} lightIDs naming no light`);
  for (const m of text.matchAll(/(\d+) failing as on PC/g))
    if (+m[1] > 0 && i > 0) problems.push(`${rows[i - 1].id} ${rows[i - 1].song}: ${m[1]} propID events failing as on PC`);
  if (/can't|not read|no memory|not set up|can't hook/i.test(text)) problems.push(`${r.id} ${r.song}: ${text.match(/[^\n]*(can't|not read|no memory|not set up)[^\n]*/i)[0]}`);
  if (r.status !== 'active') problems.push(`${r.id} ${r.song}: ${r.status} ${r.note || ''}`);
  const rd = text.match(/, (\d+) KB \((\w+)\): Info.dat (\d+) ms, file (\d+) ms, parse (\d+) ms/);
  if (rd) reads.push({ id: r.id, song: r.song, kb: +rd[1], ms: +rd[3] + +rd[4] + +rd[5] });
  const p = text.match(/perf: last level: (\d+) frames in ([\d.]+) s, ([\d.]+) fps; slowest frame ([\d.]+) ms, (\d+) over 20 ms, (\d+) over 33 ms; (?:worst second \d+ fps \(at [\d.]+ s\); )?light tick (\d+) us a frame, at most (\d+) us; Chroma memory (\d+) KB, at most (\d+) KB/);
  if (p && i > 0)
    perf.push({ id: rows[i - 1].id, song: rows[i - 1].song, fps: +p[3], slowest: +p[4], over20: +p[5], over33: +p[6], tick: +p[7], tickMax: +p[8], memMax: +p[10] });
}
console.log('maps:', rows.length, JSON.stringify(status));
console.log(`\nproblems (${problems.length}):`);
for (const p of problems) console.log('  ' + p);
reads.sort((a, b) => b.ms - a.ms);
console.log('\nslowest reads:');
for (const r of reads.slice(0, 5)) console.log(`  ${r.id} ${r.song}: ${r.kb} KB in ${r.ms} ms`);
perf.sort((a, b) => a.fps - b.fps);
console.log('\nlowest frame rates (10 s each, menu-to-level transition excluded only by the 1 s gap rule):');
for (const p of perf.slice(0, 8))
  console.log(`  ${p.id} ${p.song}: ${p.fps} fps, slowest ${p.slowest} ms, ${p.over20} frames > 20 ms, ${p.over33} > 33 ms, light tick ${p.tick} us (max ${p.tickMax}), memory peak ${p.memMax} KB`);
const ticks = perf.map(p => p.tick).sort((a, b) => b - a);
const mem = perf.map(p => p.memMax).sort((a, b) => b - a);
console.log(`\nlight tick: highest averages ${ticks.slice(0, 5).join(', ')} us; memory peaks ${mem.slice(0, 5).join(', ')} KB`);
