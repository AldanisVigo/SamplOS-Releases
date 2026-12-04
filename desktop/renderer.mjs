// SPDX-License-Identifier: AGPL-3.0-only
import { buttons, modeFromAck, op, packet, padKeys, screenPoint, wheel } from './protocol.mjs';

const byId = id => document.getElementById(id);
const video = byId('video');
const screen = byId('screen');
const connect = byId('connect');
const connectNetwork = byId('connect-network');
const cameraPicker = byId('camera');
const dialog = byId('keys-dialog');
const padNames = 'ZXCVASDFQWER1234';
const toggleShift = document.querySelector('[data-button="shift"]');
const isMpc = label => /\bmpc\s*sample\b/i.test(label ?? '');
let running = false, busy = false, generation = 0, mediaAllowed = false;
let cameraRequest = 0, videoStream = null, videoDevice = '', cameraError = '';
let midi = null, midiInput = null, midiOutput = null, midiMode = 0, midiError = '';
let token = 0, lastAck = 0, stickyShift = false, mirroredPointer = null;
const holds = new Map();

function makeButton(text, name) {
  const button = document.createElement('button');
  button.type = 'button';
  button.textContent = text;
  if (name) button.dataset.button = name;
  return button;
}

for (let i = 15; i >= 0; --i) {
  const pad = Math.floor(i / 4) * 4 + 3 - (i % 4);
  const button = makeButton(String(pad + 1));
  button.dataset.pad = pad;
  button.setAttribute('aria-label', 'Pad ' + (pad + 1));
  const key = document.createElement('kbd');
  key.textContent = padNames[pad];
  button.append(key);
  byId('pads').append(button);
}

for (const [name, label] of Object.entries({
  sample: 'Main', seq: 'Seq', browser: 'Samples', chop: 'Chop',
  mute: 'Mute', loop: 'Loop', levels: '16 Levels', padFx: 'Pad FX',
  knobFx: 'Knob FX', bank: 'Bank', tempo: 'Tap', repeat: 'Repeat',
  erase: 'Erase', minus: '−', plus: '+',
})) byId('modes').append(makeButton(label, name));

for (const [index, name] of ['Volume', 'K1', 'K2', 'K3', 'Fader'].entries()) {
  const label = document.createElement('label');
  label.textContent = name;
  const slider = document.createElement('input');
  slider.type = 'range';
  slider.min = 0;
  slider.max = 127;
  slider.value = index === 0 ? 100 : 64;
  slider.dataset.control = index;
  slider.addEventListener('input', () => send(op.control, index, Number(slider.value)));
  label.append(slider);
  byId('knobs').append(label);
}

function send(operation, ...args) {
  if (!midiOutput || midiOutput.state !== 'connected' || !token) return false;
  if (operation !== op.hello && operation !== op.bye && operation !== op.release && midiMode !== 2)
    return false;
  try {
    midiOutput.send(packet(operation, token, ...args));
    return true;
  } catch {
    return false;
  }
}

function drawStatus() {
  const viewing = !!videoStream;
  const controlling = midiMode === 2;
  const status = byId('link-status');
  status.textContent = controlling ? 'Remote control' : viewing || midiMode === 1 ? 'View only' :
    running ? 'Waiting for MPC' : 'Disconnected';
  status.dataset.live = String(viewing || controlling);
  connect.textContent = running ? 'Disconnect Camera' : 'USB Camera';
  connect.disabled = busy;
  video.hidden = !viewing;
  byId('empty').hidden = viewing;
  screen.classList.toggle('controllable', viewing && controlling);
  byId('empty-title').textContent = running ? 'Waiting for the MPC display' : 'Connect your MPC Sample';
  byId('empty-detail').textContent = cameraError || (running ?
    'Check USB Screen Sharing on the MPC and use a USB-C data cable.' :
    'On the MPC, open Settings with SHIFT + Pad 8 and set USB Network Remote to View or Control.');
  byId('display-hint').textContent = midiError || (controlling ?
    (viewing ? 'Click pads, screen buttons or the sequence grid. Scroll to turn the encoder.' : 'Controls connected. Waiting for video.') :
    viewing ? 'Select Control on the MPC to enable mouse and keyboard input.' :
    'Use a USB-C data cable.');
  for (const control of document.querySelectorAll('[data-button], [data-pad], [data-wheel], [data-control]'))
    control.disabled = !controlling;
}

