import { toast } from './ui.svelte';
import type { StoredFile } from './files.svelte';
import { tr } from './i18n';

class Busy extends Error {}

export async function dav(path = '', body?: BodyInit) {
  const res = await fetch('/api/webdav' + path, {
    method: body === undefined ? 'GET' : 'POST',
    headers: { 'X-WebDAV': '1' },
    cache: 'no-store',
    body,
  });
  const text = await res.text();
  if (res.status === 409 && text === 'WebDAV busy') throw new Busy(text);
  if (!res.ok) throw new Error(text || `HTTP ${res.status}`);
  return text;
}

export const batch = $state({ progress: '' });

let queue = Promise.resolve();

export function upload(files: StoredFile[], automatic = false) {
  queue = queue.then(() => send(files, automatic));
  return queue;
}

async function sendScan(body: Blob, progress: string) {
  const deadline = Date.now() + 30 * 60 * 1000;
  for (;;) {
    try {
      await dav();
      batch.progress = progress;
      await dav('/scan', body);
      return;
    } catch (e) {
      if (!(e instanceof Busy) || Date.now() >= deadline) throw e;
      batch.progress = tr('Waiting for WebDAV');
      await new Promise(resolve => setTimeout(resolve, 2000));
    }
  }
}

async function send(files: StoredFile[], automatic: boolean) {
  let done = 0;
  try {
    for (const file of files) {
      batch.progress = tr('Uploading {0}/{1}', done + 1, files.length);
      const name = new TextEncoder().encode(file.name);
      if (!name.length || name.length > 255) throw new Error(tr('Use a filename of 1–255 bytes.'));
      const body = new Blob([new Uint8Array([name.length]), name, file.blob]);
      if (automatic) await sendScan(body, batch.progress);
      else await dav('/upload', body);
      done++;
    }
    toast(tr('Uploaded {0} to WebDAV', done), 'ok');
  } catch (e) {
    toast(tr('{0}/{1} uploaded. {2}: {3}', done, files.length, files[done].name, (e as Error).message), 'error');
  } finally {
    batch.progress = '';
  }
}
