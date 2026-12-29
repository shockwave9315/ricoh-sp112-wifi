// Why the scanner page cannot scan: no printer attached, or one whose scanner
// the firmware does not drive (printer_driver_t.scanner).
import { tr } from './i18n.ts';
export function noScannerMessage(printerConnected: boolean | undefined, model?: string): string {
  return printerConnected
    ? tr("The {0}'s scanner is not supported; printing works.", model || 'printer')
    : tr('No scanner: is the printer on and connected?');
}
