<script lang="ts">
  import Printer from '@lucide/svelte/icons/printer';
  import Upload from '@lucide/svelte/icons/upload';
  import FolderOpen from '@lucide/svelte/icons/folder-open';
  import Lightbulb from '@lucide/svelte/icons/lightbulb';
  import CircleStop from '@lucide/svelte/icons/circle-stop';
  import CircleAlert from '@lucide/svelte/icons/circle-alert';
  import FileCheck from '@lucide/svelte/icons/file-check';
  import { device, scanAvailable, scannerPrinter, selectPrinter, setToner, visiblePrinters, type Job, type PrinterState, type Supply } from '../lib/device.svelte';
  import { DEFAULT_PATH, cancelJob, identifyPrinter, statusOk, statusText } from '../lib/ipp';
  import { addFile, formatSize, isSupported } from '../lib/files.svelte';
  import { openPrint, pickFiles, toast } from '../lib/ui.svelte';
  import { renderJob, sendJob } from '../lib/print';
  import { testPageSource } from '../lib/testpage';
  import { marginsFromHmm, sheetFromHmm } from '../lib/layout';
  import { isPrinting, isUnheard, jobLabel, needsHelp, tonerLeft } from '../lib/devicestate';
  import { LOCALE, count, server, tr } from '../lib/i18n';

  // one section per printer; an empty second slot is not shown
  const shown = $derived(visiblePrinters());
  const many = $derived(shown.length > 1);
  let input: HTMLInputElement;

  function activeJob(p: PrinterState): Job | undefined {
    return p.jobs.find((j) => j.id === p.active && (j.state === 'processing' || j.state === 'pending'));
  }

  function status(p: PrinterState): { text: string; tone: string } {
    if (!p.supported) return { text: tr('Not supported'), tone: 'warn' };
    if (!p.connected) return { text: tr('Not connected'), tone: 'warn' };
    if (needsHelp(p)) return { text: server(p.message), tone: 'err' };
    if (p.state === 'processing' || isPrinting(p)) return { text: tr('Printing'), tone: 'busy' };
    if (p.path === scannerPrinter()?.path && device.scan?.state === 'scanning') return { text: tr('Scanning'), tone: 'busy' };
    if (isUnheard(p)) return { text: tr('Sent, not confirmed'), tone: 'warn' };
    return { text: tr('Ready'), tone: 'ok' };
  }

  const REASONS: Record<string, string> = {
    'marker-supply-low-warning': tr('Ink is running low'),
    'marker-supply-empty-error': tr('An ink cartridge is empty or missing'),
    'media-empty-error': tr('Out of paper: load paper in the rear tray'),
    'media-jam-error': tr('Paper jam'),
    'cover-open-error': tr('The cover is open'),
    'offline-report': tr('The printer is not connected'),
  };

  const TONER_LOW = tr('Toner is running low: have a new cartridge ready');
  // what to do about the state a printer reports (its message, as the server sends it)
  const ADVICE: Record<string, string> = {
    'Toner low': TONER_LOW,
    'Toner empty': tr('The toner is used up: replace the cartridge'),
    'Toner cartridge missing': tr('No toner cartridge, or it is not in properly: put it in again'),
    'Out of paper or not fed': tr('Out of paper, or the sheet was not fed: check the paper, then press Start on the printer'),
    'Wrong paper size': tr('The paper in the tray is not the size of the job'),
    'Wrong paper type': tr('The paper in the tray is not the type of the job'),
    'Cover open': tr('The cover is open: close it'),
    'Open the front output cover': tr('Open the front output cover before printing'),
    'Cooling down': tr('The printer is too hot: it goes on when it has cooled down'),
    'Printer memory full': tr('The page did not fit in the printer: print it again, or choose 300 dpi'),
  };

  // the first reason is the message's; another one is only a low toner
  function reasonText(p: PrinterState, r: string, i: number): string {
    if (i === 0 && ADVICE[p.message]) return ADVICE[p.message];
    if (i === 0 && /^Printer fault/.test(p.message))
      return `${server(p.message)}. ${tr('The printer reports a fault: turn it off and on again')}`;
    if (r === 'marker-supply-low-warning' && !p.color) return TONER_LOW;
    if (i === 0 && /^other-/.test(r)) return server(p.message);
    return REASONS[r] || r.replace(/-(error|warning|report)$/, '').replace(/-/g, ' ');
  }

  function inkColor(s: Supply): string {
    const cs = s.color.match(/#[0-9a-f]{6}/gi) || ['#888'];
    return cs.length > 1 ? `linear-gradient(90deg, ${cs.join(', ')})` : cs[0];
  }

  // the device's clock is set over the network; without it, no time
  function ago(t: number): string {
    if (t < 1.6e9) return '';
    const s = Math.max(0, Date.now() / 1000 - t);
    if (s < 60) return tr('just now');
    if (s < 3600) return tr('{0} min ago', Math.round(s / 60));
    if (s < 86400) return tr('{0} h ago', Math.round(s / 3600));
    return tr('{0} d ago', Math.round(s / 86400));
  }

  async function chooseFile(p: PrinterState) {
    const [f] = await pickFiles(tr('Choose a file to print'), false);
    if (f) {
      selectPrinter(p.path);
      openPrint(f);
    }
  }

  // the upload input is shared: remember which printer asked
  let target = '';
  function chooseUpload(p: PrinterState) {
    target = p.path;
    input.click();
  }

  async function upload(e: Event) {
    const list = (e.target as HTMLInputElement).files;
    const file = list?.[0];
    (e.target as HTMLInputElement).value = '';
    if (!file) return;
    if (!isSupported(file.type, file.name)) return toast(tr('Choose a PDF or an image'), 'error');
    const dest = target; // another printer's upload may start while this one is stored
    try {
      const f = await addFile({ name: file.name, blob: file, source: 'upload' });
      selectPrinter(dest);
      openPrint(f);
    } catch (err) {
      toast(tr('Cannot open {0}: {1}', file.name, (err as Error).message), 'error');
    }
  }

  let testing = $state(false);

  // a page drawn in the browser, printed like any document
  async function testPage(p: PrinterState) {
    testing = true;
    try {
      const paper = sheetFromHmm(p.papers[0]);
      const dpi = p.resolutions[p.resolutions.length - 1];
      const info = [
        tr('Printer: {0}', p?.name || ''),
        tr('Model: {0}', p?.model || ''),
        tr('Printed from {0} on {1}', location.host, new Date().toLocaleString(LOCALE)),
        tr('{0}, {1} dpi, gray. The frame is 5 mm inside the sheet.', paper.name, dpi),
      ];
      const signal = new AbortController().signal;
      const doc = await renderJob(
        testPageSource(paper, info),
        { paper, fit: 'actual', orientation: 'portrait', pages: [0], copies: 1, gray: true, dpi, margins: marginsFromHmm(p.margins) },
        () => {},
        signal,
      );
      await sendJob(doc, tr('Test page'), p.path, () => {}, signal);
      toast(tr('Test page printed'), 'ok');
    } catch (e) {
      toast(tr('Test page failed: {0}', (e as Error).message), 'error');
    } finally {
      testing = false;
    }
  }

  // the form for a new cartridge: which printer's is open, and its pages
  let changing = $state(-1);
  let capacity = $state(1200);

  function number(n: number): string {
    return n.toLocaleString(LOCALE, { maximumFractionDigits: n < 10 ? 1 : 0 });
  }

  function openToner(p: PrinterState) {
    capacity = p.toner?.capacity ?? 1200;
    changing = p.id;
  }

  async function saveToner(p: PrinterState, what: 'new' | 'capacity') {
    const pages = Math.round(Number(capacity));
    if (!(pages >= 100 && pages <= 20000)) return toast(tr('Pages: a number from 100 to 20000'), 'error');
    try {
      await setToner(p, what, pages);
      changing = -1;
      toast(what === 'new' ? tr('Counting from a new cartridge') : tr('Saved'), 'ok');
    } catch (e) {
      toast(tr('Failed: {0}', (e as Error).message), 'error');
    }
  }

  async function identify(p: PrinterState | undefined) {
    try {
      await identifyPrinter(p?.path || DEFAULT_PATH);
      toast(tr('The light on the printer box flashes blue'), 'ok');
    } catch (e) {
      toast(tr('Failed: {0}', (e as Error).message), 'error');
    }
  }

  async function cancel(p: PrinterState, id: number) {
    try {
      const r = await cancelJob(id, p.path);
      if (!statusOk(r.status)) throw new Error(statusText(r));
      toast(tr('Canceling: the sheet is finished and ejected'));
    } catch (e) {
      toast(tr('Cannot cancel: {0}', (e as Error).message), 'error');
    }
  }
</script>

<div class="grid">
  {#if !shown.length}
    <section class="card hero">
      <div class="art"><Printer size={40} strokeWidth={1.5} /></div>
      <div class="grow">
        <div class="row wrap">
          <h1 class="ellipsis">{tr('Printer')}</h1>
          <span class="pill {device.loaded ? 'err' : ''}"><span class="dot"></span>{device.loaded ? tr('Unavailable') : tr('Connecting…')}</span>
        </div>
        <div class="actions row wrap">
          <button class="btn ghost" onclick={() => identify(undefined)} disabled={!device.online}><Lightbulb size={17} /> {tr('Identify')}</button>
        </div>
      </div>
    </section>
  {/if}

  {#each shown as p (p.id)}
    {@const st = status(p)}
    {@const active = activeJob(p)}
    <section class="card hero" class:second={many && p !== shown[0]}>
      <div class="art"><Printer size={40} strokeWidth={1.5} /></div>
      <div class="grow">
        <div class="row wrap">
          <h1 class="ellipsis">{(p.supported ? p.name : p.device) || tr('Printer')}</h1>
          <span class="pill {st.tone}"><span class="dot"></span>{st.text}</span>
        </div>
        {#if !p.supported}
          <p class="muted">{tr('{0}: not supported. Nothing can be printed on it.', p.device || tr('This printer'))}</p>
          {#if p === shown[0]}
            <div class="actions row wrap">
              <button class="btn ghost" onclick={() => identify(p)} disabled={!device.online}><Lightbulb size={17} /> {tr('Identify')}</button>
            </div>
          {/if}
        {:else}
          <p class="muted">
            {p.model}{p.color ? '' : ` · ${tr('black and white')}`}{p.connected && p.message && server(p.message) !== st.text ? ` · ${server(p.message)}` : ''}
          </p>
          <div class="actions row wrap">
            <button class="btn primary" onclick={() => chooseUpload(p)} disabled={!p.connected || !p.present}>
              <Upload size={17} /> {tr('Upload & print')}
            </button>
            <button class="btn" onclick={() => chooseFile(p)} disabled={!p.connected || !p.present}>
              <FolderOpen size={17} /> {tr('Print from Files')}
            </button>
            <button class="btn" onclick={() => testPage(p)} disabled={!p.connected || !p.present || testing}>
              <FileCheck size={17} /> {tr('Print test page')}
            </button>
            {#if p === shown[0]}
              <button class="btn ghost" onclick={() => identify(p)} disabled={!device.online}><Lightbulb size={17} /> {tr('Identify')}</button>
            {/if}
          </div>
        {/if}
      </div>
    </section>

    {#if p.supported && p.reasons.length}
      <section class="card card-pad alerts">
        {#each p.reasons as r, i}
          <div class="row">
            <CircleAlert size={18} class={r.endsWith('-error') ? 'err' : 'warn'} />
            <span>{reasonText(p, r, i)}</span>
          </div>
        {/each}
      </section>
    {/if}

    {#if active}
      <section class="card card-pad job">
        <div class="row">
          <div class="grow">
            <h2 class="ellipsis">{active.name}</h2>
            <p class="muted small">
              {active.state === 'pending' ? tr('Waiting for the document') : tr('Page {0}', active.pages + 1)} · {tr('{0} received', formatSize(active.bytes))}{active.user
                ? ` · ${tr('from {0}', active.user)}`
                : ''}
            </p>
          </div>
          <button class="btn danger" onclick={() => cancel(p, active.id)}><CircleStop size={17} /> {tr('Cancel')}</button>
        </div>
        <div class="bar indeterminate"><div></div></div>
      </section>
    {/if}

    {#if p.supported}
      <section class="card card-pad">
        <h2>{p.color ? tr('Ink') : tr('Toner')}</h2>
        {#if p.supplies.length && !(p.toner && p.supplies.every((s) => s.level < 0))}
          <div class="inks">
            {#each p.supplies as s}
              <div class="ink">
                <div class="row"><span class="grow">{tr(s.name)}</span><b>{s.level < 0 ? tr('unknown') : p.color || !s.level ? s.level + '%' : tr('about {0}%', s.level)}</b></div>
                <div class="bar">
                  <div style:width={(s.level >= 0 ? s.level : 0) + '%'} style:background={inkColor(s)}></div>
                </div>
              </div>
            {/each}
          </div>
          <p class="muted small">{p.toner?.estimated ? tr('An estimate: the printer box counts the black dots it prints.') : p.color ? tr('Refilled cartridges report "unknown".') : p.supplies.every((s) => s.level < 0) ? tr('The printer does not know how much toner is left.') : tr('The printer reports its toner in steps of 10%.')}</p>
        {:else if p.toner && !p.toner.known}
          <p class="muted small">{tr('The printer does not know how much toner is left. The printer box counts what is used; what is left shows after you put in a new cartridge.')}</p>
        {:else if !p.toner}
          <p class="muted">
            {p.connected ? (p.color ? tr('The printer has not reported its ink yet.') : tr('The printer has not reported its toner yet.')) : tr('No printer connected.')}
          </p>
        {/if}
        {#if p.toner}
          {@const t = p.toner}
          {@const left = tonerLeft(t)}
          <dl class="count small">
            {#if left !== null}<dt>{tr('Normal pages left')}</dt><dd>{tr('about {0}', number(left))}</dd>{/if}
            <dt>{tr('Toner used, in normal pages')}</dt><dd>{number(t.used)}</dd>
            <dt>{tr('Sheets printed')}</dt><dd>{number(t.pages)}</dd>
            {#if t.since}<dt>{tr('Counted since')}</dt><dd>{new Date(t.since * 1000).toLocaleDateString(LOCALE)}</dd>{/if}
            {#if t.last}<dt>{t.last.known ? tr('The cartridge before, in normal pages') : tr('The cartridge before, only since counting began')}</dt><dd>{number(t.last.used)}</dd>{/if}
          </dl>
          <p class="muted small">{tr('A normal page is 5% black, as on the cartridge box. Prints that bypass the printer box are not counted.')}</p>
          {#if changing === p.id}
            <label class="pages small">
              {tr('Pages the new cartridge prints (from its box)')}
              <input class="input" type="number" min="100" max="20000" step="100" bind:value={capacity} />
            </label>
            <div class="row wrap">
              <button class="btn primary" onclick={() => saveToner(p, 'new')}>{tr('Count from zero')}</button>
              {#if t.known}<button class="btn" onclick={() => saveToner(p, 'capacity')}>{tr('Change the pages only')}</button>{/if}
              <button class="btn ghost" onclick={() => (changing = -1)}>{tr('Cancel')}</button>
            </div>
          {:else}
            <button class="btn" onclick={() => openToner(p)} disabled={!device.online}>{tr('I put in new toner')}</button>
          {/if}
        {/if}
      </section>

      <section class="card card-pad">
        <h2>{tr('Recent jobs')}</h2>
        {#if p.jobs.length}
          <ul class="jobs">
            {#each p.jobs as j (j.id)}
              {@const [label, tone] = jobLabel(p, j)}
              <li class="row">
                <div class="grow">
                  <div class="ellipsis">{j.name === 'Untitled' ? tr('Untitled') : j.name}</div>
                  <div class="muted small">
                    {[count(j.pages, 'page'), ago(j.time), j.user].filter(Boolean).join(' · ')}
                  </div>
                </div>
                <span class="pill {tone}">{label}</span>
              </li>
            {/each}
          </ul>
        {:else}
          <p class="muted">{tr('No jobs since the printer box started.')}</p>
        {/if}
      </section>
    {/if}
  {/each}

  <input bind:this={input} type="file" accept="application/pdf,image/*" hidden onchange={upload} />

  <section class="card card-pad tips">
    <h2>{tr('Other ways to print')}</h2>
    <p class="muted small">
      {tr('iPhone, iPad and Mac: AirPrint (Share → Print). Android: the default print service.')}
      {scanAvailable()
        ? tr('The button on the printer box scans a page into Files; press it twice for a test page, hold it to cancel.')
        : tr('The button on the printer box: press it twice for a test page, hold it to cancel.')}
    </p>
  </section>
</div>

<style>
  .grid {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 18px;
  }
  .hero,
  .alerts,
  .job {
    grid-column: 1 / -1;
  }
  .hero.second {
    margin-top: 14px;
  }
  .hero {
    display: flex;
    gap: 22px;
    padding: 24px;
    align-items: center;
  }
  .art {
    display: grid;
    place-items: center;
    width: 92px;
    height: 92px;
    border-radius: 24px;
    background: var(--accent-soft);
    color: var(--accent);
    flex: none;
  }
  .actions {
    margin-top: 16px;
  }
  h2 {
    margin-bottom: 12px;
  }
  .alerts {
    display: grid;
    gap: 6px;
  }
  .alerts :global(.warn) {
    color: var(--warn);
  }
  .alerts :global(.err) {
    color: var(--err);
  }
  .job h2 {
    margin: 0;
  }
  .job .bar {
    margin-top: 12px;
  }
  .indeterminate > div {
    width: 35%;
    animation: slide 1.4s ease-in-out infinite;
  }
  @keyframes slide {
    from {
      transform: translateX(-100%);
    }
    to {
      transform: translateX(300%);
    }
  }
  .inks {
    display: grid;
    gap: 14px;
    margin-bottom: 12px;
  }
  .ink .bar {
    height: 10px;
    margin-top: 6px;
    border-radius: 5px;
  }
  .ink .bar > div {
    border-radius: 5px;
  }
  .count {
    display: grid;
    grid-template-columns: 1fr auto;
    gap: 6px 14px;
    margin: 12px 0;
  }
  .count dd {
    margin: 0;
    font-weight: 600;
    text-align: right;
  }
  .pages {
    display: grid;
    gap: 6px;
    margin: 14px 0 10px;
  }
  .count ~ .btn {
    margin-top: 12px;
  }
  .jobs {
    list-style: none;
    margin: 0;
    padding: 0;
    display: grid;
  }
  .jobs li {
    padding: 9px 0;
    border-top: 1px solid var(--border);
  }
  .jobs li:first-child {
    border-top: 0;
    padding-top: 0;
  }
  .tips {
    grid-column: 1 / -1;
  }
  .tips h2 {
    margin-bottom: 6px;
  }
  @media (max-width: 900px) {
    .grid {
      grid-template-columns: 1fr;
    }
    .hero {
      flex-direction: column;
      align-items: flex-start;
      gap: 14px;
      padding: 18px;
    }
    .art {
      width: 60px;
      height: 60px;
      border-radius: 16px;
    }
  }
</style>
