// PLAN.md step 12: starts each map of a list once through FPFC, reads Chroma's log lines for it and leaves the level.
// Results go to a JSONL file, one line per map; maps already there are skipped, so a stopped run resumes. Stops at
// the first sign of a crash (FPFC doesn't answer) with exit code 2. Run it only while this session owns the PS4.
// Usage: node tools/robustness-run.js <FPFC's command tool> <host> <maps.json> <results.jsonl> [max maps] [--no-chroma]
// --no-chroma: for runs without chroma.prx (to compare): plays each level 12 s without reading Chroma's log.
// maps.json: [{id, song, ...}] (id = the level folder's first word, as Chroma's log names it).
'use strict';
const { execFileSync } = require('child_process');
const fs = require('fs');
const path = require('path');

const noChroma = process.argv.includes('--no-chroma');
const [tool, host, mapsFile, resultsFile, maxArg] = process.argv.slice(2).filter(a => a !== '--no-chroma');
const LOG = `ftp://${host}:2121/data/beatsaber/chroma.log`;
const sleep = ms => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);
const node = (args, timeout = 120000) => {
  try {
    return { ok: true, out: execFileSync('node', args, { encoding: 'utf8', timeout }) };
  } catch (e) {
    return { ok: false, out: (e.stdout || '') + (e.stderr || '') };
  }
};
const fpfc = c => {
  const r = node([tool, host, c], 20000);
  try {
    return JSON.parse(r.out);
  } catch {
    return null;
  }
};
const curl = args => {
  try {
    return execFileSync('curl', ['-s', '--max-time', '20', ...args], { encoding: 'utf8', maxBuffer: 64 << 20 });
  } catch {
    return null;
  }
};
const logSize = () => {
  const h = curl(['-I', LOG]);
  const m = h && h.match(/Content-Length:\s*(\d+)/i);
  return m ? +m[1] : null;
};
const logFrom = off => curl(['-r', `${off}-`, LOG]) || '';
const alive = () => {
  for (let i = 0; i < 3; i++) {
    const r = fpfc('ping');
    if (r && r.ok !== false) return true;
    sleep(3000);
  }
  return false;
};
// The search keyboard has letters, digits and space: the song name's words made of those, up to 24 characters.
const queryOf = song => {
  let q = '';
  for (const w of song.toUpperCase().split(/[^A-Z0-9]+/).filter(Boolean)) {
    if ((q + ' ' + w).trim().length > 24) break;
    q = (q + ' ' + w).trim();
  }
  return q;
};

// Custom levels' cells read "<song> | <author> | <bpm>" (official ones add a duration): the song name first, no duration.
const cellOf = (song, nth) => `/^${song.replace(/[.*+?^${}()|[\]\\]/g, '\\const maps = JSON.parse')}( |$)(?!.*\\d:\\d\\d).*\\| [\\d.]+$/#${nth}`;
const maps = JSON.parse(fs.readFileSync(mapsFile, 'utf8'));
const done = new Set(
  fs.existsSync(resultsFile)
    ? fs.readFileSync(resultsFile, 'utf8').split('\n').filter(Boolean).map(l => JSON.parse(l).id)
    : []
);
const write = r => fs.appendFileSync(resultsFile, JSON.stringify(r) + '\n');
const leave = () => node([path.join(__dirname, 'fpfc-leave-level.js'), tool, host]);
let max = +maxArg || Infinity;

for (const map of maps) {
  if (done.has(map.id)) continue;
  if (max-- <= 0) break;
  // A background script doesn't renew the PS4 lock through the hook: renew it per map, stop if it's no longer ours.
  if (!node([path.join(__dirname, '..', '..', 'Tools', 'ps4-lock.js'), 'renew']).ok) {
    console.log('the PS4 lock is no longer ours: stopping');
    process.exit(3);
  }
  const started = Date.now();
  const q = queryOf(map.song || '');
  let result = { id: map.id, song: map.song, status: 'not found', lines: [] };
  for (let nth = 1; nth <= 4 && q; nth++) {
    if (!alive()) {
      write({ ...result, status: 'crash?', note: 'FPFC not answering before the start' });
      process.exit(2);
    }
    const ui = fpfc('ui');
    if (ui && ui.items && ui.items.some(i => /^BasicGameHUD\//.test(i.path))) leave();
    const off = logSize();
    let s = node([path.join(__dirname, 'fpfc-start-level.js'), tool, host, q, cellOf(map.song, nth)]);
    if (!s.ok && /not found: All Songs/.test(s.out)) { // off screen: a click by id turns the camera to it
      const all = (fpfc('ui') || { items: [] }).items.find(i => i.label === 'All Songs');
      if (all) {
        fpfc('click ' + all.id);
        sleep(2000);
        s = node([path.join(__dirname, 'fpfc-start-level.js'), tool, host, q, cellOf(map.song, nth)]);
      }
    }
    if (!s.ok) {
      result.note = s.out.trim().split('\n').slice(-1)[0];
      break;
    }
    if (noChroma) {
      sleep(12000);
      result = { id: map.id, song: map.song, status: alive() ? 'played' : 'crash?', seconds: Math.round((Date.now() - started) / 1000), lines: [] };
      if (result.status === 'crash?') {
        write(result);
        process.exit(2);
      }
      leave();
      sleep(3000);
      break;
    }
    // The level's lines: "level: <id> (...)" first, then the match summary (or why Chroma isn't active).
    let text = '', id = null;
    // Few FTP reads: GoldHEN's FTP server stopped answering after a long run that read the log every 2 s.
    for (let t = 0; t < 12 && !/match: final data|Chroma not active|beatmap not read|can't read/.test(text); t++) {
      sleep(8000);
      text = off == null ? '' : logFrom(off);
      const m = text.match(/level: (\S+) \(/);
      id = m ? m[1] : id;
      if (!alive()) {
        write({ ...result, status: 'crash?', note: 'FPFC stopped answering while the level loaded', lines: text.split('\n').filter(Boolean) });
        process.exit(2);
      }
    }
    if (id && id !== map.id) { // another map with the same name: leave and take the next result
      leave();
      sleep(3000);
      result.note = `result #${nth} was ${id}`;
      continue;
    }
    sleep(10000); // let it play: events, lights, rings
    text = off == null ? '' : logFrom(off);
    const lines = text.split('\n').filter(l => / \[Chroma\] /.test(l)).map(l => l.replace(/^\s*[\d.]+ \[Chroma\] /, ''));
    if (!alive()) {
      write({ ...result, status: 'crash?', note: 'FPFC stopped answering while the level ran', lines });
      process.exit(2);
    }
    result = {
      id: map.id,
      song: map.song,
      start: !id ? s.out.trim().split('\n').slice(-6).join(' / ') : undefined,
      status: !id ? 'no level line' : /Chroma active/.test(text) ? 'active' : /Chroma not active/.test(text) ? 'inactive' : 'other',
      lines,
      seconds: Math.round((Date.now() - started) / 1000),
    };
    leave();
    sleep(3000);
    break;
  }
  write(result);
  console.log(map.id, result.status, result.note || '');
}
