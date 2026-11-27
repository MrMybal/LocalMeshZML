// SPDX-License-Identifier: Apache-2.0
// Native host orchestration translated from localmesh-engine_zml, Apache-2.0.
#include <algorithm>
#include <cmath>
#include <localmesh/native.hpp>
#include <numeric>
#include <queue>

namespace lm {
Floats sample_euler(Flow &flow, const std::vector<Coord> &coords, const std::vector<Floats> &conditioning,
                    const Floats &concat, int width, int steps, float guidance, float rescale,
                    std::array<float, 2> interval, float guidance_rescale, std::mt19937 &random,
                    RunContext &c, const std::string &name, float start, float extent) {
    if (steps < 1 || steps > 200 || conditioning.empty() || width < 1 || rescale <= 0)
        throw cymcp::Error("InvalidSampler", "Invalid flow sampler settings");
    const std::size_t rows = coords.size();
    Floats values(rows * width), xyz;
    xyz.reserve(rows * 3);
    for (auto &coord : coords)
        for (int a : coord)
            xyz.push_back(float(a));
    std::normal_distribution<float> normal;
    for (auto &f : values)
        f = normal(random);
    Floats negative(conditioning[0].size()), projection(rows);
    auto time = [&](int i) {
        float t = 1.f - float(i) / steps;
        return rescale * t / (1 + (rescale - 1) * t);
    };
    auto predict = [&](const Floats &cond, float t) {
        Floats input;
        if (concat.empty())
            input = values;
        else {
            if (concat.size() != values.size())
                throw cymcp::Error("InvalidTensor", "Shape and texture latent grids differ");
            input.resize(values.size() * 2);
            for (std::size_t i = 0; i < rows; i++) {
                std::copy_n(values.data() + i * width, width, input.data() + i * width * 2);
                std::copy_n(concat.data() + i * width, width, input.data() + i * width * 2 + width);
            }
        }
        return flow.predict(input, xyz, 1000 * t, cond, projection);
    };
    for (int step = 0; step < steps; step++) {
        c.check();
        float t = time(step), previous = time(step + 1);
        float g = t >= interval[0] && t <= interval[1] ? guidance : 1;
        Floats positive(values.size());
        if (g != 0)
            for (auto &cond : conditioning) {
                auto predicted = predict(cond, t);
                for (std::size_t i = 0; i < values.size(); i++)
                    positive[i] += predicted[i] / conditioning.size();
            }
        Floats velocity = positive;
        if (g != 1) {
            auto neg = predict(negative, t);
            for (std::size_t i = 0; i < values.size(); i++)
                velocity[i] = g * positive[i] + (1 - g) * neg[i];
            if (guidance_rescale > 0 && g != 0) {
                constexpr float sigma = 1e-5f;
                float denom = sigma + (1 - sigma) * t;
                double pmean = 0, gmean = 0;
                for (std::size_t i = 0; i < values.size(); i++) {
                    pmean += (1 - sigma) * values[i] - denom * positive[i];
                    gmean += (1 - sigma) * values[i] - denom * velocity[i];
                }
                pmean /= values.size();
                gmean /= values.size();
                double pv = 0, gv = 0;
                for (std::size_t i = 0; i < values.size(); i++) {
                    double p = (1 - sigma) * values[i] - denom * positive[i] - pmean,
                           q = (1 - sigma) * values[i] - denom * velocity[i] - gmean;
                    pv += p * p;
                    gv += q * q;
                }
                float scale = gv > 1e-20 ? float(std::sqrt(pv / gv)) : 1;
                for (std::size_t i = 0; i < values.size(); i++) {
                    float x0 = (1 - sigma) * values[i] - denom * velocity[i];
                    float adjusted = x0 * (guidance_rescale * scale + 1 - guidance_rescale);
                    velocity[i] = ((1 - sigma) * values[i] - adjusted) / denom;
                }
            }
        }
        for (std::size_t i = 0; i < values.size(); i++) {
            values[i] -= (t - previous) * velocity[i];
            if (!std::isfinite(values[i]))
                throw cymcp::Error("InvalidTensor", "Nonfinite sampler state");
        }
        c.progress(start + extent * float(step + 1) / steps,
                   name + " " + std::to_string(step + 1) + "/" + std::to_string(steps));
    }
    return values;
}
namespace {
Floats normalized_rgb(const Image &source, int size) {
    auto im = resize_image(source, size, size);
    Floats out(std::size_t(size) * size * 3);
    constexpr float mean[] = {.485f, .456f, .406f}, dev[] = {.229f, .224f, .225f};
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
            for (int channel = 0; channel < 3; channel++)
                out[std::size_t(channel) * size * size + y * size + x] =
                    (im.rgba[(std::size_t(y) * size + x) * 4 + channel] / 255.f - mean[channel]) /
                    dev[channel];
    return out;
}
Image prepare(RunContext &c, const fs::path &file) {
    auto image = load_image(file);
    if (std::max(image.width, image.height) > 2048) {
        float scale = 2048.f / std::max(image.width, image.height);
        image = resize_image(image, std::max(1, int(image.width * scale)),
                             std::max(1, int(image.height * scale)));
    }
    bool alpha = false;
    for (std::size_t i = 3; i < image.rgba.size(); i += 4)
        if (image.rgba[i] < 250) {
            alpha = true;
            break;
        }
    if (!alpha) {
        c.progress(2, "BiRefNet foreground extraction");
        auto mask = c.execute(
            "birefnet_hr", {normalized_rgb(image, 1024)},
            [&](const Stage &s, const std::vector<fs::path> &inputs, const fs::path &out) {
                std::vector<std::string> args{c.config.backend, utf8(s.weights), "1024", "1024",
                                              utf8(inputs[0]),  utf8(out),       "1"};
                if (c.config.backend != "cpu")
                    args.push_back("--staged");
                return args;
            },
            1024 * 1024);
        Image a{1024, 1024, std::vector<unsigned char>(1024 * 1024 * 4)};
        for (std::size_t i = 0; i < mask.size(); i++) {
            auto v = static_cast<unsigned char>(std::clamp(mask[i] * 255, 0.f, 255.f));
            a.rgba[i * 4] = a.rgba[i * 4 + 1] = a.rgba[i * 4 + 2] = v;
            a.rgba[i * 4 + 3] = 255;
        }
        a = resize_image(a, image.width, image.height);
        for (std::size_t i = 0; i < std::size_t(image.width) * image.height; i++)
            image.rgba[i * 4 + 3] = a.rgba[i * 4];
    }
    int x0 = image.width, y0 = image.height, x1 = -1, y1 = -1;
    for (int y = 0; y < image.height; y++)
        for (int x = 0; x < image.width; x++)
            if (image.rgba[(std::size_t(y) * image.width + x) * 4 + 3] > 127) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }
    if (x1 < x0)
        throw cymcp::Error("EmptyForeground", "The foreground mask is empty");
    int side = std::max(1, int(std::ceil(std::max(x1 - x0 + 1, y1 - y0 + 1) * 1.08)));
    int ox = (x0 + x1 + 1 - side) / 2, oy = (y0 + y1 + 1 - side) / 2;
    Image result{side, side, std::vector<unsigned char>(std::size_t(side) * side * 4, 0)};
    for (int y = 0; y < side; y++)
        for (int x = 0; x < side; x++) {
            int ix = ox + x, iy = oy + y;
            auto *to = result.rgba.data() + (std::size_t(y) * side + x) * 4;
            to[3] = 255;
            if (ix < 0 || iy < 0 || ix >= image.width || iy >= image.height)
                continue;
            auto *from = image.rgba.data() + (std::size_t(iy) * image.width + ix) * 4;
            for (int ch = 0; ch < 3; ch++)
                to[ch] = static_cast<unsigned char>(from[ch] * from[3] / 255);
        }
    return result;
}
Floats condition(RunContext &c, const Image &image, int size) {
    return c.execute(
        "dinov3", {normalized_rgb(image, size)},
        [&](const Stage &s, const std::vector<fs::path> &inputs, const fs::path &out) {
            return std::vector<std::string>{c.config.backend,     utf8(s.weights), std::to_string(size),
                                            std::to_string(size), utf8(inputs[0]), utf8(out)};
        },
        (5 + std::size_t(size) * size / 256) * 1024);
}
std::vector<Coord> occupancy(const Floats &logits, int resolution, bool fill) {
    constexpr int n = 64;
    std::vector<unsigned char> grid(resolution * resolution * resolution);
    auto idx = [&](int x, int y, int z) { return (x * resolution + y) * resolution + z; };
    for (int x = 0; x < n; x++)
        for (int y = 0; y < n; y++)
            for (int z = 0; z < n; z++)
                if (logits[(x * n + y) * n + z] > 0)
                    grid[idx(x * resolution / n, y * resolution / n, z * resolution / n)] = 1;
    if (fill) {
        auto change = [&](bool dilate) {
            auto output = grid;
            for (int x = 0; x < resolution; x++)
                for (int y = 0; y < resolution; y++)
                    for (int z = 0; z < resolution; z++) {
                        bool value = !dilate;
                        for (int dx = -1; dx <= 1; dx++)
                            for (int dy = -1; dy <= 1; dy++)
                                for (int dz = -1; dz <= 1; dz++) {
                                    int ax = x + dx, ay = y + dy, az = z + dz;
                                    bool cell = ax >= 0 && ay >= 0 && az >= 0 && ax < resolution &&
                                                ay < resolution && az < resolution && grid[idx(ax, ay, az)];
                                    value = dilate ? (value || cell) : (value && cell);
                                }
                        output[idx(x, y, z)] = value;
                    }
            grid.swap(output);
        };
        change(true);
        change(false);
        std::vector<unsigned char> exterior(grid.size());
        std::queue<Coord> queue;
        auto add = [&](Coord c) {
            int i = idx(c[0], c[1], c[2]);
            if (!grid[i] && !exterior[i]) {
                exterior[i] = 1;
                queue.push(c);
            }
        };
        for (int a = 0; a < resolution; a++)
            for (int b = 0; b < resolution; b++)
                for (int side : {0, resolution - 1}) {
                    add({side, a, b});
                    add({a, side, b});
                    add({a, b, side});
                }
        while (!queue.empty()) {
            auto p = queue.front();
            queue.pop();
            for (int a = 0; a < 3; a++)
                for (int d : {-1, 1}) {
                    auto q = p;
                    q[a] += d;
                    if (q[a] >= 0 && q[a] < resolution)
                        add(q);
                }
        }
        for (std::size_t i = 0; i < grid.size(); i++)
            if (!exterior[i])
                grid[i] = 1;
    }
    std::vector<Coord> coords;
    for (int x = 0; x < resolution; x++)
        for (int y = 0; y < resolution; y++)
            for (int z = 0; z < resolution; z++)
                if (grid[idx(x, y, z)])
                    coords.push_back({x, y, z});
    if (coords.empty())
        throw cymcp::Error("EmptyStructure", "The occupancy decoder predicted no cells");
    return coords;
}
void denormalize(Floats &values, const Json &normalization) {
    auto mean = normalization.at("mean").get<Floats>(), stddev = normalization.at("std").get<Floats>();
    if (mean.size() != 32 || stddev.size() != 32)
        throw cymcp::Error("InvalidDescriptor", "Latent normalization needs 32 channels");
    for (std::size_t i = 0; i < values.size(); i++) {
        if (!std::isfinite(mean[i % 32]) || !std::isfinite(stddev[i % 32]) || stddev[i % 32] <= 0)
            throw cymcp::Error("InvalidDescriptor", "Invalid latent normalization");
        values[i] = values[i] * stddev[i % 32] + mean[i % 32];
    }
}
} // namespace
Json generate(RunContext &c, const Json &p) {
    auto began = std::chrono::steady_clock::now();
    std::string tier = p.value("tier", "draft");
    c.config.validate(tier);
    background_policy();
    c.generation_memory.admit(available_memory(), reserved_memory());
    if (p.contains("views") && !p["views"].empty())
        throw cymcp::Error("UnsupportedRecipe",
                           "Camera-aware four-view fusion is not yet ported to the native host");
    int size = tier == "draft" ? 512 : 1024, steps = tier == "draft" ? 8 : tier == "standard" ? 12 : 16;
    int texture_size = p.value("texture_size", tier == "draft" ? 2048 : 4096);
    int target_faces = p.value("target_faces", 50000);
    if (target_faces < 0 || (target_faces > 0 && target_faces < 4) || target_faces > 2000000)
        throw cymcp::Error("InvalidParameters", "Triangle target must be zero or between 4 and 2000000");
    if (texture_size < 64 || texture_size > 8192)
        throw cymcp::Error("InvalidParameters", "Texture atlas must be between 64 and 8192 pixels");
    uint32_t seed = p.value("seed", int64_t(-1)) < 0 ? std::random_device{}() & 0x7fffffffu
                                                     : uint32_t(p.at("seed").get<int64_t>());
    std::mt19937 random(seed);
    auto descriptor = read_json(c.config.descriptor);
    auto args = descriptor.contains("args") ? descriptor["args"] : descriptor;
    for (auto name : {"shape_slat_normalization", "tex_slat_normalization", "sparse_structure_sampler",
                      "shape_slat_sampler", "tex_slat_sampler"})
        if (!args.contains(name))
            throw cymcp::Error("InvalidDescriptor", std::string("Missing pipeline metadata: ") + name);
    auto image = prepare(c, path(p.at("image")));
    c.progress(7, "DINOv3 image conditioning");
    auto cond512 = condition(c, image, 512);
    auto cond = size == 512 ? cond512 : condition(c, image, size);
    auto sample = [&](const std::string &key, const std::string &profile, const std::vector<Coord> &coords,
                      const Floats &conditioning, const Floats &concat, int width, const std::string &sampler,
                      int count, float guidance, float start, float extent) {
        auto params = args.at(sampler).at("params");
        c.progress(start, "Preparing " + key + " on " + c.config.backend);
        Flow flow(c, key, profile, coords.size(), conditioning.size() / 1024, width);
        c.progress(start, "Sampling " + key);
        auto interval = params.value("guidance_interval", std::array<float, 2>{0, 1});
        return sample_euler(flow, coords, {conditioning}, concat, width, count, guidance,
                            params.value("rescale_t", 1.f), interval, params.value("guidance_rescale", 0.f),
                            random, c, key, start, extent);
    };
    std::vector<Coord> dense;
    dense.reserve(4096);
    for (int x = 0; x < 16; x++)
        for (int y = 0; y < 16; y++)
            for (int z = 0; z < 16; z++)
                dense.push_back({x, y, z});
    float structure_guidance =
        args.at("sparse_structure_sampler").at("params").value("guidance_strength", 7.5f);
    auto structure = sample("structure_flow", "structure", dense, cond512, {}, 8, "sparse_structure_sampler",
                            p.value("steps_structure", steps), structure_guidance, 10, 12);
    Floats nchw(structure.size());
    for (int ch = 0; ch < 8; ch++)
        for (std::size_t row = 0; row < 4096; row++)
            nchw[ch * 4096 + row] = structure[row * 8 + ch];
    auto logits = c.execute(
        "structure", {std::move(nchw)},
        [&](const Stage &s, const std::vector<fs::path> &inputs, const fs::path &out) {
            return std::vector<std::string>{"decode", "official", c.config.backend, utf8(s.weights), "16",
                                            "16",     "16",       utf8(inputs[0]),  utf8(out),       "1"};
        },
        64 * 64 * 64);
    auto coords = occupancy(logits, size / 16, p.value("fill_holes", true));
    if (coords.size() > c.config.max_sparse_rows)
        throw cymcp::Error("ResourceLimit", "Occupancy exceeds the configured sparse row budget");
    auto shape = sample("shape_" + std::to_string(size), "shape", coords, cond, {}, 32, "shape_slat_sampler",
                        p.value("steps_shape", steps),
                        p.value("shape_guidance",
                                args.at("shape_slat_sampler").at("params").value("guidance_strength", 7.5f)),
                        25, 20);
    auto texture = sample("texture_" + std::to_string(size), "texture", coords, cond, shape, 32,
                          "tex_slat_sampler", p.value("steps_texture", steps),
                          p.value("texture_guidance", tier == "draft" ? 1.f : 5.f), 47, 20);
    denormalize(shape, args.at("shape_slat_normalization"));
    denormalize(texture, args.at("tex_slat_normalization"));
    // Optional private restart points avoid repeating long background sampling runs.
    auto checkpoint_fields = [&](const Sparse &a, const Sparse &b, const std::string &folder,
                                 const std::string &format) {
        if (!c.config.retain_decoded_checkpoint)
            return;
        Json checkpoint = {{"format", format},
                           {"resolution", size},
                           {"texture_size", texture_size},
                           {"target_faces", target_faces},
                           {"seed", seed},
                           {"tier", tier},
                           {"placements", c.placements},
                           {"input_sha256", cymcp::sha256_file(path(p.at("image")))},
                           {"seconds_before_checkpoint",
                            std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count()}};
#ifdef _WIN32
        checkpoint["origin_os"] = "windows";
#else
        checkpoint["origin_os"] = "linux";
#endif
        for (auto item : {std::pair{"shape", &a}, std::pair{"texture", &b}}) {
            Floats coordinates;
            coordinates.reserve(item.second->coords.size() * 3);
            for (auto &coord : item.second->coords)
                for (auto axis : coord)
                    coordinates.push_back(float(axis));
            auto stem = folder + "/" + item.first;
            write_floats(c.file(stem + "-coords.f32"), coordinates);
            write_floats(c.file(stem + "-values.f32"), item.second->values);
            checkpoint[item.first] = {{"rows", item.second->coords.size()}, {"width", item.second->width}};
        }
        write_json(c.file(folder + "/checkpoint.json"), checkpoint);
        if (c.log)
            c.log("Private validation checkpoint: " + folder);
    };
    if (c.config.retain_decoded_checkpoint) {
        Sparse a{coords, std::move(shape), 32}, b{coords, std::move(texture), 32};
        checkpoint_fields(a, b, "validation-latents", "localmesh-latent-validation-v1");
        shape = std::move(a.values);
        texture = std::move(b.values);
    }
    auto [decoded_shape, guides] = decode_vae(c, {coords, std::move(shape), 32}, "shape_decode");
    auto [decoded_texture, unused] =
        decode_vae(c, {coords, std::move(texture), 32}, "texture_decode", &guides);
    c.check();
    checkpoint_fields(decoded_shape, decoded_texture, "validation-decoded",
                      "localmesh-decoded-validation-v1");
    c.progress(85, "Extracting flexible dual grid");
    auto mesh = extract_mesh(decoded_shape, size);
    Mesh quad_geometry;
    if (p.value("export_quads", false))
        quad_geometry = mesh;
    auto source_faces = mesh.indices.size() / 3;
    c.progress(86, "Reducing surface triangles");
    simplify_mesh(mesh, target_faces, c.cancel, c.progress);
    if (c.log)
        c.log("Native surface: " + std::to_string(source_faces) + " -> " +
              std::to_string(mesh.indices.size() / 3) + " triangles");
    c.progress(88, "UV atlas and PBR material baking");
    bake_material(mesh, decoded_texture, size, texture_size, c.cancel, c.progress);
    float real_size = p.value("real_size_mm", 0.f);
    if (real_size > 0) {
        Vec3 lo = mesh.vertices[0].position, hi = lo;
        for (auto &v : mesh.vertices)
            for (int a = 0; a < 3; a++) {
                (&lo.x)[a] = std::min((&lo.x)[a], (&v.position.x)[a]);
                (&hi.x)[a] = std::max((&hi.x)[a], (&v.position.x)[a]);
            }
        float scale = real_size * .001f / std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
        for (auto &v : mesh.vertices)
            v.position = v.position * scale;
        for (auto &v : quad_geometry.vertices)
            v.position = v.position * scale;
    }
    c.check();
    auto file = c.file("outputs/model_" + std::to_string(seed) + ".glb");
    write_glb(file, mesh);
    Json result = {
        {"mesh_file", utf8(file)},
        {"mimeType", "model/gltf-binary"},
        {"faces", mesh.indices.size() / 3},
        {"source_faces", source_faces},
        {"geometry_processing", mesh.processing},
        {"vertices", mesh.vertices.size()},
        {"seed", seed},
        {"tier", tier},
        {"resolution", size},
        {"latent_cells", coords.size()},
        {"decoded_cells", decoded_shape.coords.size()},
        {"backend", c.config.backend},
        {"pjrt", c.config.pjrt},
        {"device", c.config.device},
        {"native", true},
        {"placements", c.placements},
        {"seconds", std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count()}};
    if (p.value("export_quads", false)) {
        for (auto &v : quad_geometry.vertices)
            v.position = {v.position.x, v.position.z, -v.position.y};
        auto obj = c.file("outputs/model_" + std::to_string(seed) + ".obj");
        write_obj(obj, quad_geometry);
        result["quad_obj"] = utf8(obj);
        result["quad_count"] = quad_geometry.quads.size();
    }
    auto report = c.file("outputs/report.json");
    result["report_file"] = utf8(report);
    write_json(report, result);
    c.progress(100, "Completed");
    return result;
}
} // namespace lm
