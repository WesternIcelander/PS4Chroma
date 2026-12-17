// Leaves a running or finished level through FPFC's command socket: on the results screen clicks Continue; during
// play pauses (menu key) and clicks Menu. Run it only while this session owns the PS4.
// Usage: node tools/fpfc-leave-level.js <path to FPFC's command tool> <host>
'use strict';
const { execFileSync } = require('child_process');

const [tool, host] = process.argv.slice(2);
const cmd = c => JSON.parse(execFileSync('node', [tool, host, c], { encoding: 'utf8' }));
const sleep = ms => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);
const items = () => cmd('ui').items.filter(i => i.on_screen && i.interactable);

let ui = items();
let target = ui.find(i => i.label === 'Continue' && !ui.some(j => j.label === 'Menu'));
if (!target) {
  if (!ui.some(i => i.label === 'Menu')) {
    cmd('menu');
    sleep(1500);
    ui = items();
  }
  target = ui.find(i => i.label === 'Menu') || ui.find(i => i.label === 'Continue');
}
if (!target) { console.log('nothing to click:', ui.map(i => i.label || i.name).join(', ')); process.exit(1); }
cmd('click ' + target.id);
console.log('clicked', target.label);
sleep(3000);
