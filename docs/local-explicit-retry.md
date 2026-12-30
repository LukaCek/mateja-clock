# Explicit close photo retry (1.1.43)
Browser confirmed close and physical close run the same bounded foreground batch.
Natural expiry keeps conservative scheduling. Up to five worker starts per
pending image per explicit close, constrained by the existing ten-minute
foreground deadline, 150-second per-job bound, memory and alarm admission.
A definite hard failure advances to another eligible image; success is never
reported for unconfirmed images. The durable run latch still fails closed.

All POSTs require verified local SHA-256/SHA-1 bytes, authenticated unique
album UUID and fresh exact checksum acceptance; known remote asset IDs never
cause another upload. A blocked exhausted budget has a new backwards-compatible
reason in the old reserved byte, and only renews once per explicit round just
before POST intent is persisted. Hard and unknown legacy blocks are not renewed.
Legacy metadata with an existing matching album binding may be marked confirmed
only after authenticated checksum duplicate plus exact complete album membership
read; it never uploads or associates. Ambiguous legacy records remain marked
"Potreben je pregled" in local gallery and settings count. Corrupt deletion
journal records halt remote upload rather than resurrect an unknown deletion.
Files, alarm selection, SD metadata layout and manual safety latch are preserved.

Tests are synthetic, use mock TLS and disposable fake SD; no actual album
requests or user data changes are required.
