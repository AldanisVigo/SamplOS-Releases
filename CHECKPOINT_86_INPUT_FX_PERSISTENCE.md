# Checkpoint 86 — Input FX project persistence and mix control

- .osampl project format v22 stores independent input gain/pan/mute, master gain, and four input FX slots (type, amount, mix, bypass).
- Loader validates all new input parameters before committing project state. Older projects use default input FX values.
- Input monitoring is deliberately disabled on every project load to prevent unexpected acoustic feedback, regardless of saved monitor flag.
- K4 adjusts the selected Input FX slot wet/dry mix on the Arranger Mixer input channel. The status display shows the mix percentage.
- Input FX still processes monitoring only; wet WAV recording and hardware verification are not implemented. Do not install as a finished Input FX release.
