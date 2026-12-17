// Leaves a running or finished level through FPFC's command socket: on the results screen clicks Continue;
// otherwise (in a level) pauses (FPFC "menu") and presses M, the pause menu's PC key for Menu. FPFC can't click in
// gameplay (its camera control isn't running there), and lists no UI while the level runs.
// Run it only while this session owns the PS4.
// Usage: node tools/fpfc-leave-level.js <path to FPFC's command tool> <host>
'use strict';
const { execFileSync } = require('child_process');

const [tool, host] = process.argv.slice(2);
const run = c => {
  try {
    return JSON.parse(execFileSync('node', [tool, host, c], { encoding: 'utf8' }));
  } catch (e) {
    return JSON.parse(e.stdout || '{"ok":false}');
  }
};
const sleep = ms => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);

const all = run('ui').items || [];
const ui = all.filter(i => i.on_screen && i.interactable);
const playing = all.some(i => /^BasicGameHUD\//.test(i.path));
const results = !playing && ui.find(i => i.label === 'Continue');
let r;
if (results) {
  r = run('click ' + results.id);
  console.log(r.ok ? 'clicked Continue' : 'failed: ' + JSON.stringify(r));
} else {
  if (!ui.some(i => i.label === 'Menu' && /BackButton$/.test(i.path))) {
    run('menu');
    sleep(1500);
  }
  r = run('key m');
  console.log(r.ok ? 'paused, pressed M' : 'failed: ' + JSON.stringify(r));
}
sleep(3000);
