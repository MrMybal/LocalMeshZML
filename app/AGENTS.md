# LocalMeshZML native application

The user explicitly requires **no Python and no PyTorch at runtime**. This takes
precedence over the Python desktop scaffold instructions. The application is C++20,
CyUI and SDL3. CyToolsCore's MIT C++ communication library owns CLI/HTTP/MCP.
The product's native host implements the job callback contract documented by Core;
there is no Python runtime fallback. Do not change the upstream engine repository.

Read Docs/Architecture.md, Docs/CapabilityCoverage.md and Docs/Validation.md.
Run CMake builds and CTest. Validate real ZML placement for every subprocess.
Protocol fixtures are not numerical or model quality validation. Do not describe
unported engine features or untested operating systems as supported.

Preserve native process ownership through cancellation, authenticated task isolation,
private automatic image snapshots and export-before-cleanup semantics. Keep generated
files under their job directory. Model installations are persistent references.
Use CyUI palette roles, dp sizing, translated labels with stable ImGui IDs, English
by default and selectable French. Never translate paths or schema values.
