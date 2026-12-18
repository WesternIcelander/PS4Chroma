// PLAN.md step 12: plays the maps tools/stress-rank.js picked, each on its heaviest difficulty, from the start through
// its densest 10 s, then leaves. Chroma's perf line for a level comes with the next level's lines, so after the last
// map one more level is started briefly. Reads Chroma's log once at the end. Run it only while this session owns
// the PS4 (it renews the lock per map and stops if the lock is gone).
// Usage: node tools/stress-run.js <FPFC's command tool> <host> <stress.json> <log copy>
// stress.json: [{id, song, diff, play (seconds to play)}]
'use strict';
const { execFileSync } = require('child_process');
const fs = require('fs');
const path = require('path');

const [tool, host, listFile, logCopy] = process.argv.slice(2);
const sleep = ms => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);
const node = (args, timeout = 120000) => {
  try {
    return { ok: true, out: execFileSync('node', args, { encoding: 'utf8', timeout }) };
  } catch (e) {
    return { ok: false, out: (e.stdout || '') + (e.stderr || '') };
  }
};
const fpfc = c => {
  try {
    return JSON.parse(node([tool, host, c], 20000).out);
  } catch {
    return null;
  }
};
const renew = () => {
  if (!node([path.join(__dirname, '..', '..', 'Tools', 'ps4-lock.js'), 'renew']).ok) {
    console.log('the PS4 lock is no longer ours: stopping');
    process.exit(3);
  }
};
const clickLabel = label => {
  const ui = fpfc('ui');
  const item = ui && ui.items.find(i => i.label === label && i.on_screen && i.interactable);
  if (item) fpfc('click ' + item.id);
  sleep(1500);
  return !!item;
};
const esc = s => s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
const query = song => song.toUpperCase().split(/[^A-Z0-9]+/).filter(Boolean).join(' ').slice(0, 24).trim();
const DIFF_LABEL = { Easy: 'Easy', Normal: 'Normal', Hard: 'Hard', Expert: 'Expert', ExpertPlus: 'Expert+' };

const start = (m, nth = 1) => {
  const s = node([path.join(__dirname, 'fpfc-start-level.js'), tool, host, query(m.song),
    `/^${esc(m.song.trim())}( |$)(?!.*\\d:\\d\\d).*\\| [\\d.]+$/#${nth}`, '--no-play']);
  if (!s.ok) return 'start failed: ' + s.out.trim().split('\n').slice(-2).join(' / ');
  if (m.diff && !clickLabel(DIFF_LABEL[m.diff])) return 'no difficulty ' + m.diff;
  return clickLabel('Play') ? null : 'no Play button';
};

const list = JSON.parse(fs.readFileSync(listFile, 'utf8'));
for (const m of [...list, { ...list[0], play: 8, extra: true }]) {
  renew();
  const err = start(m);
  if (err) {
    console.log(m.id, m.song, err);
    continue;
  }
  console.log(m.id, m.song, m.diff, m.extra ? '(to get the last perf line)' : `playing ${m.play} s`);
  for (let left = m.play + 6; left > 0; left -= 60) { // + the level's load time
    sleep(Math.min(left, 60) * 1000);
    if (!fpfc('ping')) {
      console.log('FPFC stopped answering: crash?');
      process.exit(2);
    }
    renew();
  }
  node([path.join(__dirname, 'fpfc-leave-level.js'), tool, host]);
  sleep(3000);
}
fs.writeFileSync(logCopy, execFileSync('curl', ['-s', '--max-time', '30', `ftp://${host}:2121/data/beatsaber/chroma.log`], { encoding: 'utf8', maxBuffer: 64 << 20 }));
console.log('log saved to', logCopy);