function clearLocalControls() {
  holds.clear();
  stickyShift = false;
  mirroredPointer = null;
  toggleShift.setAttribute('aria-pressed', 'false');
  document.querySelectorAll('.active').forEach(button => button.classList.remove('active'));
}

function releaseAll() {
  send(op.release);
  clearLocalControls();
}

function onAck(event) {
  const mode = modeFromAck(event.data, token);
  if (mode === null) return;
  if (mode === 0) {
    running = false;
    cameraRequest = 0;
    stopVideo();
    disconnectMidi();
    cameraError = 'USB Screen Sharing was turned off on the MPC.';
    drawStatus();
    return;
  }
  lastAck = performance.now();
  if (midiMode !== mode) {
    if (midiMode === 2) releaseAll();
    midiMode = mode;
    drawStatus();
  }
}

function disconnectMidi() {
  if (midiInput) midiInput.removeEventListener('midimessage', onAck);
  releaseAll();
  send(op.bye);
  midiInput = midiOutput = null;
  midiMode = 0;
  token = 0;
  lastAck = 0;
}

function refreshMidi() {
  if (!running || !midi) return;
  const matches = ports => [...ports.values()].filter(port => port.state === 'connected' && isMpc(port.name));
  const inputs = matches(midi.inputs), outputs = matches(midi.outputs);
  if (inputs.length !== 1 || outputs.length !== 1) {
    disconnectMidi();
    midiError = inputs.length > 1 || outputs.length > 1 ? 'Connect one MPC Sample to enable controls.' : '';
    return;
  }
  if (midiInput === inputs[0] && midiOutput === outputs[0]) return;
  disconnectMidi();
  midiInput = inputs[0];
  midiOutput = outputs[0];
  token = 1 + (crypto.getRandomValues(new Uint16Array(1))[0] % 16383);
  midiInput.addEventListener('midimessage', onAck);
  midiError = '';
  send(op.hello);
}

function stopVideo() {
  const stream = videoStream;
  videoStream = null;
  videoDevice = '';
  video.srcObject = null;
  stream?.getTracks().forEach(track => track.stop());
}

async function findVideo() {
  if (!running || !mediaAllowed || cameraRequest) return;
  const request = ++generation;
  cameraRequest = request;
  const desired = cameraPicker.value;
  try {
    const devices = (await navigator.mediaDevices.enumerateDevices())
      .filter(device => device.kind === 'videoinput' && isMpc(device.label));
    if (cameraRequest !== request || !running) return;
    const chosen = devices.find(device => device.deviceId === desired) ??
      devices.find(device => /screen/i.test(device.label)) ?? devices[0];
    cameraPicker.replaceChildren(...devices.map(device => new Option(device.label, device.deviceId)));
    byId('camera-picker').hidden = devices.length < 2;
    if (!chosen) { stopVideo(); return; }
    cameraPicker.value = chosen.deviceId;
    if (chosen.deviceId === videoDevice && videoStream?.active) return;
    stopVideo();
    const stream = await navigator.mediaDevices.getUserMedia({
      audio: false, video: { deviceId: { exact: chosen.deviceId }, width: { ideal: 640 },
        height: { ideal: 480 }, frameRate: { ideal: 30 } },
    });
    if (cameraRequest !== request || !running) { stream.getTracks().forEach(track => track.stop()); return; }
    videoStream = stream;
    videoDevice = chosen.deviceId;
    cameraError = '';
    video.srcObject = stream;
    stream.getVideoTracks()[0].addEventListener('ended', () => {
      if (videoStream === stream) { stopVideo(); releaseAll(); drawStatus(); }
    });
    await video.play();
  } catch (error) {
    if (cameraRequest !== request) return;
    stopVideo();
    cameraError = error.name === 'NotAllowedError' ? 'Allow camera access for SamplOS Remote in your computer settings.' :
      'The MPC display is unavailable. Close other apps using the MPC camera and try again.';
  } finally {
    if (cameraRequest === request) { cameraRequest = 0; drawStatus(); }
  }
}

