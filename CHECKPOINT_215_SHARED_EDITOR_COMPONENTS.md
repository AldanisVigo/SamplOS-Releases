# Checkpoint 215: Shared insert editor components

Both Pad Mixer and Arranger Mixer now call the **same** renderer for the generic three-knob parameter bank. The implementation is extracted directly from the existing Pad Mixer UI, preserving its exact geometry, arcs, knob highlights, text positions and typography. Each mixer supplies its own values, labels and display formatting through callbacks.

The EQ6 renderer, Compressor renderer and editor background/frame were already shared and remain so. The Arranger EQ6 neutral defaults introduced in 214 are retained. No DSP routing or hardware controls were changed.

Scope: UI component consolidation. This is not an ARM64 compile or hardware display verification.
