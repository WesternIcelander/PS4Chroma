// Selects a level through FPFC's command socket: types the query on the search keyboard of Solo -> All Songs (open it
// first: click "All Songs", then the SearchInputField), presses OK and clicks the first result containing <cell text>.
// Run it only while this session owns the PS4 (it reaches the console without naming it to the lock hook).
// Usage: node tools/fpfc-search.js <path to FPFC's command tool> <host> <query> <cell text>[#<n>]
'use strict';
const { execFileSync } = require('child_process');

const [tool, host, query, cellText] = process.argv.slice(2);
const cmd = c => JSON.parse(execFileSync('node', [tool, host, c], { encoding: 'utf8' }));
const sleep = ms => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);

const keys = cmd('ui').items;
for (const ch of query.toUpperCase()) {
  const name = ch === ' ' ? 'Space' : ch;
  const key = keys.find(i => i.name === name && (i.label.length <= 1 || name === 'Space'));
  if (!key) {
    console.log('no key for', JSON.stringify(ch), '(is the search keyboard open?)');
    process.exit(1);
  }
  cmd('click ' + key.id);
}
const ok = keys.find(i => /^ok$/i.test(i.label));
if (ok) cmd('click ' + ok.id);
sleep(1000);

const cells = cmd('ui').items.filter(i => i.name.startsWith('LevelListTableCell') && i.on_screen);
console.log('results:', cells.map(c => c.label).join(' / '));
// "<text>#<n>" takes the n-th result containing the text (maps can share a label); "/<regex>/#<n>" matches a regex.
const [, text, nth] = cellText.match(/^(.*?)(?:#(\d+))?$/);
const re = /^\/.*\/$/.test(text) ? new RegExp(text.slice(1, -1), 'i') : null;
const hit = cells.filter(c => (re ? re.test(c.label) : c.label.includes(text)))[(+nth || 1) - 1];
if (!hit) process.exit(1);
cmd('click ' + hit.id);
console.log('clicked', hit.label);
