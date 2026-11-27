# meshoptimizer 1.3

Upstream: https://github.com/zeux/meshoptimizer
Revision: `9e1f07b159d3cb777f1c67ed31fc11fd117986f4` (tag v1.3).
Source archive SHA-256:
`0a26e578edbe4c392fdc7c41033d50cde2abbf8f598888b1abef6a6333418f49`.
Licence: MIT, original text in LICENSE.md and ../../../LICENCES/meshoptimizer-MIT.txt.

The C++ sources are linked statically. No gltfpack, JavaScript binding or additional
runtime executable is included. Application code uses voxel surface repair and
quadric reduction before rebuilding UVs and baking materials.

Local modification: allocator.cpp/header expose a thread-local cancellation
callback. Simplification passes and remeshing loops check it cooperatively. The
callback defaults to null; allocation RAII releases intermediate arrays if it
throws. The underlying numerical algorithms are unchanged. Callback changes are
limited to allocator.cpp, meshoptimizer.h, simplifier.cpp and remesher.cpp.

Voxel reconstruction can merge gaps or thin features smaller than its grid step.
The application records its use and resolution in geometry_processing and checks
the resulting triangle budget before starting UV generation.
