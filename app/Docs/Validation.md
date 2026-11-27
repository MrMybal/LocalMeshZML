# Validation — 2026-11-27

This document distinguishes real trained-model execution from deterministic protocol
fixtures. The product remains experimental and is not a full LocalMesh Engine port.

## Native host

Windows x64: Visual Studio 2022, C++20, SDL3 and CyUI; native desktop and console
executables compile. Linux x64: actual Ninja/GCC build and CTest in the existing
Ubuntu VM (glibc 2.39). The French desktop also renders with SDL's software driver.
No Python or PyTorch is embedded, launched or imported by either application.

83 native checks cover real Core C++ dispatch, stdio and HTTP MCP discovery,
isolation between clients, automatic private input copies, export-before-cleanup,
temporary session cleanup, bounded cancellation of a silent owned subprocess,
cross-process queue locking, geometry/UV/PNG/GLB/OBJ round trips, form serialization
including explicit zero guidance, native SafeTensors preparation and an independent
Euler/CFG/time-shift analytic reference. The complete generation protocol is also
tested with deterministic C++ worker fixtures; these fixtures are never shipped.

The FP8 regression checks distinguish rank-two normalization gains (FP32 output)
from rank-two linear weights (exact FP8 storage), including exact decoded values.

## Official checkpoints and actual ZML

The catalogue pins provider revisions, sizes and SHA-256. DINOv3 was found in the
existing model folder and registered without moving it. CyModelHub downloaded the
seven missing draft checkpoints, followed by the two 1024 flow checkpoints and verified their hashes. The application itself
resolved the ten installed references and prepared the nine converted stages
using only its native C++ converter. The raw shared models are never task inputs.

All five Windows ZML probe executables were built against the user's native
`zml_win` fork. BiRefNet-HR and DINOv3 executed with the actual checkpoints on an
NVIDIA GeForce RTX 3090, and reported `backend=cuda pjrt=iree_cuda ... shards=1`.
Initial IREE constant evaluation required the embedded ELF linker; that tool is
now included in the runtime. BiRefNet uses its staged GPU path.

Full generation validation is ongoing. A first real run exposed an FP8 flow
normalization preparation mismatch; the native converter was corrected and a
regression test added. A later real run completed all three diffusion samplers and
reached the fourth shape VAE subdivision, where the initial four-million-cell
budget stopped it. The budget is now configurable in the UI and defaults to eight
million cells. A completed real image-to-GLB result is required before
claiming successful trained-model generation or quality parity.

CPU, ROCm and Vulkan have configuration and strict placement checks, but have not
been validated end to end with these checkpoints. Linux neural inference has not
been validated; the Linux desktop/host results do not imply that it has.

## Evidence on the development machine

`data/reports/` contains the Windows and Linux build/test logs, desktop captures,
native model installation and preparation responses. Retained real-generation
validation sessions keep `data/jobs/<jobId>/logs/worker.log` after failures.
Run `app/scripts/validate-generation.ps1` with PowerShell 7 to reproduce a retained
native generation. The report records actual placement for every successful stage.

No comparison against the original engine's final mesh or model quality has yet
been performed. Seeded C++ noise is reproducible within the same implementation;
it is not the same random stream as PyTorch.
