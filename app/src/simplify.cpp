// SPDX-License-Identifier: Apache-2.0
#include <climits>
#include <cmath>
#include <functional>
#include <localmesh/native.hpp>
#include <mutex>
#ifdef _MSC_VER
#pragma warning(push, 0)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wdeprecated-copy"
#endif
#include <Simplify.h>
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif

namespace lm {
void simplify_mesh(Mesh &mesh, int target_faces, const cymcp::Cancellation &cancel) {
    if (target_faces < 0 || (target_faces > 0 && target_faces < 4) || target_faces > 2000000)
        throw cymcp::Error("InvalidParameters", "Triangle target must be zero or between 4 and 2000000");
    cancel.check();
    if (!target_faces || mesh.indices.size() / 3 <= std::size_t(target_faces))
        return;
    if (mesh.vertices.size() > INT_MAX || mesh.indices.size() / 3 > INT_MAX)
        throw cymcp::Error("ResourceLimit", "Mesh exceeds the native simplifier index limit");
    // FQMR owns global working arrays. Different embedded callers must serialize access.
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    struct Cleanup {
        ~Cleanup() {
            std::vector<Simplify::Vertex>().swap(Simplify::vertices);
            std::vector<Simplify::Triangle>().swap(Simplify::triangles);
            std::vector<Simplify::Ref>().swap(Simplify::refs);
        }
    } cleanup;
    Simplify::vertices.resize(mesh.vertices.size());
    for (std::size_t i = 0; i < mesh.vertices.size(); i++) {
        auto p = mesh.vertices[i].position;
        Simplify::vertices[i].p = vec3f(p.x, p.y, p.z);
    }
    Simplify::triangles.resize(mesh.indices.size() / 3);
    for (std::size_t i = 0; i < Simplify::triangles.size(); i++) {
        auto &t = Simplify::triangles[i];
        for (int k = 0; k < 3; k++) {
            auto index = mesh.indices[i * 3 + k];
            if (index >= mesh.vertices.size())
                throw cymcp::Error("InvalidMesh", "Triangle index is out of range");
            t.v[k] = int(index);
        }
        t.attr = Simplify::NONE;
    }
    Simplify::simplify_mesh(target_faces, 7, false, [&] { cancel.check(); });
    if (Simplify::triangles.empty())
        throw cymcp::Error("EmptyMesh", "Simplification removed every triangle");
    Mesh output;
    output.vertices.resize(Simplify::vertices.size());
    for (std::size_t i = 0; i < output.vertices.size(); i++) {
        auto p = Simplify::vertices[i].p;
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            throw cymcp::Error("InvalidMesh", "Simplification produced a non-finite position");
        output.vertices[i].position = {float(p.x), float(p.y), float(p.z)};
    }
    for (auto &t : Simplify::triangles) {
        auto &a = output.vertices[t.v[0]], &b = output.vertices[t.v[1]], &c = output.vertices[t.v[2]];
        auto normal = cross(b.position - a.position, c.position - a.position);
        if (dot(normal, normal) < 1e-20f)
            continue;
        for (auto index : t.v) {
            output.indices.push_back(uint32_t(index));
            output.vertices[index].normal = output.vertices[index].normal + normal;
        }
    }
    if (output.indices.empty())
        throw cymcp::Error("EmptyMesh", "Simplification produced only degenerate triangles");
    for (auto &v : output.vertices)
        v.normal = normalized(v.normal);
    mesh = std::move(output);
    cancel.check();
}
} // namespace lm
