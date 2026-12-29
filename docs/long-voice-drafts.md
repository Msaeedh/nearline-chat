# Long voice notes

The recorder no longer has a 30-second time cutoff. It requests mono AAC in
M4A at 44.1 kHz and 96 kb/s average bitrate (a quality-oriented compressed
speech setting; actual encoding depends on the platform). WAV remains the
fallback when AAC encoding is not available. Existing voice playback formats
are unchanged.

Recording is bounded by approximately 50 MB of local storage, not time.
A notice explains when that local limit is reached. The existing transport
limits are preserved: Nearby and Rooms accept voice notes up to 5 MiB;
linked-account services accept attachments up to 4 MiB. Longer local drafts
can be previewed, saved with Save as, and attached as regular audio files
subject to each route's file limit. Nearline does not send an oversized draft
silently or change a receiver's supported protocol.

For a real recorder regression, use an isolated virtual input whose
description contains "Nearline Test Monitor", then run
`NearlineQuickSaveTest --long-recording` on Linux. It records for at least 33
seconds, verifies the voice container, exports the original bytes and verifies
playback duration. Do not run this with a real microphone.
