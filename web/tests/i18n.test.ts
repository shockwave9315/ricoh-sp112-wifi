import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';
import { countIn, translate } from '../src/lib/i18n.ts';
import { PL } from '../src/lib/pl.ts';

const root = new URL('../', import.meta.url);
const read = (p: string) => readFileSync(new URL(p, root), 'utf8');
const sources = readdirSync(new URL('src/', root), { recursive: true })
  .map((f) => String(f).replace(/\\/g, '/'))
  .filter((f) => /\.(ts|svelte)$/.test(f) && !/lib\/(i18n|pl)\.ts$/.test(f));

const used = new Set<string>();
for (const f of sources) {
  const s = read('src/' + f);
  for (const m of s.matchAll(/\btr\(\s*(?:'((?:[^'\\]|\\.)*)'|"([^"]*)")/g)) used.add((m[1] ?? m[2]).replace(/\\'/g, "'"));
}
const holes = (s: string) => [...new Set(s.match(/\{\d\}/g) || [])].sort().join();

test('every text of the page is in the dictionary', () => {
  assert.ok(used.size > 200, `${used.size} texts found`);
  assert.deepEqual([...used].filter((k) => !PL[k]), []);
});

test('a translation has the same arguments (it may leave the name of the toner out)', () => {
  for (const [en, pl] of Object.entries(PL))
    if (en !== 'Ready · {0} toner low') assert.equal(holes(pl), holes(en), en);
});

test('what the printers report is in the dictionary', () => {
  const msgs = new Set<string>();
  const ricoh = read('../components/printers/ricoh_ddst.c');
  for (const m of ricoh.matchAll(/\{\d{6}, \w+, (?:NULL|"[^"]*"), "([^"]+)"\}/g)) msgs.add(m[1]);
  assert.ok(msgs.size > 15);
  for (const f of ['../components/printers/canon_pixma.c', '../components/printers/ricoh_ddst.c', '../src/airprint_esp.c'])
    for (const m of read(f).matchAll(/snprintf\(st->message, sizeof\(st->message\), "([^"]+)"/g))
      if (m[1] !== '%s') msgs.add(m[1].replace('%d', '{0}'));
  assert.deepEqual([...msgs].filter((k) => !PL[k]), []);
});

test('no bare English text in the templates', () => {
  const left: string[] = [];
  for (const f of sources.filter((x) => x.endsWith('.svelte'))) {
    let s = read('src/' + f).replace(/<script[\s\S]*?<\/script>|<style>[\s\S]*?<\/style>|<!--[\s\S]*?-->/g, '');
    for (let was = ''; was !== s; ) s = (was = s).replace(/\{[^{}]*\}/g, ''); // code, from the inside out
    for (const m of s.matchAll(/>([^<>]*[A-Za-z]{3,}[^<>]*)</g)) left.push(`${f}: ${m[1].trim()}`);
    for (const m of s.matchAll(/\b(?:title|aria-label|alt|placeholder)="([^"{]*[A-Za-z]{3,}[^"]*)"/g)) left.push(`${f}: ${m[1]}`);
  }
  // names and examples stay as they are
  const ok = /: (Letter|dpi|·\s+dpi|PDF|Scans|https:.*)$/;
  assert.deepEqual(left.filter((x) => !ok.test(x)), []);
});

test('Polish plurals', () => {
  const p = (n: number) => countIn('pl', n, 'page');
  assert.equal(p(1), '1 strona');
  for (const n of [2, 3, 4, 22, 104]) assert.equal(p(n), `${n} strony`);
  for (const n of [0, 5, 11, 12, 13, 14, 21, 112, 25]) assert.equal(p(n), `${n} stron`);
  assert.equal(countIn('en', 1, 'file'), '1 file');
  assert.equal(countIn('en', 2, 'file'), '2 files');
});

test('arguments, contexts and missing texts', () => {
  assert.equal(translate('pl', 'Page {0} of {1}', [2, 5]), 'Strona 2 z 5');
  assert.equal(translate('en', 'Page {0} of {1}', [2, 5]), 'Page 2 of 5');
  assert.equal(translate('pl', 'Scan|noun', []), 'Skan');
  assert.equal(translate('en', 'Scan|noun', []), 'Scan');
  assert.equal(translate('pl', 'something new', []), 'something new');
  assert.equal(translate('pl', 'constructor', []), 'constructor');
});
