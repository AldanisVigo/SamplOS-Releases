// SPDX-License-Identifier: AGPL-3.0-only
// The hardware counterpart is src/opensampl/remote_protocol.h.
const prefix = [0xf0, 0x7d, 79, 83, 77, 1];
export const op = Object.freeze({
  hello: 1, bye: 2, button: 3, pad: 4, control: 5,
  pointerDown: 6, pointerUp: 7, release: 8, ack: 9, pointerMove: 10,
});
const argumentCounts = [null, 0, 0, 2, 2, 2, 4, 0, 0, 1, 4];

export function packet(operation, token, ...args) {
  if (!Number.isInteger(token) || token <= 0 || token >= 16384 ||
      argumentCounts[operation] !== args.length ||
      args.some(arg => !Number.isInteger(arg) || arg < 0 || arg > 127))
    throw new RangeError('Invalid OpenSampl Remote MIDI message');
  return [...prefix, operation, token & 127, token >> 7, ...args, 0xf7];
}

export function modeFromAck(bytes, token) {
  if (!bytes || bytes.length !== 11 || !prefix.every((byte, i) => bytes[i] === byte) ||
      bytes[6] !== op.ack || bytes[7] !== (token & 127) || bytes[8] !== token >> 7 ||
      bytes[10] !== 0xf7)
    return null;
  return bytes[9] <= 2 ? bytes[9] : null;
}

export function screenPoint(rect, clientX, clientY) {
  const scale = Math.min(rect.width / 320, rect.height / 240);
  if (scale <= 0) return null;
  const x = Math.floor((clientX - rect.left - (rect.width - 320 * scale) / 2) / scale);
  const y = Math.floor((clientY - rect.top - (rect.height - 240 * scale) / 2) / scale);
  return x >= 0 && x < 320 && y >= 0 && y < 240 ? [x, y] : null;
}

export const buttons = Object.freeze({
  sample: 0, seq: 1, padFx: 2, knobFx: 3, shift: 4, bank: 5, erase: 6, repeat: 7,
  b1: 8, b2: 9, b3: 10, chop: 11, mute: 12, loop: 13, levels: 14,
  browser: 15, tempo: 16, minus: 17, plus: 18, sampleRec: 19, rec: 20, stop: 21, play: 22, push: 23,
});
export const wheel = 5;
export const padKeys = [
  'KeyZ', 'KeyX', 'KeyC', 'KeyV', 'KeyA', 'KeyS', 'KeyD', 'KeyF',
  'KeyQ', 'KeyW', 'KeyE', 'KeyR', 'Digit1', 'Digit2', 'Digit3', 'Digit4',
];
