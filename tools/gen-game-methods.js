// Prints C rows for src/game.h ({ns, class, method, argc, rva}) from the PS4 IL2CPP dump.
// Usage: node tools/gen-game-methods.js <il2cpp.cs> "Class::Method/argc" ... (argc optional; class may be ns-qualified)
// Fails loudly when a method is missing or ambiguous, so the table only ever holds checked entries.
'use strict';
const fs = require('fs');

const [dumpPath, ...wanted] = process.argv.slice(2);
const lines = fs.readFileSync(dumpPath, 'utf8').split('\n');

// Index: class name -> [{ns, methods: [{name, argc, rva, text}]}]. Types open with a TypeDefIndex line and close with
// a "}" at the same indent; nested types (compiler-generated <>c etc.) are indented one more and are not indexed.
const classes = new Map();
let ns = '', inNamespace = false;
const stack = []; // open types: {indent, entry or null for nested}
for (const line of lines) {
  let m;
  if ((m = /^namespace (\S+)/.exec(line))) { ns = m[1]; inNamespace = true; continue; }
  if ((m = /^(\t*)\}\s*$/.exec(line))) {
    if (stack.length && stack[stack.length - 1].indent === m[1].length) stack.pop();
    else if (m[1].length === 0 && inNamespace) { inNamespace = false; ns = ''; }
    continue;
  }
  if ((m = /^(\t*)[\w\s]*?\b(?:class|struct|interface|enum) (\w+(?:`\d+)?)/.exec(line)) && line.includes('TypeDefIndex')) {
    const indent = m[1].length;
    const topLevel = stack.length === 0;
    let entry = null;
    if (topLevel) {
      entry = { ns: inNamespace ? ns : '', name: m[2], methods: [] };
      if (!classes.has(entry.name)) classes.set(entry.name, []);
      classes.get(entry.name).push(entry);
    }
    stack.push({ indent, entry });
    continue;
  }
  const cur = stack.length ? stack[stack.length - 1].entry : null;
  if (cur && (m = /\s([\w.]+|\.ctor)\((.*)\); \/\/ 0x([0-9A-F]+)-/.exec(line))) {
    const params = m[2].trim();
    const argc = params === '' ? 0 : params.split(',').filter(p => !/^\s*$/.test(p)).length;
    cur.methods.push({ name: m[1], argc, rva: parseInt(m[3], 16), text: line.trim() });
  }
}

let failed = 0;
for (const w of wanted) {
  const m = /^(?:([\w.]+)\.)?(\w+)::([\w.]+)(?:\/(\d+))?$/.exec(w);
  if (!m) { console.error('bad spec', w); failed++; continue; }
  const [, wantNs, klass, method, argcStr] = m;
  const cands = (classes.get(klass) || []).filter(c => wantNs === undefined || c.ns === wantNs);
  const hits = [];
  for (const c of cands)
    for (const mm of c.methods)
      if (mm.name === method && (argcStr === undefined || mm.argc === +argcStr)) hits.push({ c, mm });
  if (hits.length !== 1) {
    console.error(`${w}: ${hits.length} matches`);
    for (const h of hits) console.error('   ', h.c.ns, h.mm.text);
    failed++;
    continue;
  }
  const { c, mm } = hits[0];
  const rva = '0x' + mm.rva.toString(16).toUpperCase().padStart(8, '0');
  console.log(`    {"${c.ns}", "${klass}", "${method}", ${mm.argc}, ${rva}},`);
}
process.exit(failed ? 1 : 0);
