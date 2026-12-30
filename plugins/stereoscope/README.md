# StereoScope

StereoScope is a live stereo analyzer for SamplOS on the Akai MPC Sample. Use it on a track or the master to check stereo spread, left and right balance, and how closely the two channels move together.

![StereoScope artwork showing the live trace, correlation, and stereo meters](screenshots/01-stereoscope.png)

## Install 1.0.0

Requires SamplOS beta .32 on the Akai MPC Sample. Get the [StereoScope installer ZIP](https://github.com/AldanisVigo/SamplOS-Releases/releases/tag/samplos-stereoscope-v1.0.0).

1. Extract the ZIP. Merge its `VST2 Plugins` folder into the root of your microSD card.
2. Verify that `VST2 Plugins/VigoBeatz LLC - VST - StereoScope/plugin.json` is on the card. Keep the bundle together.
3. Safely eject the card and restart SamplOS.

## Open the analyzer

Open a track or master insert rack. Select an empty slot, hold **SHIFT**, and turn the encoder to choose **StereoScope**. Push the encoder to open the editor. Start playback or play the source routed to that insert.

| Control | Use |
| --- | --- |
| Zoom | Change the scale of the scope trace. Turn it up to see quieter signals. |
| Average | Smooth the readings so you can see trends across a passage. |
| Freeze | Hold the display while you inspect a moment. Release it to resume live monitoring. |

The left and right meters help you spot channel imbalance. The mid and side meters show how much of the signal is shared by both channels and how much differs. Correlation near +1 means the channels are moving together. Sustained negative readings are a reason to listen to the mix in mono.

If the trace is blank, release Freeze and check that the insert is active and the selected track or master is receiving audio. See the [SamplOS user manual](https://github.com/AldanisVigo/SamplOS-Releases) for mixer navigation.
