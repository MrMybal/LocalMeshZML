# Validation — 2026-11-28

This document distinguishes real trained-model execution from deterministic protocol
fixtures. The product remains experimental and is not a full LocalMesh Engine port.

## Native host

Windows x64: Visual Studio 2022, C++20, SDL3 and CyUI; native desktop and console
executables compile. Linux x64: actual Ninja/GCC build and CTest in the existing
Ubuntu VM (glibc 2.39). The French desktop also renders with SDL's software driver.
No Python or PyTorch is embedded, launched or imported by either application.

99 native checks pass on each of Windows and Linux under the enforced background
budgets. Linux CTest completed in the Ubuntu validation VM.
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

Actual Windows and Linux CPU tests each pass all 24 trained-model cases: BiRefNet-HR, DINOv3,
occupancy decoder, three diffusion networks, and all 18 shape/texture VAE phases.
The VAE tests use 513 sparse rows to exercise both full and partial 512-row tiles.
These are small-input integration checks, not full-image quality comparisons.
Every result has finite-value, exact byte-count and CPU placement verification.
Linux records 24 placements with `backend=cpu pjrt=cpu device=cpu:0 shards=1`.
The five actual Linux ELF workers and shared CPU runfiles were built, installed
and tested after relocation. Summary statistics closely match the Windows small
inputs; this is not a full numerical parity comparison against the original engine.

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
The actual model was reopened and visually checked in the native French desktop
on both systems using SDL software rendering and hidden windows. The viewer
preserves aspect ratio and presents its rasterized viewport with SDL's texture
blit, avoiding large-triangle limits in image geometry. Explicit `--capture` also
writes a raw viewport BMP and rendering counters for diagnosing presentation.
This establishes a real checkpoint-to-GLB result with Windows neural origin and
Windows finishing. The finishing replay is recorded explicitly; no second full
sampler run was required. It does not establish numerical or visual parity with
the original engine, or quality for other images and tiers.

ROCm and Vulkan have not been validated end to end. Linux validation covers actual
small-input neural components, the complete fixture protocol and the native viewer.
It does not include full-image sampling and export with trained checkpoints on Linux.
The eight-GiB validation VM cannot meet production's six-GiB working headroom plus
RAM reserve; that admission rule was not bypassed.

## Evidence on the development machine

`data/reports/` contains the Windows and Linux build/test logs, desktop captures,
native model installation and preparation responses. Retained real-generation
validation sessions keep `data/jobs/<jobId>/logs/worker.log` after failures.
The completed real export, finishing report, placement provenance and Khronos
report are under `data/reports/real-finishing-repair-windows/`. Its source decoded
checkpoint is retained under the separate `real-generation-background/data/`
validation root, not the application's ordinary task history.
Linux build/test logs, 24-case CPU report, viewport counters and visually checked
French captures are copied to `data/reports/linux-native-20261128/`.
Run `app/scripts/validate-generation.ps1` with PowerShell 7 to reproduce a retained
native generation. The report records actual placement for every successful stage.

No comparison against the original engine's final mesh or model quality has yet
been performed. Seeded C++ noise is reproducible within the same implementation;
it is not the same random stream as PyTorch.

## Targeted viewport performance correction — 2026-11-28

Only the desktop target was incrementally compiled for this correction, with one
compiler job under the existing 5% CPU background budget. No CTest suite, neural
worker, model preparation/download, or Linux VM was started. The previous engine
and trained-model results above were not rerun.

A hidden 24-frame check used the existing 36,089-triangle / 50,572-vertex samurai
GLB and an isolated application root without a model catalogue. Orbit, wireframe,
unlit and outdoor lighting modes exercised the new renderer. The viewport used
OpenGL on NVIDIA GeForce RTX 3090, 933 x 700, with 23 render/present calls,
71,119 non-background depth pixels, successful presentation and no GPU fallback.
The final screenshot was visually checked for an upright textured mesh and intact UI.

Elapsed UI-thread time submitting the viewport after initial setup: median
0.0645 ms, p95 0.1159 ms; first render 19.098 ms. These are submission timings,
including driver waits, not GPU timer measurements or a display FPS benchmark.
Reports/capture: data/reports/viewer-gpu-20261128.

The root Windows LocalMeshZML.exe was updated (SHA256
9483a563f6aff837b995c9ce2b18492f0efcff9a24db4e47f920ed0e6f3c952b).
Its previous binary is retained under runtime/backups/viewer-cpu-a94744e.
The source uses portable SDL/OpenGL calls; this new GPU path was not run on Linux.
Existing release archives and the Linux binary were not rebuilt for this fix.

## Shared zml_lib host integration — 2026-11-28

The desktop and CLI now link the static zml::host library from zml_lib revision
0ddf6d723fb6b5a610c88095954d4250484029b7. The application's duplicate Euler/CFG,
neighbor-table and subdivision kernels were replaced by C API adapters. The native
checkpoint converter and generic header validation now run in that library;
model-specific validation, recipes and VAE partitioning remain in LocalMeshZML.

Verification for this change was configuration, compilation and linking only
(MSVC Release x64, desktop and CLI), one job at a time under the existing 5% CPU
background cap. No CTest, existing native/model tests, inference, model conversion,
GPU capture or Linux VM was run. No runtime/numerical parity result is claimed for
this consumer integration. Existing validated weights and neural workers were reused.

The root Windows executables were updated, with previous copies retained under
runtime/backups/before-shared-host-f97d7ab. Logs are retained under
data/reports/shared-zml-host-20261128. The GPU viewer correction is preserved.
Linux source/build support was updated, but Linux binaries and release archives
were not rebuilt for this change.

Build scripts now compile without tests by default. Tests are an explicit opt-in:
Windows build-windows.ps1 -RunTests, or LOCALMESH_RUN_TESTS=1 for build-linux.sh.
ZML_HOST_SOURCE_DIR selects the zml_lib checkout; the default is the sibling folder.