connectNetwork.hidden = !window.remoteApp?.openNetworkViewer;
connectNetwork.addEventListener('click', async () => {
  connectNetwork.disabled = true;
  connectNetwork.textContent = 'Connecting…';
  try {
    if (!await window.remoteApp.openNetworkViewer())
      throw new Error('MPC unavailable');
    byId('empty-detail').textContent = 'The USB Network viewer is open in its own window.';
  } catch {
    byId('empty-detail').textContent =
      'MPC unavailable. In MPC Settings, turn on USB Network Remote, then try again.';
  } finally {
    connectNetwork.textContent = 'USB Network';
    connectNetwork.disabled = false;
  }
});

connect.addEventListener('click', () => {
  if (running) {
    running = false;
    cameraRequest = 0;
    stopVideo();
    disconnectMidi();
    cameraError = midiError = '';
    drawStatus();
    return;
  }
  void connectMpc();
});

async function connectMpc() {
  if (running || busy) return;
  running = busy = true;
  cameraError = midiError = '';
  connect.blur();
  drawStatus();
  const startMidi = async () => {
    try {
      midi = await navigator.requestMIDIAccess({ sysex: true });
      midi.onstatechange = () => { refreshMidi(); drawStatus(); };
      refreshMidi();
    } catch {
      midiError = 'USB MIDI access is unavailable. For browser control, use Chrome or Edge and allow MIDI.';
    }
  };
  const startVideo = async () => {
    try {
      if (window.remoteApp) {
        mediaAllowed = await window.remoteApp.cameraAccess();
      } else {
        const devices = await navigator.mediaDevices.enumerateDevices();
        if (devices.some(device => device.kind === 'videoinput' && !device.label) &&
            !devices.some(device => isMpc(device.label))) {
          // Browsers hide camera labels until permission is granted. Stop the
          // permission stream before selecting the MPC, and never display it.
          const request = await navigator.mediaDevices.getUserMedia({ video: true, audio: false });
          request.getTracks().forEach(track => track.stop());
        }
        mediaAllowed = true;
      }
      if (!mediaAllowed) {
        cameraError = 'Allow camera access for SamplOS Remote in your computer settings.';
        return;
      }
      await findVideo();
    } catch {
      mediaAllowed = false;
      cameraError = 'Camera access is unavailable. Allow camera access and try USB Camera again.';
    }
  };
  await Promise.all([startMidi(), startVideo()]);
  busy = false;
  if (!mediaAllowed && !midi) running = false;
  drawStatus();
}

cameraPicker.addEventListener('change', findVideo);
navigator.mediaDevices?.addEventListener('devicechange', findVideo);
setInterval(() => {
  if (!running) return;
  if (midiMode && performance.now() - lastAck > 1600) {
    releaseAll();
    midiMode = 0;
    drawStatus();
  }
  send(op.hello);
}, 450);
setInterval(() => {
  if (running && !videoStream) findVideo();
  if (running && !midiOutput) refreshMidi();
}, 1700);

function edge(action, pressed) {
  if (action.kind === 'pad') return send(op.pad, action.index, pressed ? 100 : 0);
  return send(op.button, action.index, pressed ? 1 : 0);
}

function keyFor(action) { return action.kind + action.index; }

function setHeld(action, source, down) {
  const key = keyFor(action);
  if (down) {
    const held = holds.get(key);
    if (held) { held.add(source); return; }
    if (!edge(action, true)) return;
    holds.set(key, new Set([source]));
  } else {
    const held = holds.get(key);
    if (!held?.delete(source) || held.size) return;
    holds.delete(key);
    edge(action, false);
  }
  action.element?.classList.toggle('active', holds.has(key));
}

const buttonActions = new Map();
const padActions = new Map();
for (const element of document.querySelectorAll('[data-button], [data-pad]')) {
  const isPad = element.dataset.pad !== undefined;
  const index = isPad ? Number(element.dataset.pad) : buttons[element.dataset.button];
  const action = { kind: isPad ? 'pad' : 'button', index, element };
  (isPad ? padActions : buttonActions).set(index, action);
  if (element === toggleShift) continue;
  element.addEventListener('pointerdown', event => {
    if (event.button !== 0 || element.disabled) return;
    event.preventDefault();
    element.setPointerCapture(event.pointerId);
    setHeld(action, event.pointerId, true);
  });
  for (const type of ['pointerup', 'pointercancel', 'lostpointercapture'])
    element.addEventListener(type, event => setHeld(action, event.pointerId, false));
  element.addEventListener('click', event => {
    if (event.detail !== 0) return;
    setHeld(action, 'click', true);
    setHeld(action, 'click', false);
  });
}

