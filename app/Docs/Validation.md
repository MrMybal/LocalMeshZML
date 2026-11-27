# Validation — 2026-11-28

This document distinguishes real trained-model execution from deterministic protocol
fixtures. The product remains experimental and is not a full LocalMesh Engine port.

## Native host

Windows x64: Visual Studio 2022, C++20, SDL3 and CyUI; native desktop and console
executables compile. Linux x64: actual Ninja/GCC build and CTest in the existing
Ubuntu VM (glibc 2.39). The French desktop also renders with SDL's software driver.
No Python or PyTorch is embedded, launched or imported by either application.

99 native checks pass on Windows under the enforced background budget. The previous
Linux desktop build passed 89 checks; the updated Linux build is in progress.
Checks cover real Core C++ dispatch, stdio and HTTP MCP discovery,
isolation between clients, automatic private input copies, export-before-cleanup,
temporary session cleanup, bounded cancellation of a silent owned subprocess,
cross-process queue locking, geometry/UV/PNG/GLB/OBJ round trips, removal of unused interior vertices and consistent outward component orientation, form serialization
including explicit zero guidance, native SafeTensors preparation and an independent
Euler/CFG/time-shift analytic reference, including pure unconditional zero guidance. The complete generation protocol is also
tested with deterministic C++ worker fixtures; fixture executables are never included in releases.

The simplification regression reduces a subdivided closed sphere to 256 triangles
and checks its closed topology, outward orientation and retained volume.
An intersecting interior dual-grid regression also checks the triangle budget,
closed exterior volume and removal of coincident opposite triangles.
Additional checks verify inherited OS resource limits, the TRELLIS.2 roughness
channel and native replay of a private sampled-latent checkpoint through VAE,
geometry, UV and material export. Replay tests use deterministic protocol fixtures.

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

Actual Windows CPU tests now pass all 24 trained-model cases: BiRefNet-HR, DINOv3,
occupancy decoder, three diffusion networks, and all 18 shape/texture VAE phases.
The VAE tests use 513 sparse rows to exercise both full and partial 512-row tiles.
These are small-input integration checks, not full-image quality comparisons.
Every result has finite-value, exact byte-count and CPU placement verification.

The actual draft CPU validation used the original samurai/front.png, seed 42,
eight steps per sampler and a 2048 texture atlas. All neural stages completed,
with 61 verified CPU placement records and 4,427,324 decoded rows for each sparse
field. The native FP8 preparation fixes rank-two normalization gains without
widening linear weights. Private sampled and decoded checkpoints permit replay
without repeating inference.

The first dense surface defeated ordinary edge collapse. Its saved decoded
fields were replayed through the corrected production finishing primitives:
15,114,094 source triangles, voxel reconstruction at 256, QEM, duplicate-face
cleanup, xatlas and sparse material baking. The result has 36,089 triangles,
50,572 UV vertices and embedded 2048 base-color and metallic/roughness PNGs.
The official Khronos glTF validator reports zero errors and zero warnings.
The actual model was reopened in the native French desktop using SDL software
rendering and a hidden window. The viewer now preserves aspect ratio and tiles
its image quad to avoid SDL's software triangle-area integer overflow.
This establishes a real checkpoint-to-GLB result with Windows neural origin and
Windows finishing. The finishing replay is recorded explicitly; no second full
sampler run was required. It does not establish numerical or visual parity with
the original engine, or quality for other images and tiers.

ROCm and Vulkan have not been validated end to end. Linux neural inference has not
been validated; the Linux desktop/host results do not imply that it has.

## Evidence on the development machine

`data/reports/` contains the Windows and Linux build/test logs, desktop captures,
native model installation and preparation responses. Retained real-generation
validation sessions keep `data/jobs/<jobId>/logs/worker.log` after failures.
The completed real export, finishing report, placement provenance and Khronos
report are under `data/reports/real-finishing-repair-windows/`. Its source decoded
checkpoint is retained under the separate `real-generation-background/data/`
validation root, not the application's ordinary task history.
Run `app/scripts/validate-generation.ps1` with PowerShell 7 to reproduce a retained
native generation. The report records actual placement for every successful stage.

No comparison against the original engine's final mesh or model quality has yet
been performed. Seeded C++ noise is reproducible within the same implementation;
it is not the same random stream as PyTorch.
