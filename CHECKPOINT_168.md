# Checkpoint 168 — Multi-source streaming lane routing

- A loader/control thread can assign distinct WAV descriptors to each of the 32 streaming lanes **before** the worker starts.
- The worker reads each lane from its own source; independent voice buffers and leases remain intact.
- A host test covers distinct source files, identical frame positions, and rejection of reconfiguration while running.
- **Not yet wired to the live legacy mixer.** This checkpoint does not claim live streaming or 32-voice hardware performance.
- Source switching while running is deliberately forbidden; dynamic voice allocation and lifecycle synchronization must be added before live mixer integration.
