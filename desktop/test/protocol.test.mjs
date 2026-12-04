// SPDX-License-Identifier: AGPL-3.0-only
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { buttons, modeFromAck, op, packet, screenPoint, wheel } from '../protocol.mjs';

test('matches the MPC wire format and rejects malformed input', () => {
  const token = 0x2123;
  assert.deepEqual(packet(op.hello, token), [240, 125, 79, 83, 77, 1, 1, 35, 66, 247]);
  assert.deepEqual(packet(op.control, token, wheel, 127).slice(6), [5, 35, 66, 5, 127, 247]);
  assert.deepEqual(packet(op.button, token, buttons.push, 0).slice(6), [3, 35, 66, 23, 0, 247]);
  assert.throws(() => packet(op.pad, 0, 1, 100), RangeError);
  assert.throws(() => packet(op.pad, token, 1, 128), RangeError);
  assert.throws(() => packet(op.pointerDown, token, 1), RangeError);
});
test('only accepts an acknowledgement for the current connection', () => {
  assert.equal(modeFromAck(Uint8Array.from(packet(op.ack, 43, 2)), 43), 2);
  assert.equal(modeFromAck(packet(op.ack, 43, 0), 43), 0);
  assert.equal(modeFromAck(packet(op.ack, 44, 1), 43), null);
  assert.equal(modeFromAck(packet(op.ack, 43, 9), 43), null);
  assert.equal(modeFromAck(packet(op.pad, 43, 0, 100), 43), null);
});
test('maps enlarged and letterboxed displays back to the 320×240 screen', () => {
  const rect = { left: 100, top: 50, width: 800, height: 480 };
  assert.deepEqual(screenPoint(rect, 500, 290), [160, 120]);
  assert.deepEqual(screenPoint(rect, 180, 50), [0, 0]);
  assert.equal(screenPoint(rect, 179, 51), null);
  assert.equal(screenPoint(rect, 820, 50), null);
});
