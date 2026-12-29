// A finished job is told from one that was canceled or dropped: the IPP
// request itself succeeds in all three cases.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { decodeResponse, jobError } from '../src/lib/ipp.ts';

function reply(status: number, state?: number) {
  const name = new TextEncoder().encode('job-state');
  const attr = state ? [0x02, 0x23, 0, name.length, ...name, 0, 4, 0, 0, 0, state] : [];
  return jobError(decodeResponse(new Uint8Array([2, 0, status >> 8, status & 0xff, 0, 0, 0, 1, ...attr, 3]).buffer));
}

test('a completed job is fine', () => assert.equal(reply(0, 9), null));
test('a canceled job is a cancel', () => assert.equal(reply(0, 7)?.name, 'AbortError'));
test('a dropped job is an error', () => assert.equal(reply(0, 8)?.name, 'Error'));
test('an IPP error is an error', () => assert.equal(reply(0x500, 8)?.name, 'Error'));
