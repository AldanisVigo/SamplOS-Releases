# Persistent expansion search index

## Symptom and cause

Opening MPC Expansions on a large SD card repeatedly walked every pack folder, enumerated its sample files and opened the MPC program files to identify drum kits and keygroups. Keyword matching was already in memory after this scan.

## Change

SamplOS now saves the sorted expansion and program catalog as `SamplOS/Cache/expansion-index.xml` on the SD card. It retains relative paths, kit and keygroup types, artwork and preview references. Reopening the browser validates the modification times and sizes of indexed directories, XPM programs and manifests; an unchanged card reuses the catalog without walking its sample library or reopening the XML programs. Missing, stale, incompatible or damaged indexes fall back to a full asynchronous scan. A fresh scan still returns results when the index cannot be written. Updates use a temporary file and atomic replacement, and card sharing waits for the worker to finish.

From the expansion pack list, press SHIFT+B3 to force a rebuild. This is also useful when a computer copies files while preserving their original timestamps. The same action marks the SD sample catalog for rebuilding on the next regular Sample Browser keyword search.

The regular Sample Browser (SHIFT+B1) also used to walk the entire SD card for every query, including individual WAV samples inside expansion packs. It now streams a versioned binary filename catalog from `SamplOS/Cache/sample-index.bin`, checking nested directory modification times and the root's direct entries before reuse. Candidate XPM types are checked when the query matches their names. Built-in and internal-user folders continue to be scanned live. Hidden folders, previews and autorun retain their existing search filters. The catalog uses bounded storage, atomic updates and an uncached fallback for large, unwritable, damaged or stale indexes. Cancelling a normal scan leaves the existing catalog intact.

## Verification

The ARM64 `build/expansion-index` regression passed. It exercises a cold scan, persisted warm-cache reuse, new and removed programs and packs, changed XPM types and manifests, removed previews, forced refresh, and corrupt-index recovery against a temporary SD card layout. Actual scanning time still depends on card speed and the library's program count.

The ARM64 `build/sample-browser-index` regression also passed. It checks regular keyword searches across multiple queries, sample and keygroup filtering, source roots, warm-cache reuse, nested and top-level file changes, cancellation, forced refresh and corrupt-index recovery.
