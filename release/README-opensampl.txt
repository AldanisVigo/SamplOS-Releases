SamplOS {version} for Akai MPC Sample
=======================================

Requires MPC Sample firmware 1.3.0.12 or the 1.4.0.8 launch test and a
microSD card. You can keep its existing volume name.

1. Extract the ZIP on your computer.
2. Copy the entire autorun folder to the top level of the card. Verify that
   autorun/autorun.sh, autorun/autorun.json, autorun/autorun.check and
   autorun/sample-base/ are on the card. Keep their names and contents.
3. Eject the card, insert it into the powered-off MPC Sample, then turn it
   on. On 1.3.0.12 the stock app starts briefly before SamplOS.
   On 1.4.0.8 also copy the separate autorun.sh to the card root. In the
   stock app, open SHIFT + Pad 8 > Dev Enhancements (Beta) and enable
   Developer Mode. Accept the stock prompt to run the script. If the app
   does not start, check the card root and autorun folder for the boot log.
   Hardware compatibility on 1.4.0.8 is still being tested.

Updating an existing card
-------------------------
Back up the card. Replace the startup files for your firmware and leave
your project data and expansions in place. On first launch SamplOS renames
a legacy data folder to SamplOS if that name is available. If both folders
exist, keep both. Open projects from their original location in the browser.

Using SampleBoot
----------------
With SampleBoot installed, copy the ZIP's autorun folder and separate
autorun.sh into a folder such as autorun/mods/SamplOS/ on the card.
Leave SampleBoot's startup files at the card root. Select SamplOS in the
SampleBoot menu. Keep SamplOS and Expansions at the card root so projects,
recordings, and expansion samples remain there when changing OS or version.

SamplOS loads from the card into RAM. The launcher keeps its service
and recovery files in RAM too. SamplOS uses the card for project files,
recordings and exports. No persistent internal installation is required.

To boot only the stock app, power the MPC off, remove the card and power
it back on. You can also remove this release's autorun folder and root script
on your computer. Keep saved projects on the card when removing autorun.

USB Network Remote (MPC firmware 1.4)
-------------------------------------
Connect a USB-C data cable and open USB Network Remote in SamplOS Settings.
Select View or Control, then open http://192.168.155.1:8080/ on the connected
computer. Select Full screen to enlarge the native 320 x 240 display without
smoothing. Press Esc to leave fullscreen. Keep only one viewer open.

Optional AI sample generation
-----------------------------
Copy the AI folder from the optional SamplOS AI pack or Full Install to
SamplOS/AI on the card. Keep the runner and Models folder in that folder.
On the MPC, stop playback, select a pad and open Settings > Generate Sample.
Generated WAVs are saved in Generated Samples at the card root.

Current features
----------------
Match Samples opens in the browser with SHIFT + B3. In Arranger, the
Arrange Section editor includes Ripple Insert and Ripple Delete. Manual Chop
saves markers and slice tuning, and CHOP follows the pad in the selected
sequence. Pad playback lights show the current sequence on Main and in the
grid, and all playing sequences in Arranger.

USB MIDI
--------
Open SHIFT + Pad 8 > MIDI. Press B2 or the encoder to expand Clock In,
MIDI Out, MIDI Out Channel, and Live MIDI Out. Use the Arranger Mixer
Routing panel for separate track input channels, monitoring, record arm,
and output destinations. Older builds cannot open projects saved with
custom track MIDI input settings from this release.

Optional sample separation
--------------------------
With the card attached to your computer, run the included helper:
  python3 tools/install_stem_pack.py "/path/to/SampQOL-Stems-Grid64.zip" "/Volumes/YOUR_CARD"
Use the path of the original SampQOL ZIP you already have and your card. This copies the standalone worker, model files and
its library to SamplOS/StemRuntime. Sample Edit > Stems uses those files
locally and saves WAVs under SamplOS/Stems.

To return to the stock app from SamplOS, press SHIFT+Pad8 for Settings,
then B3 (Stock). Confirm with B3 after saving any work.

Version {version}
Source commit {commit}
On the MPC, open SHIFT + Pad 8 > User Manual for the illustrated guide.
Open MANUAL.md for the illustrated offline guide, CHANGELOG.md for release
notes, and licenses/ for license notices.
Illustrated manual: https://github.com/AldanisVigo/SamplOS-Releases#readme
Website manual: https://mpcpluginlab.com/samplos#os-manual
Release notes: https://github.com/AldanisVigo/SamplOS-Releases/releases/latest
