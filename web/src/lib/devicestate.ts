// The server's live state (GET /events, /api/state; components/airprint/events.c):
// {"printers": [P0, P1], "scan": {...}}. Plain TypeScript (no runes) so the
// node tests can load it; device.svelte.ts keeps it reactive.
import { server, tr } from './i18n.ts';

export interface Supply {
  name: string;
  color: string;
  level: number; // 0..100, < 0 unknown
}

export interface Job {
  id: number;
  name: string;
  user: string;
  state: 'pending' | 'held' | 'processing' | 'canceled' | 'aborted' | 'completed';
  reason: string;
  pages: number;
  bytes: number;
  time: number; // when it was created or ended, s since 1970 (device clock)
  printing?: boolean; // completed, but the printer has not said yet that it is done with it
  unconfirmed?: boolean; // completed, and the printer does not say, or went away before it did
}

// sizes in 1/100 mm
export interface Paper {
  name: string;
  pwg: string;
  w: number;
  h: number;
}

// unprintable borders, 1/100 mm
export interface HmmMargins {
  l: number;
  r: number;
  t: number;
  b: number;
}

// the toner used, counted by the device (components/airprint/include/toner.h);
// "used" is in pages at 5 % coverage
export interface TonerCount {
  known: boolean; // counted from a new cartridge
  estimated: boolean; // the supply's level is from this count
  capacity: number; // pages at 5 % a full cartridge prints
  pages: number; // sheets
  used: number;
  since: number; // unix time, 0 = unknown
  last?: { pages: number; used: number; known: boolean }; // the cartridge before (known: counted from new)
}

export interface PrinterState {
  id: number; // slot
  path: string; // IPP resource: /ipp/print, /ipp/print2
  present: boolean; // the slot has a known model (a queue)
  supported: boolean; // false: a device is attached without a driver
  device: string; // the attached device's USB maker + product, '' = none
  name: string;
  model: string;
  connected: boolean;
  state: 'idle' | 'processing' | 'stopped';
  message: string;
  reasons: string[];
  supplies: Supply[];
  toner: TonerCount | null; // null: not counted
  active: number;
  jobs: Job[];
  color: boolean;
  resolutions: number[]; // last = default
  papers: Paper[]; // first = default
  margins: HmmMargins;
  scanner: boolean; // the scanner in use is this printer's (its model has one, and it holds it)
}

export interface ScanState {
  scanner: boolean;
  state: 'idle' | 'scanning' | 'done' | 'failed' | 'canceled';
  mode: 'stream' | 'last';
  id: string;
  source: string; // web, stream, button, escl
  dpi: number;
  paper: string;
  width: number;
  height: number;
  lines: number;
  bytes: number;
  elapsed: number;
  recent: boolean; // ended in the last 10 minutes
  error: string;
  last: number; // bytes of the kept scan, 0 = none
  last_id: string;
  last_paper: string;
  last_dpi: number;
  button: { dpi: number; paper: string };
}

export interface DeviceState {
  printers: PrinterState[];
  scan: ScanState | null;
}

// the MG2500's (canon_bjl), for anything the server leaves out
export const CANON_PAPERS: Paper[] = [
  { name: 'A4', pwg: 'iso_a4_210x297mm', w: 21000, h: 29700 },
  { name: 'Letter', pwg: 'na_letter_8.5x11in', w: 21590, h: 27940 },
];
export const CANON_MARGINS: HmmMargins = { l: 353, r: 353, t: 318, b: 529 };

const num = (v: unknown, d: number) => (typeof v === 'number' && isFinite(v) ? v : d);

function printerOf(raw: Partial<PrinterState> | null | undefined, i: number): PrinterState {
  const r = raw || {};
  const papers = Array.isArray(r.papers) ? r.papers.filter((p) => p && p.w > 0 && p.h > 0) : [];
  const res = Array.isArray(r.resolutions) ? r.resolutions.filter((d) => d > 0) : [];
  const m = r.margins;
  return {
    id: num(r.id, i),
    path: r.path || (i ? `/ipp/print${i + 1}` : '/ipp/print'),
    present: r.present ?? !!raw,
    supported: r.supported ?? true,
    device: r.device || '',
    name: r.name || '',
    model: r.model || '',
    connected: !!r.connected,
    state: r.state || 'idle',
    message: r.message || '',
    reasons: r.reasons || [],
    supplies: r.supplies || [],
    toner: r.toner || null,
    active: r.active || 0,
    jobs: r.jobs || [],
    color: r.color ?? true,
    resolutions: res.length ? res : [300, 600],
    papers: papers.length ? papers : CANON_PAPERS,
    margins: m ? { l: num(m.l, 0), r: num(m.r, 0), t: num(m.t, 0), b: num(m.b, 0) } : CANON_MARGINS,
    scanner: !!r.scanner,
  };
}

