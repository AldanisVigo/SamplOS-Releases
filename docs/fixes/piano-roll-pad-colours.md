# Matching pad and note colours in Piano Roll

Piano Roll notes use a different colour for each pad. The picker now uses those colours across the pad tiles, and the MPC's physical pads use the same palette while Piano Roll is open. Filtered-out pads keep their colour at lower brightness. Shown pads brighten briefly when played or held.

The MPC's bank light and pad colours follow the bank displayed in the picker. Closing the picker returns the lights to the active performance bank. The existing pad colours apply in Main, Drum Grid, and the other workspaces.

The ARM64 Piano Roll regression checks rendered tile colours, LED colour and brightness, and bank changes while picking pads. The existing playback light test covers the Main, Drum Grid, and Arranger behaviour. The stripped build passed its audio self-test.