toggleShift.addEventListener('click', () => {
  stickyShift = !stickyShift;
  setHeld(buttonActions.get(buttons.shift), 'sticky', stickyShift);
  toggleShift.setAttribute('aria-pressed', String(stickyShift));
});

function turn(delta) { send(op.control, wheel, delta & 127); }

for (const element of document.querySelectorAll('[data-wheel]'))
  element.addEventListener('click', () => turn(Number(element.dataset.wheel)));

screen.addEventListener('pointerdown', event => {
  if (event.button !== 0 || midiMode !== 2 || video.hidden || mirroredPointer !== null) return;
  const point = screenPoint(video.getBoundingClientRect(), event.clientX, event.clientY);
  if (!point) return;
  const [x, y] = point;
  if (!send(op.pointerDown, x & 127, x >> 7, y & 127, y >> 7)) return;
  mirroredPointer = event.pointerId;
  screen.setPointerCapture(event.pointerId);
});
let queuedMove;
let moveFrame = 0;
screen.addEventListener('pointermove', event => {
  if (mirroredPointer !== event.pointerId || midiMode !== 2) return;
  queuedMove = screenPoint(video.getBoundingClientRect(), event.clientX, event.clientY);
  if (moveFrame) return;
  moveFrame = requestAnimationFrame(() => {
    moveFrame = 0;
    if (mirroredPointer !== event.pointerId || !queuedMove) return;
    const [x, y] = queuedMove;
    send(op.pointerMove, x & 127, x >> 7, y & 127, y >> 7);
  });
});
for (const type of ['pointerup', 'pointercancel', 'lostpointercapture'])
  screen.addEventListener(type, event => {
    if (mirroredPointer !== event.pointerId) return;
    send(op.pointerUp);
    mirroredPointer = null;
  });
screen.addEventListener('wheel', event => {
  if (midiMode !== 2 || video.hidden || !event.deltaY) return;
  event.preventDefault();
  turn(Math.sign(event.deltaY));
}, { passive: false });

const keyButtons = {
  Space: buttons.play, Escape: buttons.stop, Enter: buttons.push,
  F1: buttons.b1, F2: buttons.b2, F3: buttons.b3, Minus: buttons.minus,
  Equal: buttons.plus, NumpadAdd: buttons.plus, NumpadSubtract: buttons.minus,
  Delete: buttons.erase, Backspace: buttons.erase, ShiftLeft: buttons.shift, ShiftRight: buttons.shift,
};
function keyboardAction(code) {
  const pad = padKeys.indexOf(code);
  if (pad >= 0) return padActions.get(pad);
  if (code in keyButtons) return buttonActions.get(keyButtons[code]);
  return null;
}
const arrows = { ArrowLeft: -1, ArrowDown: -1, ArrowRight: 1, ArrowUp: 1 };
window.addEventListener('keydown', event => {
  if (midiMode !== 2 || dialog.open || event.ctrlKey || event.metaKey || event.altKey ||
      event.target.closest?.('input, select') ||
      (event.target.closest?.('button') && (event.code === 'Space' || event.code === 'Enter'))) return;
  if (event.code in arrows) {
    event.preventDefault();
    turn(arrows[event.code]);
    return;
  }
  const action = keyboardAction(event.code);
  if (!action) return;
  event.preventDefault();
  if (!event.repeat) setHeld(action, event.code, true);
});
window.addEventListener('keyup', event => {
  const action = keyboardAction(event.code);
  if (action && holds.get(keyFor(action))?.has(event.code)) {
    event.preventDefault();
    setHeld(action, event.code, false);
  }
});
window.addEventListener('blur', releaseAll);
window.addEventListener('pagehide', () => {
  disconnectMidi();
  stopVideo();
});
byId('keyboard').addEventListener('click', () => { releaseAll(); dialog.showModal(); });
drawStatus();
if (!window.remoteApp) void connectMpc();
