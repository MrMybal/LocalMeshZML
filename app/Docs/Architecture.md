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
Native dual-grid extraction -> xatlas -> material bake -> textured GLB / quad OBJ
```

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

Runtime settings are in `data/settings/zml-runtime.json`, edited through the UI.
Original engine ZML configurations can be imported. The additional
`pipeline_descriptor` points to the original pipeline JSON holding the latent
normalizations and sampler settings. Runtime DLL settings are trusted host settings,
restricted to named PJRT/compiler/device environment keys. They are not job arguments.

Windows and Linux use SDL3 for the window and Dear ImGui rendering. The embedded 3D
viewer uses a native CPU rasterizer, texture mapping, orbit/pan/zoom and free movement.
Its lighting is a simplified preview, not a photometric validation renderer.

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

The distributed Windows runtime includes compiled ZML probes, PJRT plugins, IREE
and the embedded ELF linker needed by IREE constant evaluation. Configured library
paths are resolved relative to the configuration file. Linux desktop binaries use
the same C++ host; Linux neural probes must be built for Linux separately.