export function parseState(js: { printers?: Partial<PrinterState>[]; scan?: ScanState | null } | null): DeviceState {
  return {
    printers: Array.isArray(js?.printers) ? js.printers.map(printerOf) : [],
    scan: js?.scan ?? null,
  };
}

// a queue clients can print to
export function printable(p: PrinterState): boolean {
  return p.present && p.supported;
}

// what the Printer page shows: the queues, and a device we have no driver for
export function visible(list: PrinterState[]): PrinterState[] {
  return list.filter((p) => p.present || (!p.supported && !!p.device));
}

// the remembered printer if it can still print, else the first ready one,
// else the first queue; null when there is none
export function pickPrinter(list: PrinterState[], saved: string | null): PrinterState | null {
  const ok = list.filter(printable);
  return (
    ok.find((p) => p.path === saved) ||
    ok.find((p) => p.connected) ||
    ok[0] ||
    list.find((p) => p.present) ||
    null
  );
}

// the printer the scanner belongs to (the server marks it: the slot that
// holds the scanner); scans and prints exclude each other on it only
export function scannerOwner(list: PrinterState[]): PrinterState | null {
  return list.find((p) => p.present && p.connected && p.supported && p.scanner) ?? null;
}

// the server says whether a scanner is there (MODE=dev: the emulated one,
// whatever the printer); scannerOwner is only for print / scan conflicts
export function canScan(st: DeviceState): boolean {
  return !!st.scan?.scanner;
}

// a sheet of a finished job is still on its way
export function isPrinting(p: PrinterState): boolean {
  return p.jobs.some((j) => j.printing && !j.unconfirmed);
}

// how many more pages at 5 % coverage; null = the count did not begin with a full cartridge
export function tonerLeft(t: TonerCount): number | null {
  return t.known ? Math.max(0, Math.round(t.capacity - t.used)) : null;
}

// somebody has to do something at the printer
const isUrgent = (reason: string) => /-error$|^media-.*-warning$/.test(reason);

export function needsHelp(p: PrinterState): boolean {
  return p.reasons.some(isUrgent);
}

// a finished job of which the printer still says nothing clear
export function isUnheard(p: PrinterState): boolean {
  return p.jobs.some((j) => j.printing && j.unconfirmed);
}

// a job's label and tone. The server is done with a job once the printer has
// all of it; the sheet may still be on its way, or wait for paper.
export function jobLabel(p: PrinterState, j: Job): [string, string] {
  if (j.state === 'completed' && j.unconfirmed) return [tr('Sent, not confirmed'), 'warn'];
  if (j.state === 'processing' || (j.state === 'completed' && j.printing)) {
    if (p.reasons.some((r) => r.startsWith('media-') && isUrgent(r))) return [tr('Waiting for paper'), 'warn'];
    if (p.reasons.some(isUrgent)) return [tr('Waiting for the printer'), 'warn'];
    return [tr('Printing'), 'busy'];
  }
  const LABELS: Record<Job['state'], [string, string]> = {
    pending: [tr('Waiting'), 'busy'],
    held: [tr('Held'), 'warn'],
    processing: [tr('Printing'), 'busy'],
    completed: [tr('Done'), 'ok'],
    canceled: [tr('Canceled'), ''],
    aborted: [tr('Failed'), 'err'],
  };
  return LABELS[j.state] || [j.state, ''];
}

// one line of status, as in the navigation
export function statusLine(p: PrinterState, scanning: boolean): string {
  if (!p.supported) return tr('{0}: not supported', p.device || tr('This printer'));
  if (!p.connected) return tr('Printer not connected');
  if (needsHelp(p)) return server(p.message);
  const job = p.jobs.find((j) => j.id === p.active);
  if (job && job.state === 'processing') return tr('Printing · page {0}', job.pages + 1);
  if (scanning && p.scanner) return tr('Busy scanning');
  if (isPrinting(p)) return tr('Printing');
  if (isUnheard(p)) return tr('Sent, not confirmed');
  const low = p.supplies.find((s) => s.level >= 0 && s.level <= 10);
  if (!low) return tr('Ready');
  return p.color ? tr('Ready · {0} ink low', tr(low.name)) : tr('Ready · {0} toner low', tr(low.name));
}

// the navigation's line for all printers: one printer reads as before
export function summaryLine(list: PrinterState[], scanning: boolean): string {
  const v = visible(list);
  if (!v.length) return tr('Unavailable');
  const owner = scannerOwner(list);
  if (v.length === 1) return statusLine(v[0], scanning && v[0] === owner);
  const lines = v.map((p) => statusLine(p, scanning && p === owner));
  if (lines.every((l) => l === tr('Ready'))) return tr('{0} printers ready', v.length);
  return v.map((p, i) => `${p.name || p.device || tr('Printer {0}', p.id + 1)}: ${lines[i]}`).join(' · ');
}
