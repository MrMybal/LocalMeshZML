# Native architecture

LocalMeshZML is a separate C++20 application. Its runtime does not start, embed,
import or call Python or PyTorch. The original LocalMesh engine checkout is read
only. The translated algorithms retain Apache-2.0 notices; source revisions and
working-tree hashes are recorded in `app/sources.lock.json`.

```
CyUI + Dear ImGui + SDL3 desktop
              |
LocalMesh native task/job host <--- CyToolsCore C++ Communication <--- CLI / MCP / HTTP
              |
Native image preprocessing, Euler/CFG sampling, sparse subdivision bookkeeping
              |
ZML compiled native probes (Zig, zml_lib, Windows build with zml_win)
              |
Native dual-grid extraction -> QEM simplification -> xatlas -> material bake -> GLB
                           \-> original dual-grid quad OBJ
```

LocalMeshZML links zml_lib's `zml::host` target statically. `src/zml_host.cpp`
adapts Euler/CFG, 27-neighbor tables and sparse subdivisions to the existing
persistent ZML workers. Native `prepare.cpp` retains model architecture checks,
probe schemas, phase partitioning and rotary-cache policy; the shared host library
inspects SafeTensors headers and converts the tensor bytes in 1 MiB chunks.
Strided subdivisions consume VAE output buffers in place, ignoring their eight
trailing shape-guide logits. No second full decoder buffer is required.

Callbacks remain synchronous in the existing job. The adapter catches exceptions
before crossing the C ABI, forwards progress/cancellation and rethrows the original
host error afterwards. Row budgets, the sampler scratch-memory budget, process
ownership, Windows Job Object limits and the RAM watcher remain enforced by the
application. The library creates no process or thread. Existing preparation-v2
installations remain valid; integration does not trigger reconversion.
CyToolsCore's Python scheduler cannot be used in a Python-free process. The native
host implements its documented C++ callback contract and portable schemas. All
frontends share the same in-process queue, ownership and cancellation. The runtime
does not pretend to be the complete CyToolsCore Python runtime: unsupported controls
return explicit errors. See CapabilityCoverage.md.

Each job owns a private `data/jobs/<jobId>` directory. Input photographs are copied
there automatically. Compiled workers exchange little-endian FP32 tensors over
bounded binary pipes or private files. Every stage must publish matching backend,
PJRT platform, device substring and shard count. A missing stage, checkpoint,
placement record or invalid tensor stops generation. There is no neural fallback.

The CyMCPSDK native process adapter owns descendant processes (Windows Job Object /
Unix process group). Cancellation and application close stop workers before task
files are purged. UI sessions persist; AI/CLI sessions are temporary and require an
explicit export before FinishTask. No model installation is treated as task data.

Background execution is the default: at most two logical processors and low OS
priority, inherited by workers. Windows also applies a 5% aggregate CPU hard cap
and a 16 GiB committed-memory limit to the complete process tree, including nested
SDK jobs. Inherited budget jobs are verified instead of nesting CPU quotas again.
Linux uses CPU affinity and nice 15; an external cgroup can impose a tighter quota.
The queue executes one job at a time. CPU priority does not throttle GPU kernels;
development validation uses CPU while the workstation is in use.

Before generation the host requires free-memory headroom. During a job, a native
watcher cancels owned workers if available RAM remains below the reserve for two
checks. The reserve is the smaller of 8 GiB and one quarter of physical memory.
Large tensor staging buffers are released after writing their private input files,
before the neural worker allocates its device buffers.

Generation admission requires six GiB of working headroom in addition to the RAM
reserve. The trusted C++ host can supply a known workload estimate; the unshipped
protocol tests use 128 MiB for their tiny synthetic tensors, so they can run in the
small validation VM. Desktop, CLI and real-model validators keep the six-GiB default.
This estimate is not accepted from job arguments or runtime settings. OS quotas and
the watcher of actual available RAM stay active for fixtures too.

Runtime settings are in `data/settings/zml-runtime.json`, edited through the UI.
Original engine ZML configurations can be imported. The additional
`pipeline_descriptor` points to the original pipeline JSON holding the latent
normalizations and sampler settings. Runtime DLL settings are trusted host settings,
restricted to named PJRT/compiler/device environment keys. They are not job arguments.

Windows and Linux use SDL3 for the window and Dear ImGui rendering. The desktop prefers
the OpenGL renderer so its embedded 3D viewport can retain vertex/index buffers and
material textures on the device, with a depth-buffered render target shared with SDL.
Camera changes submit indexed draws without rasterizing or reading pixels on the CPU.
An explicit capture is the only GPU readback; double-click picking uses a CPU ray query.
The native CPU rasterizer remains available for software/headless drivers. Camera input
is applied before drawing, idle drags do not invalidate the image, and framing reuses
cached bounds without reopening the GLB. Preview lighting is simplified, not photometric.

The CyModelHub MIT client detects and hashes persistent local models in the
background, registers them in place and retries an unavailable shared service.
The Models tab installs pinned provider revisions, joins resumable shared downloads
and verifies SHA-256 before native checkpoint preparation. Credentials stay in memory.
The external GPL service is not linked or bundled. Its executable can be selected
in the Models tab. Shared raw models and prepared models survive task cleanup.

The native SafeTensors preparer validates tensor shapes and source configuration,
converts FP16/BF16/FP8 without a tensor framework, preserves FP8 linear matrices,
widens flow normalization gains to FP32 and partitions the sparse VAEs by stage.
Preparation receipts bind outputs to the original checkpoint hash. They are not
claims of numerical equivalence with the original Python implementation.

Triangle reduction runs before UV generation, matching the original finishing
sequence. Its default target is 50,000; zero keeps all surface triangles. The quad
OBJ preserves the original grid connectivity independently of GLB simplification.
meshoptimizer 1.3 performs quadric reduction with updated vertex positions and
cooperative cancellation. Intersecting or excessively dense grids are first
reconstructed as a solid on a 256-cell voxel grid. This can merge thin features or
small gaps. Coincident opposite triangles left by reduction are cancelled, unused
vertices removed and normals rebuilt. The native host checks the triangle budget
before starting xatlas, and records repair, resolution and counts in
`geometry_processing`. A failed reduction stops the job before expensive UV work.
Job resource estimates allow for large sparse tensors; the native queue does not
reserve system RAM or GPU memory across applications.

The optional runtime setting `retain_decoded_checkpoint` is off by default. During
development it retains sampled latents before VAE and the two decoded sparse fields
in the private job workspace. The unshipped `localmesh_finish_checkpoint` validation
executable can resume VAE/geometry/baking from latents with an explicit runtime
configuration, or repeat only finishing from decoded fields. Checkpoints bind the
input photo hash and record prior placements and the originating OS. A replay on a
different OS is not a claim that sampling ran on that OS. Normal session ownership
and cleanup still apply.

The distributed Windows runtime includes compiled ZML probes, PJRT plugins, IREE
and the embedded ELF linker needed by IREE constant evaluation. Configured library
paths are resolved relative to the configuration file. Linux desktop binaries use
the same C++ host; Linux neural probes must be built for Linux separately.
