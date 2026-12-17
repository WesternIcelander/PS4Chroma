// Starts a level through FPFC's command socket, from the main menu or the Solo screen: Solo → All Songs → search
// → select → Play. Run it only while this session owns the PS4 (it reaches the console without naming it to the lock
// hook). Prints what it clicked; exits 1 if a step fails.
// Usage: node tools/fpfc-start-level.js <path to FPFC's command tool> <host> <query> <cell text> [--no-play]
'use strict';
const { execFileSync } = require('child_process');
const path = require('path');

const [tool, host, query, cellText, flag] = process.argv.slice(2);
const cmd = c => JSON.parse(execFileSync('node', [tool, host, c], { encoding: 'utf8' }));
const sleep = ms => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);
const find = pred => cmd('ui').items.find(pred);
const click = (what, pred, wait = 1500) => {
  const item = find(pred);
  if (!item) { console.log('not found:', what); process.exit(1); }
  cmd('click ' + item.id);
  console.log('clicked', what);
  sleep(wait);
};

if (find(i => i.name === 'SoloButton' && i.on_screen)) click('Solo', i => i.name === 'SoloButton', 3000);
click('All Songs', i => i.label === 'All Songs' && i.on_screen);
const clear = find(i => i.name === 'ClearButton' && i.path.includes('SearchInputField') && i.on_screen && i.interactable);
if (clear) click('clear search', i => i.id === clear.id);
click('search field', i => i.name === 'SearchInputField' && i.on_screen);
execFileSync('node', [path.join(__dirname, 'fpfc-search.js'), tool, host, query, cellText], { stdio: 'inherit' });
sleep(1500);
if (flag !== '--no-play') click('Play', i => i.name === 'ActionButton' && i.label === 'Play' && i.on_screen, 0);
