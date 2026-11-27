// SPDX-License-Identifier: Apache-2.0
// Native translation of localmesh_engine/portable_mesh.py (Apache-2.0).
#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstring>
#include <limits>
#include <localmesh/native.hpp>
#include <queue>
#include <stb_image.h>
#include <xatlas.h>

namespace lm {
namespace {
void orient_quads(Mesh &mesh) {
    struct Owner {
        uint32_t face;
        bool forward;
        uint8_t incidence = 1;
    };
    std::size_t nonmanifold_edges = 0;
    std::unordered_map<uint64_t, Owner> edges;
    edges.reserve(mesh.quads.size() * 2);
    std::vector<std::vector<std::pair<uint32_t, bool>>> adjacent(mesh.quads.size());
    for (uint32_t face = 0; face < mesh.quads.size(); face++)
        for (int side = 0; side < 4; side++) {
            auto a = mesh.quads[face][side], b = mesh.quads[face][(side + 1) % 4];
            auto key = uint64_t(std::min(a, b)) << 32 | std::max(a, b);
            auto [found, inserted] = edges.emplace(key, Owner{face, a < b});
            if (!inserted) {
                if (++found->second.incidence == 3)
                    nonmanifold_edges++;
                bool same = found->second.forward == (a < b);
                adjacent[face].emplace_back(found->second.face, same);
                adjacent[found->second.face].emplace_back(face, same);
            }
        }
    mesh.processing["nonmanifold_edges"] = nonmanifold_edges;
    std::vector<int8_t> flip(mesh.quads.size(), -1);
    for (uint32_t start = 0; start < mesh.quads.size(); start++) {
        if (flip[start] >= 0)
            continue;
        std::vector<uint32_t> component{start};
        flip[start] = 0;
        for (std::size_t next = 0; next < component.size(); next++) {
            auto face = component[next];
            for (auto [neighbor, same] : adjacent[face])
                if (flip[neighbor] < 0) {
                    flip[neighbor] = flip[face] ^ int8_t(same);
                    component.push_back(neighbor);
                }
        }
        double volume = 0;
        for (auto face : component) {
            auto &q = mesh.quads[face];
            if (flip[face])
                std::swap(q[1], q[3]);
            const auto &a = mesh.vertices[q[0]].position;
            const auto &b = mesh.vertices[q[1]].position;
            const auto &c = mesh.vertices[q[2]].position;
            const auto &d = mesh.vertices[q[3]].position;
            volume += double(dot(a, cross(b, c))) + double(dot(a, cross(c, d)));
        }
        if (volume < 0)
            for (auto face : component)
                std::swap(mesh.quads[face][1], mesh.quads[face][3]);
    }
}
} // namespace
Mesh extract_mesh(const Sparse &s, int resolution) {
    if (s.width != 7 || s.coords.empty() || s.values.size() != s.coords.size() * 7)
        throw cymcp::Error("InvalidGrid", "Expected seven-channel decoded shape");
    std::unordered_map<Coord, uint32_t, CoordHash> lookup;
    lookup.reserve(s.coords.size());
    Mesh mesh;
    mesh.vertices.resize(s.coords.size());
    Floats weights(s.coords.size());
    for (std::size_t i = 0; i < s.coords.size(); i++) {
        if (!lookup.emplace(s.coords[i], uint32_t(i)).second)
            throw cymcp::Error("InvalidGrid", "Duplicate dual grid cell");
        for (int a = 0; a < 3; a++)
            if (s.coords[i][a] < 0 || s.coords[i][a] >= resolution)
                throw cymcp::Error("InvalidGrid", "Dual grid coordinate is out of bounds");
        auto f = s.values.data() + i * 7;
        Vec3 p;
        float *v = &p.x;
        for (int a = 0; a < 3; a++)
            v[a] = (s.coords[i][a] + 2 / (1 + std::exp(-f[a])) - .5f) / resolution - .5f;
        mesh.vertices[i].position = p;
        weights[i] = std::max(f[6], 0.f) + std::log1p(std::exp(-std::abs(f[6])));
    }
    for (std::size_t i = 0; i < s.coords.size(); i++)
        for (int a = 0; a < 3; a++)
            if (s.values[i * 7 + 3 + a] > 0) {
                int side = (a + 2) % 3, up = (a + 1) % 3;
                Coord c = s.coords[i];
                std::array<Coord, 4> corners = {c, c, c, c};
                corners[1][side]++;
                corners[2][side]++;
                corners[2][up]++;
                corners[3][up]++;
                std::array<uint32_t, 4> q{};
                bool valid = true;
                for (int k = 0; k < 4; k++) {
                    auto it = lookup.find(corners[k]);
                    if (it == lookup.end()) {
                        valid = false;
                        break;
                    }
                    q[k] = it->second;
                }
                if (!valid)
                    continue;
                mesh.quads.push_back(q);
            }
    if (mesh.quads.empty())
        throw cymcp::Error("EmptyMesh", "Decoded dual grid produced no complete faces");
    orient_quads(mesh);
    for (auto &q : mesh.quads) {
        bool split = weights[q[0]] * weights[q[2]] > weights[q[1]] * weights[q[3]];
        std::array<int, 6> order =
            split ? std::array<int, 6>{0, 1, 2, 0, 2, 3} : std::array<int, 6>{0, 1, 3, 3, 1, 2};
        for (auto k : order)
            mesh.indices.push_back(q[k]);
    }
    // Interior sparse cells have no surface faces. Drop them before UV and OBJ export.
    std::vector<uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
    std::vector<Vertex> surface;
    surface.reserve(std::min(mesh.vertices.size(), mesh.indices.size()));
    for (auto &index : mesh.indices) {
        auto &mapped = remap[index];
        if (mapped == UINT32_MAX) {
            mapped = uint32_t(surface.size());
            surface.push_back(mesh.vertices[index]);
        }
        index = mapped;
    }
    for (auto &quad : mesh.quads)
        for (auto &index : quad)
            index = remap[index];
    mesh.vertices = std::move(surface);
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        auto &a = mesh.vertices[mesh.indices[i]];
        auto &b = mesh.vertices[mesh.indices[i + 1]];
        auto &c = mesh.vertices[mesh.indices[i + 2]];
        auto n = cross(b.position - a.position, c.position - a.position);
        a.normal = a.normal + n;
        b.normal = b.normal + n;
        c.normal = c.normal + n;
    }
    for (auto &v : mesh.vertices)
        v.normal = normalized(v.normal);
    return mesh;
}
namespace {
std::array<float, 6> material_at(const Sparse &s,
                                 const std::unordered_map<Coord, std::size_t, CoordHash> &lookup, Vec3 p,
                                 int resolution) {
    float pos[3] = {(p.x + .5f) * resolution, (p.y + .5f) * resolution, (p.z + .5f) * resolution};
    Coord base;
    float f[3];
    for (int a = 0; a < 3; a++) {
        base[a] = int(std::floor(pos[a]));
        f[a] = pos[a] - base[a];
    }
    std::array<float, 6> value{};
    float coverage = 0;
    for (int x = 0; x < 2; x++)
        for (int y = 0; y < 2; y++)
            for (int z = 0; z < 2; z++) {
                auto it = lookup.find({base[0] + x, base[1] + y, base[2] + z});
                if (it == lookup.end())
                    continue;
                float w = (x ? f[0] : 1 - f[0]) * (y ? f[1] : 1 - f[1]) * (z ? f[2] : 1 - f[2]);
                coverage += w;
                for (int c = 0; c < 6; c++)
                    value[c] += std::clamp(s.values[it->second * 6 + c] * .5f + .5f, 0.f, 1.f) * w;
            }
    if (coverage > 1e-8f)
        for (auto &v : value)
            v /= coverage;
    else
        value = {.5f, .5f, .5f, 1.f, 1.f, 0.f};
    return value;
}
float edge(float ax, float ay, float bx, float by, float px, float py) {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}
} // namespace
void bake_material(Mesh &mesh, const Sparse &materials, int resolution, int size,
                   const cymcp::Cancellation &cancel, const Progress &progress) {
    cancel.check();
    if (materials.width != 6)
        throw cymcp::Error("InvalidTexture", "Expected six material channels");
    std::unique_ptr<xatlas::Atlas, decltype(&xatlas::Destroy)> atlas(xatlas::Create(), xatlas::Destroy);
    struct AtlasProgress {
        const cymcp::Cancellation &cancel;
        const Progress &progress;
    } status{cancel, progress};
    xatlas::SetProgressCallback(
        atlas.get(),
        [](xatlas::ProgressCategory category, int percent, void *p) {
            auto &s = *static_cast<AtlasProgress *>(p);
            if (s.cancel.cancelled())
                return false;
            if (s.progress) {
                bool packing = category == xatlas::ProgressCategory::PackCharts;
                bool output = category == xatlas::ProgressCategory::BuildOutputMeshes;
                bool adding = category == xatlas::ProgressCategory::AddMesh;
                s.progress(adding   ? 88.f
                           : output ? 94.f
                                    : (packing ? 91.f : 88.f) + percent * .03f,
                           packing  ? "Packing UV atlas"
                           : output ? "Building UV surface"
                                    : "Unwrapping UV charts");
            }
            return true;
        },
        &status);
    xatlas::MeshDecl decl;
    decl.vertexPositionData = &mesh.vertices[0].position;
    decl.vertexNormalData = &mesh.vertices[0].normal;
    decl.vertexPositionStride = sizeof(Vertex);
    decl.vertexNormalStride = sizeof(Vertex);
    decl.vertexCount = uint32_t(mesh.vertices.size());
    decl.indexData = mesh.indices.data();
    decl.indexCount = uint32_t(mesh.indices.size());
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    auto err = xatlas::AddMesh(atlas.get(), decl);
    if (err != xatlas::AddMeshError::Success)
        throw cymcp::Error("AtlasFailed", xatlas::StringForEnum(err));
    xatlas::PackOptions pack;
    pack.resolution = uint32_t(size);
    pack.padding = 4;
    xatlas::Generate(atlas.get(), {}, pack);
    cancel.check();
    if (atlas->atlasCount != 1 || atlas->meshCount != 1 || !atlas->width || !atlas->height)
        throw cymcp::Error("AtlasFailed", "Expected one nonempty texture atlas");
    auto &mapped = atlas->meshes[0];
    std::vector<Vertex> vertices(mapped.vertexCount);
    for (uint32_t i = 0; i < mapped.vertexCount; i++) {
        vertices[i] = mesh.vertices[mapped.vertexArray[i].xref];
        vertices[i].uv = {mapped.vertexArray[i].uv[0] / atlas->width,
                          mapped.vertexArray[i].uv[1] / atlas->height};
    }
    mesh.vertices = std::move(vertices);
    mesh.indices.assign(mapped.indexArray, mapped.indexArray + mapped.indexCount);
    mesh.base_color = {size, size, std::vector<unsigned char>(std::size_t(size) * size * 4)};
    mesh.metallic_roughness = mesh.base_color;
    std::vector<unsigned char> covered(std::size_t(size) * size);
    if (progress)
        progress(94, "Baking PBR materials");
    std::unordered_map<Coord, std::size_t, CoordHash> lookup;
    lookup.reserve(materials.coords.size());
    for (std::size_t i = 0; i < materials.coords.size(); i++)
        lookup.emplace(materials.coords[i], i);
    for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
        if (t % 3000 == 0 && progress)
            progress(94.f + 4.f * float(t) / mesh.indices.size(), "Baking PBR materials");
        if (t % 3000 == 0)
            cancel.check();
        const auto &a = mesh.vertices[mesh.indices[t]];
        const auto &b = mesh.vertices[mesh.indices[t + 1]];
        const auto &c = mesh.vertices[mesh.indices[t + 2]];
        float ax = a.uv[0] * size, ay = a.uv[1] * size, bx = b.uv[0] * size, by = b.uv[1] * size,
              cx = c.uv[0] * size, cy = c.uv[1] * size;
        float area = edge(ax, ay, bx, by, cx, cy);
        if (std::abs(area) < 1e-8f)
            continue;
        int x0 = std::max(0, int(std::floor(std::min({ax, bx, cx})))),
            x1 = std::min(size - 1, int(std::ceil(std::max({ax, bx, cx}))));
        int y0 = std::max(0, int(std::floor(std::min({ay, by, cy})))),
            y1 = std::min(size - 1, int(std::ceil(std::max({ay, by, cy}))));
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                float u = edge(bx, by, cx, cy, x + .5f, y + .5f) / area,
                      v = edge(cx, cy, ax, ay, x + .5f, y + .5f) / area, w = 1 - u - v;
                if (std::min({u, v, w}) < -.001f)
                    continue;
                Vec3 p = a.position * u + b.position * v + c.position * w;
                auto value = material_at(materials, lookup, p, resolution);
                std::size_t pixel = std::size_t(y) * size + x;
                covered[pixel] = 1;
                for (int ch = 0; ch < 3; ch++)
                    mesh.base_color.rgba[pixel * 4 + ch] =
                        static_cast<unsigned char>(std::clamp(value[ch] * 255, 0.f, 255.f));
                mesh.base_color.rgba[pixel * 4 + 3] = 255;
                auto *mr = mesh.metallic_roughness.rgba.data() + pixel * 4;
                mr[0] = 255;
                // TRELLIS.2 layout: RGB, metallic, roughness, alpha.
                mr[1] = static_cast<unsigned char>(std::clamp(value[4] * 255, 0.f, 255.f));
                mr[2] = 0;
                mr[3] = 255;
            }
    }
    // Dilate chart gutters. The whole unoccupied atlas need not be inpainted.
    for (int pass = 0; pass < 6; pass++) {
        cancel.check();
        auto next = covered;
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++) {
                auto i = std::size_t(y) * size + x;
                if (covered[i])
                    continue;
                for (auto delta : std::array<std::array<int, 2>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
                    int nx = x + delta[0], ny = y + delta[1];
                    if (nx < 0 || ny < 0 || nx >= size || ny >= size)
                        continue;
                    auto k = std::size_t(ny) * size + nx;
                    if (covered[k]) {
                        std::copy_n(mesh.base_color.rgba.data() + k * 4, 4,
                                    mesh.base_color.rgba.data() + i * 4);
                        std::copy_n(mesh.metallic_roughness.rgba.data() + k * 4, 4,
                                    mesh.metallic_roughness.rgba.data() + i * 4);
                        next[i] = 1;
                        break;
                    }
                }
            }
        covered.swap(next);
    }
    for (auto &v : mesh.vertices) {
        v.position = {v.position.x, v.position.z, -v.position.y};
        v.normal = {v.normal.x, v.normal.z, -v.normal.y};
    }
}
void write_glb(const fs::path &file, const Mesh &mesh) {
    if (mesh.vertices.empty() || mesh.indices.empty())
        throw cymcp::Error("EmptyMesh", "Cannot export an empty mesh");
    Json j = {{"asset", {{"version", "2.0"}, {"generator", "LocalMeshZML native 0.1.0"}}},
              {"scene", 0},
              {"scenes", Json::array({{{"nodes", Json::array({0})}}})},
              {"nodes", Json::array({{{"mesh", 0}}})},
              {"buffers", Json::array()},
              {"bufferViews", Json::array()},
              {"accessors", Json::array()}};
    std::vector<unsigned char> binary;
    auto buffer = [&](const void *p, std::size_t n) {
        while (binary.size() % 4)
            binary.push_back(0);
        int id = int(j["bufferViews"].size());
        j["bufferViews"].push_back({{"buffer", 0}, {"byteOffset", binary.size()}, {"byteLength", n}});
        auto *b = static_cast<const unsigned char *>(p);
        binary.insert(binary.end(), b, b + n);
        return id;
    };
    Floats positions, normals, uv;
    std::array<float, 3> min = {FLT_MAX, FLT_MAX, FLT_MAX}, max = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (auto &v : mesh.vertices) {
        positions.insert(positions.end(), {v.position.x, v.position.y, v.position.z});
        normals.insert(normals.end(), {v.normal.x, v.normal.y, v.normal.z});
        uv.insert(uv.end(), v.uv.begin(), v.uv.end());
        for (int a = 0; a < 3; a++) {
            min[a] = std::min(min[a], (&v.position.x)[a]);
            max[a] = std::max(max[a], (&v.position.x)[a]);
        }
    }
    auto access = [&](int view, int component, std::size_t count, const std::string &type) {
        int id = int(j["accessors"].size());
        j["accessors"].push_back(
            {{"bufferView", view}, {"componentType", component}, {"count", count}, {"type", type}});
        return id;
    };
    auto pos = access(buffer(positions.data(), positions.size() * 4), 5126, mesh.vertices.size(), "VEC3");
    j["accessors"][pos]["min"] = min;
    j["accessors"][pos]["max"] = max;
    auto normal = access(buffer(normals.data(), normals.size() * 4), 5126, mesh.vertices.size(), "VEC3");
    auto tex = access(buffer(uv.data(), uv.size() * 4), 5126, mesh.vertices.size(), "VEC2");
    auto idx =
        access(buffer(mesh.indices.data(), mesh.indices.size() * 4), 5125, mesh.indices.size(), "SCALAR");
    Json material = {{"doubleSided", true},
                     {"alphaMode", "OPAQUE"},
                     {"pbrMetallicRoughness", {{"metallicFactor", 0}, {"roughnessFactor", 1}}}};
    if (!mesh.base_color.rgba.empty()) {
        auto color = png(mesh.base_color), mr = png(mesh.metallic_roughness);
        int c = buffer(color.data(), color.size()), r = buffer(mr.data(), mr.size());
        j["images"] = Json::array(
            {{{"bufferView", c}, {"mimeType", "image/png"}}, {{"bufferView", r}, {"mimeType", "image/png"}}});
        j["textures"] = Json::array({{{"source", 0}}, {{"source", 1}}});
        material["pbrMetallicRoughness"]["baseColorTexture"] = {{"index", 0}};
        material["pbrMetallicRoughness"]["metallicRoughnessTexture"] = {{"index", 1}};
    }
    j["materials"] = Json::array({material});
    j["meshes"] = Json::array(
        {{{"primitives",
           Json::array({{{"attributes", {{"POSITION", pos}, {"NORMAL", normal}, {"TEXCOORD_0", tex}}},
                         {"indices", idx},
                         {"material", 0},
                         {"mode", 4}}})}}});
    while (binary.size() % 4)
        binary.push_back(0);
    j["buffers"].push_back({{"byteLength", binary.size()}});
    auto json = j.dump();
    while (json.size() % 4)
        json += ' ';
    uint64_t total = 12 + 8 + json.size() + 8 + binary.size();
    if (total > UINT32_MAX)
        throw cymcp::Error("ExportTooLarge", "GLB exceeds 4 GiB");
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    auto word = [&](uint32_t v) { out.write(reinterpret_cast<char *>(&v), 4); };
    word(0x46546c67);
    word(2);
    word(uint32_t(total));
    word(uint32_t(json.size()));
    word(0x4e4f534a);
    out.write(json.data(), std::streamsize(json.size()));
    word(uint32_t(binary.size()));
    word(0x004e4942);
    out.write(reinterpret_cast<const char *>(binary.data()), std::streamsize(binary.size()));
    if (!out)
        throw cymcp::Error("WriteFailed", utf8(file));
}
Mesh read_glb(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    auto word = [&]() {
        uint32_t v = 0;
        in.read(reinterpret_cast<char *>(&v), 4);
        if (!in)
            throw cymcp::Error("InvalidMesh", "Truncated GLB");
        return v;
    };
    if (word() != 0x46546c67 || word() != 2)
        throw cymcp::Error("InvalidMesh", "Expected GLB 2.0");
    auto length = word();
    if (length != fs::file_size(file) || length > 1024 * 1024 * 1024)
        throw cymcp::Error("InvalidMesh", "Invalid GLB size");
    auto n = word();
    if (word() != 0x4e4f534a || n > 16 * 1024 * 1024)
        throw cymcp::Error("InvalidMesh", "Invalid JSON chunk");
    std::string text(n, '\0');
    in.read(text.data(), n);
    auto j = Json::parse(text);
    auto count = word();
    if (word() != 0x004e4942 || uint64_t(count) + n + 28 != length)
        throw cymcp::Error("InvalidMesh", "Invalid binary chunk");
    std::vector<unsigned char> bytes(count);
    in.read(reinterpret_cast<char *>(bytes.data()), count);
    if (!in)
        throw cymcp::Error("InvalidMesh", "Truncated binary chunk");
    auto data = [&](int index, int width, int type) {
        const auto &a = j.at("accessors").at(index);
        if (a.at("componentType") != type || a.contains("sparse"))
            throw cymcp::Error("UnsupportedMesh", "Unsupported accessor layout");
        const auto &v = j.at("bufferViews").at(a.at("bufferView").get<int>());
        std::size_t offset = v.value("byteOffset", 0u) + a.value("byteOffset", 0u),
                    size = a.at("count").get<std::size_t>() * width * 4;
        if (v.value("buffer", 0) != 0 || offset > bytes.size() || size > bytes.size() - offset ||
            v.contains("byteStride"))
            throw cymcp::Error("UnsupportedMesh", "Invalid or interleaved accessor");
        return std::pair{bytes.data() + offset, a.at("count").get<std::size_t>()};
    };
    const auto &primitive = j.at("meshes").at(0).at("primitives").at(0);
    auto &attrs = primitive.at("attributes");
    auto [p, vertices] = data(attrs.at("POSITION"), 3, 5126);
    Mesh mesh;
    mesh.vertices.resize(vertices);
    for (std::size_t i = 0; i < vertices; i++)
        std::memcpy(&mesh.vertices[i].position, p + i * 12, 12);
    if (attrs.contains("NORMAL")) {
        auto [b, num] = data(attrs.at("NORMAL"), 3, 5126);
        if (num != vertices)
            throw cymcp::Error("InvalidMesh", "Normal count mismatch");
        for (std::size_t i = 0; i < vertices; i++)
            std::memcpy(&mesh.vertices[i].normal, b + i * 12, 12);
    }
    if (attrs.contains("TEXCOORD_0")) {
        auto [b, num] = data(attrs.at("TEXCOORD_0"), 2, 5126);
        if (num != vertices)
            throw cymcp::Error("InvalidMesh", "UV count mismatch");
        for (std::size_t i = 0; i < vertices; i++)
            std::memcpy(mesh.vertices[i].uv.data(), b + i * 8, 8);
    }
    auto [indices, icount] = data(primitive.at("indices"), 1, 5125);
    mesh.indices.resize(icount);
    std::memcpy(mesh.indices.data(), indices, icount * 4);
    for (auto i : mesh.indices)
        if (i >= vertices)
            throw cymcp::Error("InvalidMesh", "Index out of range");
    if (icount % 3)
        throw cymcp::Error("InvalidMesh", "Incomplete triangle");
    if (j.contains("images")) {
        auto &view = j.at("bufferViews").at(j.at("images").at(0).at("bufferView").get<int>());
        std::size_t start = view.value("byteOffset", 0u), size = view.at("byteLength");
        if (start > bytes.size() || size > bytes.size() - start || size > INT_MAX)
            throw cymcp::Error("InvalidMesh", "Invalid embedded image");
        int c;
        auto *image = stbi_load_from_memory(bytes.data() + start, int(size), &mesh.base_color.width,
                                            &mesh.base_color.height, &c, 4);
        if (image) {
            mesh.base_color.rgba.assign(image, image + std::size_t(mesh.base_color.width) *
                                                           mesh.base_color.height * 4);
            stbi_image_free(image);
        }
    }
    return mesh;
}
void write_obj(const fs::path &p, const Mesh &mesh) {
    std::ofstream f(p);
    for (auto &v : mesh.vertices)
        f << "v " << v.position.x << ' ' << v.position.y << ' ' << v.position.z << '\n';
    for (auto &q : mesh.quads)
        f << "f " << q[0] + 1 << ' ' << q[1] + 1 << ' ' << q[2] + 1 << ' ' << q[3] + 1 << '\n';
    if (!f)
        throw cymcp::Error("WriteFailed", utf8(p));
}
} // namespace lm
