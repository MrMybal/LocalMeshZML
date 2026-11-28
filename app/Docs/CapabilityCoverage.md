# Native capability coverage, 0.1.0

This is a native port in progress, not full feature parity with LocalMesh Engine 1.2.
Protocol tests use deterministic subprocess fixtures; their neural values are not
trained-model inference. All exposed generation fields reach the native implementation.

| Engine capability | Native implementation | Evidence / limit |
|---|---|---|
| One image, draft / standard / high | C++ `generate`; ZML probes for all networks | Actual draft CPU checkpoints through GLB validated on Windows; standard/high quality unvalidated |
| BiRefNet foreground | ZML, existing meaningful alpha respected | Image/protocol tests; native interpolation differs from Pillow |
| DINOv3 conditioning | ZML FP32 tensor protocol | Dimensions / byte count / placement checked |
| Occupancy, shape, texture diffusion | Native seeded noise, Euler, CFG, time shift, CFG rescale | Native tests; RNG differs from PyTorch, no bit-identical seed claim |
| Sparse shape / texture VAE | Native 27-neighbor tables and four subdivision guides | Actual CPU phase tests on both systems; 513 rows exercise full and partial tiles |
| Material export | Native QEM simplification, xatlas, sparse trilinear bake, PNG, GLB | Export reopened in tests; base color / roughness, metalness forced zero |
| Triangle budget | Native meshoptimizer QEM and dense-surface voxel repair before UV; 50,000 default, zero keeps the surface | Closed sphere and intersecting-grid volume/topology checks; repair can merge sub-grid details |
| Quad export | Original dual-grid connectivity, companion OBJ | This is not budgeted quad retopology |
| Per-stage step counts / guidance / atlas size / seed | `generate` schema and advanced form | Applied to native samplers and bake |
| Real-world size | `real_size_mm` in UI/API | Largest dimension in mm, GLB in meters |
| Background cleanup | Binary closing and flood fill | Largest-component filtering remains to port |
| Four-view camera-aware fusion (NAF / DA3) | Not ported | Rejected; no silent single-photo substitution |
| Max cascades and Pixal3D extreme | Not ported | Not offered as native recipes |
| Photo texture projection | Not ported | No fake projection option |
| Normal-map transfer and retopology | Not ported | No claim of equivalence to the original finishing path |
| Quad retopology budgets / floater cleanup / arbitrary mesh finish | Not ported | No ignored public parameters |
| CyTools CLI / MCP stdio / local HTTP | CyToolsCore C++ communication + native callback host | Native dispatch and transport checks |
| Task files, cancellation, private results, explicit exports | Native host | Isolation and lifecycle tests |
| Python Core scheduler / SQLite history / resource ledger | Not used | Native sequential queue; no GPU reservation across applications |
| Model download / conversion wizard | Native installer and SafeTensors preparer | Ten official artifacts resolved and hash-verified; nine stages prepared natively |
| CyModelHub | Native client, startup detection, in-place registration, resumable downloads | Actual shared service exercised; credentials never serialized; GPL service remains external |
| GitHub updates / rollback | Not configured | No application GitHub repository was invented |
| Linux | Native x64 desktop/CLI, five CPU ZML workers and shared relocatable runtime | Ubuntu 24.04: 99 native checks and 24 real-model CPU cases passed; full-image generation remains unvalidated |

Full native parity requires porting the missing features above and running numerical
and full-model image-to-GLB comparisons on each advertised backend and platform.
