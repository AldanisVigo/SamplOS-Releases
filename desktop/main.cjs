// SPDX-License-Identifier: AGPL-3.0-only
const { app, BrowserWindow, ipcMain, net, protocol, session, systemPreferences } = require('electron');
const { join } = require('node:path');
const { pathToFileURL } = require('node:url');

const origin = 'opensampl://remote';
const networkOrigin = 'http://192.168.155.1:8080';
const networkUrl = networkOrigin + '/';
const networkPartition = 'samplos-usb-viewer';
let networkWindow = null;
let openingNetworkWindow = null;
const files = new Set(['index.html', 'style.css', 'renderer.mjs', 'protocol.mjs']);
protocol.registerSchemesAsPrivileged([
  { scheme: 'opensampl', privileges: { standard: true, secure: true, supportFetchAPI: true } },
]);

function fromRemote(url) {
  try {
    const address = new URL(url);
    return address.protocol === 'opensampl:' && address.host === 'remote';
  } catch {
    return false;
  }
}

async function openNetworkViewer() {
  if (openingNetworkWindow) return openingNetworkWindow;
  if (networkWindow && !networkWindow.isDestroyed()) {
    networkWindow.focus();
    return true;
  }

  const win = new BrowserWindow({
    width: 720, height: 680, minWidth: 365, minHeight: 490, show: false,
    title: 'SamplOS Remote', backgroundColor: '#181215', autoHideMenuBar: true,
    webPreferences: {
      partition: networkPartition, sandbox: true, contextIsolation: true, nodeIntegration: false,
    },
  });
  networkWindow = win;
  win.on('closed', () => { if (networkWindow === win) networkWindow = null; });
  win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
  win.webContents.on('will-navigate', event => event.preventDefault());
  win.webContents.on('will-redirect', event => event.preventDefault());

  let timeout;
  openingNetworkWindow = (async () => {
    try {
      await Promise.race([
        win.loadURL(networkUrl),
        new Promise((_, reject) => {
          timeout = setTimeout(() => reject(new Error('MPC connection timed out')), 3000);
        }),
      ]);
      win.show();
      return true;
    } catch {
      if (!win.isDestroyed()) win.destroy();
      return false;
    } finally {
      clearTimeout(timeout);
      openingNetworkWindow = null;
    }
  })();
  return openingNetworkWindow;
}

function makeWindow() {
  const win = new BrowserWindow({
    width: 1200, height: 830, minWidth: 690, minHeight: 630,
    title: 'SamplOS Remote', backgroundColor: '#11151c', autoHideMenuBar: true,
    webPreferences: { preload: join(__dirname, 'preload.cjs'), sandbox: true, contextIsolation: true },
  });
  win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
  win.webContents.on('will-navigate', event => event.preventDefault());
  win.loadURL(origin + '/index.html');
}

app.whenReady().then(() => {
  protocol.handle('opensampl', request => {
    const file = new URL(request.url).pathname.slice(1);
    if (!fromRemote(request.url) || !files.has(file)) return new Response(null, { status: 404 });
    return net.fetch(pathToFileURL(join(__dirname, file)).href);
  });
  const allowed = permission => permission === 'midi' || permission === 'midiSysex';
  session.defaultSession.setPermissionCheckHandler((contents, permission, requestingOrigin, details) =>
    fromRemote(contents?.getURL()) && fromRemote(requestingOrigin) &&
      (allowed(permission) || (permission === 'media' && details.mediaType !== 'audio')));
  session.defaultSession.setPermissionRequestHandler((contents, permission, reply, details) =>
    reply(fromRemote(contents.getURL()) && fromRemote(details.requestingUrl) &&
      (allowed(permission) || (permission === 'media' &&
        details.mediaTypes?.length === 1 && details.mediaTypes[0] === 'video'))));
  const networkSession = session.fromPartition(networkPartition);
  networkSession.setPermissionCheckHandler(() => false);
  networkSession.setPermissionRequestHandler((_contents, _permission, reply) => reply(false));
  networkSession.webRequest.onBeforeRequest(({ url, method }, callback) => {
    const allowed = method === 'GET' ? url === networkUrl || url === networkOrigin + '/stream'
      : method === 'POST' && url.startsWith(networkOrigin + '/input/');
    callback({ cancel: !allowed });
  });
  ipcMain.handle('open-network-viewer', event =>
    fromRemote(event.senderFrame?.url) ? openNetworkViewer() : false);
  ipcMain.handle('camera-access', async event => {
    if (!fromRemote(event.senderFrame?.url)) return false;
    if (process.platform !== 'darwin') return true;
    const status = systemPreferences.getMediaAccessStatus('camera');
    return status === 'granted' || (status === 'not-determined' &&
      await systemPreferences.askForMediaAccess('camera'));
  });
  makeWindow();
  app.on('activate', () => { if (!BrowserWindow.getAllWindows().length) makeWindow(); });
});
app.on('window-all-closed', () => { if (process.platform !== 'darwin') app.quit(); });
