<script lang="ts">
  import CloudUpload from '@lucide/svelte/icons/cloud-upload';
  import { device } from '../lib/device.svelte';
  import type { StoredFile } from '../lib/files.svelte';
  import { batch, upload } from '../lib/webdav.svelte';
  import { tr } from '../lib/i18n';

  let { files, disabled = false }: { files: StoredFile[]; disabled?: boolean } = $props();
</script>

{#if device.dav?.enabled}
  <button class="btn" disabled={disabled || !files.length || !!batch.progress || !!device.dav.busy}
    onclick={() => upload(files)}>
    <CloudUpload size={17} /> {batch.progress || tr('Upload to WebDAV')}
  </button>
{/if}
