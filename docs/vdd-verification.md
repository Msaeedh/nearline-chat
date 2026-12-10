# Nearline virtual display: verification-only preflight

Issue #15 keeps VirtualDrivers VDD as the first candidate, not an installed or bundled component. Run `tests/windows_vdd_audit.ps1` on Windows with the x64 Windows SDK, or run the **Verify Nearline display driver candidate** workflow. It downloads only the exact pinned x64 26.12.3 ZIP, checks SHA-256, then uses [Windows SDK SignTool](https://learn.microsoft.com/en-us/windows/win32/seccrypto/signtool) to verify each INF and DLL against its own catalog under both default Authenticode policy (`/pa`) and kernel-mode policy (`/kp`). The JSON report records each result independently, including when one or more fail. The preflight never installs the package, invokes its scripts, or changes Windows security settings.

| Observation | Meaning |
| --- | --- |
| `/pa` passed | That file matched the catalog and passed default Authenticode verification. |
| `/pa` failed | Either membership or default Authenticode verification failed; consult the SignTool output. |
| `/kp` failed | The catalog/member did not pass the stricter kernel-policy check; that alone does not establish whether an indirect **UMDF** display driver can load under stock Windows 11 policy. |
| All checks passed | Catalog verification only. It never certifies installation, display behavior, or release readiness. |

The [earlier run](https://github.com/Msaeedh/nearline-chat/actions/runs/48301952547/job/148296296197) reported that the INF catalog check under `/kp` did not chain to a Microsoft root. It stopped before checking the DLL and did not run `/pa`. Do not substitute `/pa` for install evidence, bypass signature checks, add publishers to machine trust, or distribute the pinned package solely because one policy passes.

## Next verification and fallback

- With explicit approval, use a disposable Windows 11 x64 system with standard security and no other virtual monitor consumer. Check applicable signing and native Windows acceptance before attempting the optional install. Record PnP status and Code Integrity/SetupAPI results; do not lower security settings.
- Verify that a real paired Android phone sees only the newly extended display. Confirm the physical display stays usable through repeated start, stop, disconnect and lock. The current upstream monitor-count change restarts the adapter; it is not per-app ownership. No general integration should modify someone else's virtual monitors.
- If VDD cannot meet those requirements, build a Nearline-owned [IddCx driver from Microsoft's sample](https://github.com/microsoft/Windows-driver-samples/tree/main/video/IndirectDisplay). Scope it to the lifecycle of the Nearline-owned monitor and validate normal signing, installation, and physical-device behavior before shipping. Until then, the current [existing display sharing](extended-display.md) remains the view-only fallback.
