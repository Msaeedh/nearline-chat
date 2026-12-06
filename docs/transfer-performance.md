# Transfer performance: next-update evaluation

The measurements below are Linux TCP loopback experiments, not Wi-Fi or public-relay results.
Each sample transferred a 100,000,000-byte fixture through the real Nearby streamed file path.
The receiver saved a copy, and each copy was checked against the source SHA-256 after timing.
The first transfer per process was discarded; runs were ordered baseline / candidate / candidate / baseline, five measured samples per run.

| Experiment | Baseline median (range), ms | Candidate median (range), ms |
| --- | ---: | ---: |
| Reused 256 KiB work buffers; tighter send waterline | 48 (38–224) | 54.5 (51–249) |
| Reused 256 KiB send and 1 MiB receive buffers; original waterline | 49 (46–149) | 53 (44–114) |

Neither candidate improved the median. No transfer-loop change was shipped based on these results.
Measure actual Windows-to-Android Wi-Fi and HTTPS relay throughput before making a speed claim.
See [mobile verification](mobile-testing.md) for the comparison setup.
