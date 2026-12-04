// SPDX-License-Identifier: AGPL-3.0-only
const { contextBridge, ipcRenderer } = require('electron');
contextBridge.exposeInMainWorld('remoteApp', {
  openNetworkViewer: () => ipcRenderer.invoke('open-network-viewer'),
  cameraAccess: () => ipcRenderer.invoke('camera-access'),
});
