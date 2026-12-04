# SamplOS Remote

Connect the MPC using a USB-C data cable. On firmware that offers
**USB Network Remote**, open Settings with **SHIFT + Pad 8** and set
USB Network Remote to **View** or **Control**. In SamplOS Remote, click
**USB Network**. The viewer opens the MPC’s 320 × 240 display over the
USB connection. In Control mode, it also supports mouse, keyboard,
transport and encoder input. Close other viewers of the MPC before
connecting so they do not compete for the video feed.

## USB camera mode

Connect an MPC Sample running OpenSamplOS Beta 20 or newer with a USB-C
data cable. On the MPC, open Settings with **SHIFT + Pad 8**, select
**USB Screen Sharing**, then press **B2** to cycle through Off, View and
Control. The setting starts Off each time OpenSamplOS boots.

For older firmware that offers **USB Screen Sharing**, select **USB Camera** in SamplOS Remote. On macOS, grant camera
access when requested. The app looks for the MPC's USB camera and MIDI
port. In Control mode, use the pads, transport, encoder and knobs beside
the display. Click pads, notes, Arranger cells, insert rows, browser entries
and buttons in supported dialogs. Click or drag the on-screen Main and
mixer faders. Scroll over the display to turn the encoder. Use the control
panel for specialized controls, hardware shortcuts and transport.
The Keyboard Shortcuts button lists the key bindings.

Disconnect the viewer before using SD Card Access. Screen Sharing and
SD Card Access share the MPC's USB connection. Close other apps viewing
the MPC as a camera if the display is busy.

The app opens the MPC display as a UVC camera and sends control messages
through USB MIDI. The camera feed has no audio. All communication stays
on the USB connection.

## Build

From this directory, using Node.js 24:

```sh
npm ci
npm test
npm start
node package.mjs darwin arm64
node package.mjs darwin x64
node package.mjs win32 x64
node package.mjs win32 arm64
```

On macOS, the packaged build includes the camera permission description.
The development Electron bundle may use Electron's own application name
in the permission prompt. Packaged builds require an appropriate signing
identity and platform signing configuration for public distribution.
For source and license terms see the repository root.
