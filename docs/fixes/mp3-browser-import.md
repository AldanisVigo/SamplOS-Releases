# MP3 sample browser and import

## Symptom

MP3 files on the SD card were absent from the sample browser and keyword search, and could not be assigned to pads or added to the Arranger.

## Cause and change

The browser and cached filename catalog accepted WAV and XPM files, and sample loading only decoded RIFF/WAV. The browser, search, index and sample matching now recognize `.mp3` case-insensitively. The index format version is incremented so older catalogs are rebuilt once. The existing statically linked LAME library supplies the MP3 decoder, with bounded previews, ID3v2 tag skipping, mono and stereo support, and a five-minute full-file limit. Pads retain their original MP3 source path for project save and reopen. Arranger imports decode to a uniquely named WAV under `SamplOS/Imported Audio` so the existing streaming playback and project media collection paths can be used.

## Verification

The sample browser index regression creates and encodes a real stereo MP3, checks cold and warm keyword searches, preview and pad decoding, Arranger import, project save and reopen, and rejection of an unreadable MP3. Physical MPC audition is a follow-up.
