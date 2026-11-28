# Building LocalMeshZML

The source checkouts and revisions used are recorded in `app/sources.lock.json`.
The original engine contains pre-existing uncommitted ZML work; hashes identify the
working-tree files translated. The original checkout is not modified by this project.

Relevant pre-existing dependency edits are supplied in `app/dependency-patches`;
apply them to isolated clean pinned dependency checkouts when reproducing the build.

## Windows desktop and native host

Use Visual Studio 2022 C++, CMake >= 3.24, CyUI, CyToolsCore, CyMCPSDK, SDL3 and
libcurl development files. By default the three Cy repositories are sibling folders.

```powershell
pwsh -File app/scripts/build-windows.ps1 -SDLSource D:/path/to/SDL -CurlDirectory D:/path/to/curl/lib/cmake/CURL
```

The script configures CMake, builds GUI/console/tests, runs CTest and copies the
four required native desktop files to the project root. Run `LocalMeshZML.exe`.
`LocalMeshZML-cli.exe --cli describe` prints the public operation catalogue.
Compilation is sequential and uses `Invoke-Limited.ps1`: two logical processors,
low priority, a 5% aggregate CPU quota and a 16 GiB process-tree commitment budget.
`LocalMeshZML-cli.exe --background-status` reports the native limits. The optional
`--background-run EXECUTABLE ARGS...` launcher applies them to noninteractive tools.

## ZML probes

The existing `zml_lib` and `zml_win` checkouts provide these real model graphs:

```text
//libraries/birefnet:birefnet_probe
//libraries/dinov3:dinov3_condition
//libraries/trellis:trellis_structure
//libraries/trellis2:trellis2_flow
//libraries/trellis2_vae:trellis2_vae_probe
```

Use the pinned toolchain and Windows build procedure from `zml_lib/README.md` and
`zml_win/docs/windows-x64.md`. The development build helper uses Python; the compiled
application, weight preparation and all model execution do not. Install the five
executables in `runtime/zml/bin`, native PJRT plugins/IREE in `runtime/zml/pjrt`, and
an LLVM `ld.lld.exe` for IREE's embedded ELF constant-evaluation linker. Configure
their paths in the ZML runtime tab. The local installation has this runtime built.
After building ZML, run `pwsh -File app/scripts/install-zml-runtime.ps1` to copy
the native artifacts from the sibling checkouts and write a SHA-256 manifest.
Use IREE compiler options matching the actual GPU (the tested RTX 3090 uses sm_86).

## Linux desktop and native host

Install a C++20 compiler, CMake, Ninja or Make, libcurl development files and SDL3
development files (or SDL3 sources plus the Linux window-system development files).
Then set `CYUI_SOURCE_DIR`, `CYTOOLS_SOURCE_DIR`, `CYMCPSDK_SOURCE_DIR` and optionally
`SDL_SOURCE_DIR`, and run:

```sh
sh app/scripts/build-linux.sh
./LocalMeshZML.sh
```

This build was actually exercised in Ubuntu x64. Native Windows ZML executables and
DLLs cannot be used on Linux. Build the same five Bazel targets on Linux against a
Linux-compatible ZML checkout using that project's pinned Bazel/Zig toolchains;
install them with `sh app/scripts/install-zml-runtime.sh /path/to/zml_lib`.
The installer copies the five ELF workers and one shared CPU sandbox, with
relative per-worker runfiles links. The full Linux archive includes that CPU
runtime; it has been exercised with actual checkpoints after relocation.
The tested system is Ubuntu 24.04 x64, glibc 2.39; other distributions may require
their system libraries or a native rebuild. Windows DLLs are not Linux backends.
The Linux host and workers inherit a maximum of two CPU affinities and nice 15.
Development builds can use a tighter cgroup quota; the current validation build
uses CPUQuota=50%, MemoryMax=6G, MemorySwapMax=4G, Nice=19 and idle disk priority.

## Models and releases

Install the external CyModelHub service separately. The Models tab allows selecting
its executable, rescan, provider licence acknowledgement, download and native
preparation. DINOv3 requires approved provider access or an existing verified model.
A read token can be entered in memory; it is never saved in a configuration.

`package-windows.ps1` includes native application binaries, ZML runtime and licence
notices. It excludes checkpoints, task data, credentials, machine settings, tests
and build caches. `-WithoutZmlRuntime` explicitly builds a desktop-only archive.
Windows packaging inherits the same low resource budget as compilation, and writes
a SHA-256 sidecar next to the archive.
Linux packaging uses at most two CPU affinities and nice 15, preserves tighter
inherited limits, and writes a checksum with a relocatable archive filename.
Build and package scripts regenerate `app/CyTool.json` with the native CLI so its
launch commands match the operating system instead of carrying Windows `.exe`
names into Linux packages.

The GUI and a direct local CLI/MCP host share one data directory and an exclusive
queue lock. When the GUI is open, enable its local service in Options and connect
CLI clients using `--connect http://127.0.0.1:PORT`; MCP clients use its `/mcp` URL.
Direct stdio MCP starts its own host and requires the GUI host to be closed.
