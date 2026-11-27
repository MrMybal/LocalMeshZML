# Fast Quadric Mesh Simplification

Source: https://github.com/sp4cerat/Fast-Quadric-Mesh-Simplification
Revision: 65df07dc54766e3ee480482f1c881a62767831cc
Original header SHA-256: 24f5feea6f4c580e47e0c887729299f1b528816a0f057d19cb274e975cbb6939
MIT license in LICENSE.md.

Local integration change: an optional cancellation callback in simplify_mesh,
checked every outer iteration and every 4096 triangles. Numerical logic is unchanged.
The header is included by a single translation unit; access to its global arrays
is serialized and its working memory is released after every call.
