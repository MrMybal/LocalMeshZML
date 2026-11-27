// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <localmesh/native.hpp>
#include <meshoptimizer.h>

namespace lm {
namespace {
struct CancelScope {
    explicit CancelScope(const cymcp::Cancellation &cancel) {
        meshopt_setCancellationCallback(
            [](void *context) { static_cast<const cymcp::Cancellation *>(context)->check(); },
            const_cast<cymcp::Cancellation *>(&cancel));
    }
    ~CancelScope() {
        meshopt_setCancellationCallback(nullptr, nullptr);
    }
};
void compact_surface(Mesh &mesh, Json &report, const cymcp::Cancellation &cancel) {
    struct Face {
        uint32_t a, b, c;
        int winding;
        bool operator<(const Face &other) const {
            return std::tie(a, b, c) < std::tie(other.a, other.b, other.c);
        }
    };
    std::vector<Face> faces;
    faces.reserve(mesh.indices.size() / 3);
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        int winding = 1;
        if (a > b) {
            std::swap(a, b);
            winding = -winding;
        }
        if (b > c) {
            std::swap(b, c);
            winding = -winding;
        }
        if (a > b) {
            std::swap(a, b);
            winding = -winding;
        }
        faces.push_back({a, b, c, winding});
    }
    std::sort(faces.begin(), faces.end());
    cancel.check();
    const auto original_faces = faces.size();
    mesh.indices.clear();
    for (std::size_t begin = 0; begin < faces.size();) {
        std::size_t end = begin;
        int balance = 0;
        while (end < faces.size() && !(faces[begin] < faces[end]))
            balance += faces[end++].winding;
        // Edge collapse can leave coincident opposite triangles: a zero-volume
        // fin. Cancel those pairs and keep a single copy of repeated windings.
        if (balance) {
            const auto &face = faces[begin];
            mesh.indices.insert(mesh.indices.end(),
                                {face.a, balance > 0 ? face.b : face.c, balance > 0 ? face.c : face.b});
        }
        begin = end;
    }
    report["duplicate_faces_removed"] = original_faces - mesh.indices.size() / 3;
    std::vector<uint32_t> remap(mesh.vertices.size(), UINT32_MAX), indices;
    std::vector<Vertex> vertices;
    indices.reserve(mesh.indices.size());
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        const auto normal = cross(mesh.vertices[b].position - mesh.vertices[a].position,
                                  mesh.vertices[c].position - mesh.vertices[a].position);
        if (dot(normal, normal) < 1e-20f)
            continue;
        for (auto index : {a, b, c}) {
            auto &mapped = remap[index];
            if (mapped == UINT32_MAX) {
                mapped = uint32_t(vertices.size());
                vertices.push_back({mesh.vertices[index].position, {}, {}});
            }
            vertices[mapped].normal = vertices[mapped].normal + normal;
            indices.push_back(mapped);
        }
    }
    if (indices.empty())
        throw cymcp::Error("EmptyMesh", "Surface reduction produced no nondegenerate triangles");
    for (auto &vertex : vertices)
        vertex.normal = normalized(vertex.normal);
    mesh.vertices = std::move(vertices);
    mesh.indices = std::move(indices);
    mesh.quads.clear();
}
void repair_surface(Mesh &mesh, Json &report, const cymcp::Cancellation &cancel) {
    constexpr int resolution = 256;
    cancel.check();
    const auto count =
        meshopt_remesh(nullptr, 0, mesh.indices.data(), mesh.indices.size(), &mesh.vertices[0].position.x,
                       mesh.vertices.size(), sizeof(Vertex), resolution, meshopt_RemeshSolve);
    if (!count || count > 8000000)
        throw cymcp::Error("ResourceLimit", "Repaired surface exceeds the native triangle budget");
    Floats positions(count * 9);
    const auto triangles = meshopt_remesh(positions.data(), count, mesh.indices.data(), mesh.indices.size(),
                                          &mesh.vertices[0].position.x, mesh.vertices.size(), sizeof(Vertex),
                                          resolution, meshopt_RemeshSolve);
    if (!triangles || triangles > count)
        throw cymcp::Error("InvalidMesh", "Surface reconstruction exceeded its counted allocation");
    positions.resize(triangles * 9);
    std::vector<uint32_t> remap(triangles * 3);
    const auto unique = meshopt_generateVertexRemap(remap.data(), nullptr, remap.size(), positions.data(),
                                                    remap.size(), sizeof(float) * 3);
    Mesh repaired;
    repaired.vertices.resize(unique);
    for (std::size_t i = 0; i < remap.size(); i++) {
        if ((i & 16383) == 0)
            cancel.check();
        repaired.vertices[remap[i]].position = {positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]};
    }
    repaired.indices = std::move(remap);
    mesh = std::move(repaired);
    report["method"] = "voxel_repair_qem";
    report["remesh_resolution"] = resolution;
    report["faces_after_repair"] = triangles;
}
} // namespace
void simplify_mesh(Mesh &mesh, int target_faces, const cymcp::Cancellation &cancel,
                   const Progress &progress) {
    if (target_faces < 0 || (target_faces > 0 && target_faces < 4) || target_faces > 2000000)
        throw cymcp::Error("InvalidParameters", "Triangle target must be zero or between 4 and 2000000");
    cancel.check();
    const auto source_faces = mesh.indices.size() / 3;
    Json report = {{"method", "unchanged"}, {"faces_in", source_faces}, {"requested_faces", target_faces}};
    const auto nonmanifold_edges = mesh.processing.value("nonmanifold_edges", std::size_t(0));
    report["nonmanifold_edges"] = nonmanifold_edges;
    if (!target_faces || source_faces <= std::size_t(target_faces)) {
        report["faces_out"] = source_faces;
        report["budget_hit"] = !target_faces || source_faces <= std::size_t(target_faces);
        mesh.processing = std::move(report);
        return;
    }
    if (mesh.vertices.empty() || mesh.indices.size() % 3)
        throw cymcp::Error("InvalidMesh", "Expected a nonempty indexed triangle surface");
    for (std::size_t i = 0; i < mesh.vertices.size(); i++) {
        auto p = mesh.vertices[i].position;
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            throw cymcp::Error("InvalidMesh", "Surface position is not finite");
    }
    for (auto index : mesh.indices)
        if (index >= mesh.vertices.size())
            throw cymcp::Error("InvalidMesh", "Triangle index is out of bounds");
    CancelScope cancellation(cancel);
    mesh.quads.clear(); // The separately retained original quad export is not reduced.
    bool repaired = false;
    auto repair = [&] {
        if (progress)
            progress(86, "Repairing dense surface");
        repair_surface(mesh, report, cancel);
        repaired = true;
    };
    // Dense intersecting dual grids can lock ordinary edge collapse at millions
    // of faces. Reconstruct their solid surface before spending time on UVs.
    if (nonmanifold_edges || source_faces > std::max<std::size_t>(1000000, std::size_t(target_faces) * 32))
        repair();
    auto reduce = [&] {
        if (progress)
            progress(87, "Reducing surface triangles");
        float error = 0;
        auto count = meshopt_simplifyWithUpdate(
            mesh.indices.data(), mesh.indices.size(), &mesh.vertices[0].position.x, mesh.vertices.size(),
            sizeof(Vertex), nullptr, 0, nullptr, 0, nullptr, std::size_t(target_faces) * 3, FLT_MAX,
            meshopt_SimplifyPreserveFolds, &error);
        mesh.indices.resize(count);
        cancel.check();
        report["relative_error"] = std::isfinite(error) ? Json(error) : Json(nullptr);
    };
    report["method"] = "qem";
    if (repaired)
        report["method"] = "voxel_repair_qem";
    reduce();
    if (mesh.indices.size() / 3 > std::size_t(target_faces) + 2 && !repaired) {
        repair();
        reduce();
    }
    if (mesh.indices.size() / 3 > std::size_t(target_faces) + 2)
        throw cymcp::Error(
            "TriangleBudgetNotReached",
            "Surface reduction did not reach the requested budget; UV generation was not started");
    for (const auto &vertex : mesh.vertices)
        if (!std::isfinite(vertex.position.x) || !std::isfinite(vertex.position.y) ||
            !std::isfinite(vertex.position.z))
            throw cymcp::Error("InvalidMesh", "Surface reduction produced a nonfinite position");
    compact_surface(mesh, report, cancel);
    report["faces_out"] = mesh.indices.size() / 3;
    report["budget_hit"] = mesh.indices.size() / 3 <= std::size_t(target_faces) + 2;
    mesh.processing = std::move(report);
    cancel.check();
}
} // namespace lm
