#include <chrono>
#include <cmath>
#include <cymcp/http.hpp>
#include <iostream>
#include <localmesh/form.hpp>
#include <localmesh/native.hpp>

using namespace lm;
namespace {
int checks = 0;
void require(bool value, const std::string &message) {
    checks++;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void fails(F f, const std::string &code) {
    checks++;
    try {
        f();
    } catch (const cymcp::Error &e) {
        if (e.code == code)
            return;
        throw std::runtime_error("Expected " + code + ", got " + e.code + ": " + e.what());
    }
    throw std::runtime_error("Expected " + code);
}
Json wait(Runtime &r, const std::string &actor, const Json &initial) {
    auto until = cymcp::Clock::now() + std::chrono::seconds(60);
    Json j = initial;
    while (j["state"] != "Completed" && j["state"] != "Failed" && j["state"] != "Cancelled") {
        if (cymcp::Clock::now() > until)
            throw std::runtime_error("Job did not terminate");
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        j = r.job(actor, j.at("jobId"));
    }
    return j;
}
} // namespace
int main(int argc, char **argv) {
    if (argc < 3 || argc > 4)
        return 2;
    fs::path temporary = fs::temp_directory_path() / ("localmesh-native-test-" + identifier());
    try {
        auto policy = background_policy();
        require(policy.at("priority") == "Low" && policy.at("processors").get<int>() <= 2,
                "Background CPU affinity and priority are enforced");
        constexpr uint64_t gib = uint64_t(1024) * 1024 * 1024;
        GenerationMemory{}.admit(14 * gib, 8 * gib);
        require(GenerationMemory{}.working_bytes == 6 * gib,
                "Production admission reserves six GiB in addition to free-memory headroom");
        fails([&] { GenerationMemory{}.admit(14 * gib - 1, 8 * gib); }, "ResourcePressure");
        fails([&] { GenerationMemory{}.admit(UINT64_MAX, UINT64_MAX); }, "ResourcePressure");
        fs::create_directories(temporary);
        Form form;
        Json form_values = {{"image", "photo é.png"}, {"tier", "high"},       {"seed", 42},
                            {"fill_holes", false},    {"export_quads", true}, {"shape_guidance", 0},
                            {"texture_guidance", 0},  {"steps_structure", 3}, {"steps_shape", 4},
                            {"steps_texture", 5},     {"texture_size", 512},  {"real_size_mm", 120}};
        form.restore(form_values);
        require(form.parameters() == form_values,
                "Form roundtrip preserves explicit zero guidance and false flags");
        Form fresh;
        require(!fresh.parameters().contains("shape_guidance"), "Absent guidance retains recipe defaults");
        auto unbounded_form = form_values;
        unbounded_form["target_faces"] = 0;
        form.restore(unbounded_form);
        require(form.parameters() == unbounded_form, "Explicit zero disables triangle reduction");
        auto fixture = fs::absolute(path(argv[2]));
        cymcp::ProcessOptions resource_probe;
        resource_probe.executable = fixture;
        resource_probe.arguments = {"--resource-policy"};
        cymcp::Process resource_child(resource_probe);
        resource_child.close_input();
        cymcp::ProcessLine resource_line;
        std::string resource_json;
        while (resource_child.next(resource_line))
            if (!resource_line.stderr_stream)
                resource_json += resource_line.text;
        require(resource_child.wait() == 0 && Json::parse(resource_json).at("processors").get<int>() <= 2,
                "Owned child inherits the verified low-priority CPU and memory budget");
        RunContext no_network;
        fails([&] { install_models(no_network, temporary, {{"license_accepted", false}}, ""); },
              "LicenseAcceptanceRequired");
        auto neighbors = neighbor_indices({{0, 0, 0}, {1, 0, 0}});
        require(neighbors.size() == 54, "Neighbor table size");
        require(neighbors[13] == 0 && neighbors[22] == 1 && neighbors[27 + 4] == 0,
                "Neighbor center and adjacent indices");
        fails([&] { neighbor_indices({{0, 0, 0}, {0, 0, 0}}); }, "InvalidSparseGrid");
        RunContext context;
        context.config.backend = "cpu";
        context.config.pjrt = "cpu";
        context.config.device = "cpu:0";
        context.verify_placement("stage", "backend=cpu pjrt=cpu device=cpu:0 shards=1");
        require(context.placements.size() == 1, "Placement recorded");
        fails([&] { context.verify_placement("stage", "backend=cpu pjrt=cpu device=cpu:1 shards=1"); },
              "UnexpectedPlacement");
        fails([&] { context.verify_placement("stage", "no placement"); }, "PlacementUnverified");
        Sparse cube;
        cube.width = 7;
        for (int x = 0; x < 2; x++)
            for (int y = 0; y < 2; y++)
                for (int z = 0; z < 2; z++) {
                    cube.coords.push_back({x, y, z});
                    cube.values.insert(cube.values.end(), {0, 0, 0, 1, 1, 1, 1});
                }
        auto mesh = extract_mesh(cube, 2);
        require(mesh.indices.size() == 36 && mesh.quads.size() == 6, "Dual grid connectivity");
        bool outward = true;
        for (auto &vertex : mesh.vertices)
            outward &= dot(vertex.normal, vertex.position) > 0;
        require(outward, "Closed dual-grid components have consistent outward normals");
        Mesh sphere;
        for (auto p :
             {Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}, Vec3{0, 0, 1}, Vec3{0, 0, -1}})
            sphere.vertices.push_back({p, p, {}});
        sphere.indices = {0, 2, 4, 2, 1, 4, 1, 3, 4, 3, 0, 4, 2, 0, 5, 1, 2, 5, 3, 1, 5, 0, 3, 5};
        for (int level = 0; level < 4; level++) {
            std::map<std::pair<uint32_t, uint32_t>, uint32_t> middle;
            auto split = [&](uint32_t a, uint32_t b) {
                auto key = std::minmax(a, b);
                auto found = middle.find(key);
                if (found != middle.end())
                    return found->second;
                auto p = normalized(sphere.vertices[a].position + sphere.vertices[b].position);
                auto index = uint32_t(sphere.vertices.size());
                sphere.vertices.push_back({p, p, {}});
                middle.emplace(key, index);
                return index;
            };
            std::vector<uint32_t> refined;
            for (std::size_t i = 0; i < sphere.indices.size(); i += 3) {
                auto a = sphere.indices[i], b = sphere.indices[i + 1], c = sphere.indices[i + 2];
                auto ab = split(a, b), bc = split(b, c), ca = split(c, a);
                refined.insert(refined.end(), {a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca});
            }
            sphere.indices = std::move(refined);
        }
        simplify_mesh(sphere, 256, {});
        require(sphere.indices.size() / 3 <= 256 && sphere.indices.size() / 3 >= 240,
                "Quadric simplification reaches the triangle target on a closed curved surface");
        double sphere_volume = 0;
        std::map<std::pair<uint32_t, uint32_t>, int> sphere_edges;
        for (std::size_t i = 0; i < sphere.indices.size(); i += 3) {
            auto a = sphere.indices[i], b = sphere.indices[i + 1], c = sphere.indices[i + 2];
            if (a >= sphere.vertices.size() || b >= sphere.vertices.size() || c >= sphere.vertices.size())
                throw std::runtime_error("Invalid simplified index");
            sphere_volume += dot(sphere.vertices[a].position,
                                 cross(sphere.vertices[b].position, sphere.vertices[c].position)) /
                             6.;
            for (auto edge : {std::minmax(a, b), std::minmax(b, c), std::minmax(c, a)})
                sphere_edges[edge]++;
        }
        require(
            sphere_volume > 3.7 && sphere_volume < 4.4 &&
                std::all_of(sphere_edges.begin(), sphere_edges.end(), [](auto &e) { return e.second == 2; }),
            "Simplification preserves a closed sphere and its orientation and volume");
        Sparse lattice;
        lattice.width = 7;
        for (int x = 0; x < 8; x++)
            for (int y = 0; y < 8; y++)
                for (int z = 0; z < 8; z++) {
                    lattice.coords.push_back({x, y, z});
                    lattice.values.insert(lattice.values.end(), {0, 0, 0, 1, 1, 1, 1});
                }
        // Dense intersecting interior sheets can stop ordinary edge collapse.
        // UV generation must receive the requested budget, not millions of faces.
        auto repaired_lattice = extract_mesh(lattice, 8);
        simplify_mesh(repaired_lattice, 64, {});
        require(repaired_lattice.indices.size() / 3 <= 66 &&
                    repaired_lattice.processing.at("budget_hit") == true,
                "Intersecting dual-grid surface reaches its triangle budget before UV generation");
        double lattice_volume = 0;
        std::map<std::pair<uint32_t, uint32_t>, int> lattice_edges;
        for (std::size_t i = 0; i < repaired_lattice.indices.size(); i += 3) {
            auto a = repaired_lattice.indices[i], b = repaired_lattice.indices[i + 1],
                 c = repaired_lattice.indices[i + 2];
            lattice_volume +=
                dot(repaired_lattice.vertices[a].position,
                    cross(repaired_lattice.vertices[b].position, repaired_lattice.vertices[c].position)) /
                6.;
            for (auto edge : {std::minmax(a, b), std::minmax(b, c), std::minmax(c, a)})
                lattice_edges[edge]++;
        }
        write_obj(temporary / "repaired-lattice.obj", repaired_lattice);
        {
            std::ofstream triangles(temporary / "repaired-lattice.obj", std::ios::app);
            for (std::size_t i = 0; i < repaired_lattice.indices.size(); i += 3)
                triangles << "f " << repaired_lattice.indices[i] + 1 << ' '
                          << repaired_lattice.indices[i + 1] + 1 << ' '
                          << repaired_lattice.indices[i + 2] + 1 << '\n';
        }
        require(lattice_volume > .5 && lattice_volume < .8 &&
                    std::all_of(lattice_edges.begin(), lattice_edges.end(),
                                [](auto &edge) { return edge.second == 2; }),
                "Surface repair retains the outer solid, orientation and closed topology: volume=" +
                    std::to_string(lattice_volume) + ", bad_edges=" +
                    std::to_string(std::count_if(lattice_edges.begin(), lattice_edges.end(),
                                                [](auto &edge) { return edge.second != 2; })) + ", " +
                    repaired_lattice.processing.dump());
        auto volume_with_unused = cube;
        volume_with_unused.coords.push_back({4, 4, 4});
        volume_with_unused.values.insert(volume_with_unused.values.end(), {0, 0, 0, 1, 1, 1, 1});
        auto compact = extract_mesh(volume_with_unused, 8);
        require(compact.vertices.size() == 8 && compact.indices.size() == 36 && compact.quads.size() == 6,
                "Interior cells without surface faces are removed before UV and OBJ export");
        auto obj = temporary / "cube.obj";
        write_obj(obj, mesh);
        require(fs::file_size(obj) > 0, "Quad OBJ written");
        Sparse materials;
        materials.width = 6;
        for (auto &coord : cube.coords) {
            materials.coords.push_back(coord);
            materials.values.insert(materials.values.end(), {.4f, -.4f, 0.f, -1.f, .6f, 1.f});
        }
        bake_material(mesh, materials, 2, 64, {});
        bool pbr_layout = false;
        for (std::size_t pixel = 0; pixel < mesh.base_color.rgba.size(); pixel += 4)
            if (mesh.base_color.rgba[pixel + 3]) {
                pbr_layout = true;
                if (std::abs(int(mesh.metallic_roughness.rgba[pixel + 1]) - 204) > 1 ||
                    mesh.metallic_roughness.rgba[pixel + 2] != 0)
                    throw std::runtime_error(
                        "TRELLIS.2 roughness channel or zero-metalness mapping is wrong");
            }
        require(pbr_layout, "TRELLIS.2 channel 4 maps to glTF roughness independently of metallic channel 3");
        auto glb = temporary / "cube.glb";
        write_glb(glb, mesh);
        auto reopened = read_glb(glb);
        require(reopened.indices == mesh.indices, "GLB triangle roundtrip");
        require(reopened.vertices.size() == mesh.vertices.size(), "GLB vertex roundtrip");
        require(reopened.base_color.width == 64, "Embedded PNG texture roundtrip");
        fs::create_directories(path(argv[1]) / "data/reports");
        fs::copy_file(glb, path(argv[1]) / "data/reports/test-only-dual-grid.glb",
                      fs::copy_options::overwrite_existing);
        auto descriptor = Json{
            {"args",
             {{"shape_slat_normalization", {{"mean", Floats(32, 0.f)}, {"std", Floats(32, 1.f)}}},
              {"tex_slat_normalization", {{"mean", Floats(32, 0.f)}, {"std", Floats(32, 1.f)}}},
              {"sparse_structure_sampler", {{"params", {{"guidance_strength", 1.f}, {"rescale_t", 1.f}}}}},
              {"shape_slat_sampler", {{"params", {{"guidance_strength", 1.f}, {"rescale_t", 1.f}}}}},
              {"tex_slat_sampler", {{"params", {{"guidance_strength", 1.f}, {"rescale_t", 1.f}}}}}}}};
        write_json(temporary / "pipeline.json", descriptor);
        Config config;
        config.scratch = temporary / "scratch";
        config.descriptor = temporary / "pipeline.json";
        fs::create_directories(config.scratch);
        for (auto name :
             {"birefnet_hr", "dinov3", "structure", "structure_flow", "shape_512", "texture_512"}) {
            auto weights = temporary / (std::string(name) + ".safetensors");
            std::ofstream(weights) << "protocol fixture";
            config.stages[name] = {fixture, weights};
        }
        for (auto name : {"shape_decode", "texture_decode"}) {
            auto dir = temporary / name;
            fs::create_directories(dir);
            write_json(dir / "manifest.json", {{"profile", name}});
            for (int level = 0; level < 5; level++)
                for (auto phase : {"pre", "post"})
                    if (!(level == 4 && std::string(phase) == "post"))
                        std::ofstream(dir / (std::to_string(level) + "-" + phase + ".safetensors"))
                            << "fixture";
            config.stages[name] = {fixture, dir};
        }
        auto affine_weights = temporary / "affine.safetensors";
        std::ofstream(affine_weights) << "fixture";
        RunContext affine_context{config,
                                  temporary / "affine-work",
                                  {},
                                  [](float, const std::string &) {},
                                  [](const std::string &) {}};
        fs::create_directories(affine_context.workspace);
        affine_context.config.stages.at("shape_512").weights = affine_weights;
        std::mt19937 actual_rng(123), expected_rng(123);
        Floats expected(32);
        std::normal_distribution<float> gaussian;
        for (auto &v : expected)
            v = gaussian(expected_rng);
        auto time = [](int step) {
            float t = 1.f - float(step) / 3;
            return 2 * t / (1 + t);
        };
        for (int step = 0; step < 3; step++) {
            float t = time(step), dt = t - time(step + 1);
            for (auto &v : expected)
                v -= dt * (.1f * v + .006f + .001f * t);
        }
        Floats actual;
        {
            Flow flow(affine_context, "shape_512", "shape", 1, 1, 32);
            actual = sample_euler(flow, {{0, 0, 0}}, {Floats(1024, .3f)}, {}, 32, 3, 2, 2, {0, 1}, 0,
                                  actual_rng, affine_context, "affine", 0, 100);
        }
        for (std::size_t i = 0; i < actual.size(); i++)
            require(std::abs(actual[i] - expected[i]) < 1e-6f,
                    "Euler, CFG and shifted timesteps match the independent affine solution");
        auto variance_weights = temporary / "affine-variance.safetensors";
        std::ofstream(variance_weights) << "fixture";
        affine_context.config.stages.at("shape_512").weights = variance_weights;
        std::mt19937 unconditional_rng(124), unconditional_reference_rng(124);
        std::normal_distribution<float> unconditional_noise;
        Floats unconditional_expected(32);
        for (auto &v : unconditional_expected)
            v = unconditional_noise(unconditional_reference_rng);
        for (int step = 0; step < 3; step++)
            for (auto &v : unconditional_expected)
                v -= (time(step) - time(step + 1)) * (.1f * v + .001f * time(step));
        {
            Flow flow(affine_context, "shape_512", "shape", 1, 1, 32);
            actual = sample_euler(flow, {{0, 0, 0}}, {Floats(1024, 1.2f)}, {}, 32, 3, 0, 2, {0, 1}, .8f,
                                  unconditional_rng, affine_context, "unconditional", 0, 100);
        }
        bool unconditional_equal = true;
        for (std::size_t i = 0; i < actual.size(); i++)
            unconditional_equal &= std::abs(actual[i] - unconditional_expected[i]) < 1e-6f;
        require(unconditional_equal, "Zero guidance bypasses positive prediction and CFG rescaling");
        config.validate("draft");
        auto round = Config::from_json(config.json(), temporary);
        require(round.stages.size() == 8, "Runtime config roundtrip");
        config.stages["shape_1024"] = config.stages.at("shape_512");
        config.stages["texture_1024"] = config.stages.at("texture_512");
        fails([&] { config.validate("max"); }, "UnsupportedRecipe");
        auto root = temporary / "product";
        fs::create_directories(root / "app/schemas");
        for (auto name : {"request.schema.json", "job.schema.json"})
            fs::copy_file(path(argv[1]) / "app/schemas" / name, root / "app/schemas" / name);
        config.retain_decoded_checkpoint = true;
        write_json(root / "data/settings/zml-runtime.json", config.json());
        RunContext preparation{config,
                               temporary / "prepare-work",
                               {},
                               [](float, const std::string &) {},
                               [](const std::string &) {}};
        fs::create_directories(preparation.workspace);
        auto raw = temporary / "original.safetensors";
        {
            std::string header =
                Json{{"weight",
                      {{"dtype", "F16"}, {"shape", Json::array({2})}, {"data_offsets", Json::array({0, 4})}}}}
                    .dump();
            while (header.size() % 8)
                header += ' ';
            uint64_t length = header.size();
            uint16_t tensor[2] = {0x3e00, 0xc000};
            std::ofstream out(raw, std::ios::binary);
            out.write(reinterpret_cast<char *>(&length), 8);
            out.write(header.data(), header.size());
            out.write(reinterpret_cast<char *>(tensor), 4);
        }
        auto prepared = temporary / "native-structure.safetensors";
        auto receipt = prepare_checkpoint(preparation, "structure", raw, {}, prepared);
        require(receipt["nativePreparation"] == true, "Native SafeTensors preparation");
        {
            std::ifstream input(prepared, std::ios::binary);
            uint64_t length;
            input.read(reinterpret_cast<char *>(&length), 8);
            std::string header(length, '\0');
            input.read(header.data(), length);
            auto json = Json::parse(header);
            float values[2];
            input.read(reinterpret_cast<char *>(values), 8);
            require(json["weight"]["dtype"] == "F32" && values[0] == 1.5f && values[1] == -2.f,
                    "Exact native FP16 to FP32 conversion");
        }
        fails([&] { prepare_checkpoint(preparation, "structure", raw, {}, prepared); }, "DestinationExists");
        auto fp8_raw = temporary / "flow-fp8.safetensors";
        {
            auto header =
                Json{{"linear.weight", {{"dtype", "F8_E4M3"}, {"shape", {2, 2}}, {"data_offsets", {0, 4}}}},
                     {"qnorm.gamma", {{"dtype", "F8_E4M3"}, {"shape", {2, 2}}, {"data_offsets", {4, 8}}}}}
                    .dump();
            while (header.size() % 8)
                header += ' ';
            uint64_t length = header.size();
            unsigned char bytes[] = {56, 64, 184, 0, 56, 64, 184, 0};
            std::ofstream out(fp8_raw, std::ios::binary);
            out.write(reinterpret_cast<char *>(&length), 8);
            out.write(header.data(), header.size());
            out.write(reinterpret_cast<char *>(bytes), 8);
        }
        auto fp8_prepared = temporary / "prepared-flow.safetensors";
        prepare_checkpoint(preparation, "structure_flow", fp8_raw,
                           path(argv[1]) / "app/model-metadata/structure_flow.json", fp8_prepared);
        {
            std::ifstream input(fp8_prepared, std::ios::binary);
            uint64_t length;
            input.read(reinterpret_cast<char *>(&length), 8);
            std::string header(length, '\0');
            input.read(header.data(), length);
            auto saved = Json::parse(header);
            require(saved["linear.weight"]["dtype"] == "F8_E4M3",
                    "Flow linear matrix retains exact FP8 storage");
            require(saved["qnorm.gamma"]["dtype"] == "F32", "Rank-two flow normalization widens to FP32");
            input.seekg(std::streamoff(8 + length + 4));
            float gamma[4];
            input.read(reinterpret_cast<char *>(gamma), sizeof(gamma));
            require(gamma[0] == 1 && gamma[1] == 2 && gamma[2] == -1 && gamma[3] == 0,
                    "Flow normalization uses exact E4M3 values");
        }
        fs::copy_file(path(argv[1]) / "app/CMakeLists.txt", root / "app/CMakeLists.txt");
        // Fixture tensors occupy MiB, not the multi-GiB resident trained networks.
        // OS quotas and the actual free-RAM reserve watcher remain active.
        Runtime runtime(root, GenerationMemory{128 * 1024 * 1024});
        auto actor = "alice", other = "bob";
        fails([&] { Runtime duplicate(root); }, "Busy");
        auto session = runtime.session(actor, false), temporary_session = runtime.session(actor, true);
        auto invalid =
            runtime.submit(actor, session, "generate", {{"image", utf8(temporary / "missing.png")}});
        auto failed_input = wait(runtime, actor, invalid);
        require(failed_input["state"] == "Failed", "Missing image fails honestly");
        fails(
            [&] {
                runtime.request(
                    actor, "ExportJob",
                    {{"jobId", invalid.at("jobId")}, {"destination", utf8(temporary / "failed-export")}});
            },
            failed_input.at("error").at("code"));
        fails([&] { runtime.job(other, invalid.at("jobId")); }, "AccessDenied");
        fails([&] { runtime.cancel(other, invalid.at("jobId")); }, "AccessDenied");
        fails([&] { runtime.submit(other, session, "diagnose", Json::object()); }, "AccessDenied");
        fails([&] { runtime.submit(actor, session, "generate", {{"image", "x"}, {"unexpected", true}}); },
              "InvalidParameters");
        auto inspection = runtime.submit(actor, session, "diagnose", {{"tier", "draft"}});
        require(wait(runtime, actor, inspection)["outputs"]["ready"] == true,
                "Diagnostic inspects actual configured files");
        // Real image decode, native samplers, process pipes, both staged VAEs, UV bake and GLB export.
        Image photo{32, 32, std::vector<unsigned char>(32 * 32 * 4, 255)};
        auto bytes = png(photo);
        auto source = temporary / path("photo espace é.png");
        {
            std::ofstream out(source, std::ios::binary);
            out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
        }
        auto private_image = path(inspection.at("workspace")) / "outputs/private-image.png";
        fs::create_directories(private_image.parent_path());
        fs::copy_file(source, private_image);
        auto bob_session = runtime.session(other, false);
        auto denied_import = runtime.submit(other, bob_session, "generate",
                                            {{"image", utf8(private_image)},
                                             {"texture_size", 64},
                                             {"steps_structure", 1},
                                             {"steps_shape", 1},
                                             {"steps_texture", 1}});
        auto denied = wait(runtime, other, denied_import);
        require(denied["state"] == "Failed" && denied["error"]["code"] == "AccessDenied",
                "Absolute paths preserve private-job ownership");
        auto generation = runtime.submit(actor, temporary_session, "generate",
                                         {{"image", utf8(source)},
                                          {"seed", 42},
                                          {"steps_structure", 1},
                                          {"steps_shape", 1},
                                          {"steps_texture", 1},
                                          {"texture_size", 64},
                                          {"fill_holes", false},
                                          {"export_quads", true}});
        auto completed = wait(runtime, actor, generation);
        if (completed["state"] != "Completed")
            throw std::runtime_error(completed.dump(2));
        auto generated = path(completed["outputs"]["mesh_file"]);
        require(fs::is_regular_file(generated), "Native protocol generation produces a GLB");
        require(read_glb(generated).indices.size() > 0, "Generated mesh reopens");
        auto latent_checkpoint = path(completed["workspace"]) / "validation-latents/checkpoint.json";
        auto decoded_checkpoint = path(completed["workspace"]) / "validation-decoded/checkpoint.json";
        require(read_json(latent_checkpoint).at("shape").at("width") == 32 &&
                    read_json(decoded_checkpoint).at("shape").at("width") == 7,
                "Private restart checkpoints preserve sampled latents and decoded fields");
        if (argc == 4) {
            cymcp::ProcessOptions resume;
            resume.executable = path(argv[3]);
            resume.arguments = {utf8(latent_checkpoint), utf8(temporary / "resumed.glb"), "50000",
                                utf8(root / "data/settings/zml-runtime.json")};
            cymcp::Process process(resume);
            process.close_input();
            cymcp::ProcessLine line;
            std::string errors;
            while (process.next(line))
                if (line.stderr_stream)
                    errors += line.text + '\n';
            if (process.wait())
                throw std::runtime_error("Native checkpoint replay failed: " + errors);
            require(!read_glb(temporary / "resumed.glb").indices.empty(),
                    "Latent checkpoint replays VAE, geometry and material export natively");
        }
        require(completed["outputs"]["latent_cells"] == 1,
                "512 recipe pools occupancy to its 32-cubed latent grid");
        auto standard_generation = runtime.submit(actor, session, "generate",
                                                  {{"image", utf8(source)},
                                                   {"tier", "standard"},
                                                   {"seed", 42},
                                                   {"steps_structure", 1},
                                                   {"steps_shape", 1},
                                                   {"steps_texture", 1},
                                                   {"texture_size", 64},
                                                   {"fill_holes", false}});
        auto standard_completed = wait(runtime, actor, standard_generation);
        if (standard_completed["state"] != "Completed")
            throw std::runtime_error(standard_completed.dump(2));
        require(standard_completed["outputs"]["resolution"] == 1024 &&
                    standard_completed["outputs"]["latent_cells"] == 8,
                "1024 recipe preserves the 64-cubed occupancy grid");
        require(completed["outputs"]["placements"].size() >= 20, "Every probe and flow placement checked");
        require(fs::is_regular_file(path(completed["outputs"]["quad_obj"])), "Companion quad OBJ exists");
        require(!fs::exists(path(completed["workspace"]) / "inputs"),
                "Private input copies removed after worker termination");
        require(fs::exists(source), "External source preserved");
        auto exported =
            runtime.request(actor, "ExportJob",
                            {{"jobId", completed["jobId"]}, {"destination", utf8(temporary / "exports")}});
        auto exported_glb = path(exported["outputs"]["mesh_file"]);
        runtime.request(actor, "FinishTask", {{"sessionId", temporary_session}});
        require(!fs::exists(generated), "AI task deletes its private output");
        require(fs::exists(exported_glb), "Explicit export survives task cleanup");
        // Cancellation while a native child is silent must stop the child before cleanup.
        config.stages.at("structure_flow").weights = temporary / "slow.safetensors";
        std::ofstream(config.stages.at("structure_flow").weights) << "fixture";
        write_json(root / "data/settings/zml-runtime.json", config.json());
        auto cancelled = runtime.submit(
            actor, session, "generate",
            {{"image", utf8(source)}, {"seed", 42}, {"steps_structure", 1}, {"texture_size", 64}});
        bool child_started = false;
        auto deadline = cymcp::Clock::now() + std::chrono::seconds(10);
        while (cymcp::Clock::now() < deadline) {
            auto log = path(cancelled["workspace"]) / "logs/worker.log";
            if (fs::is_regular_file(log)) {
                std::ifstream input(log);
                std::string content((std::istreambuf_iterator<char>(input)), {});
                if (content.find("SLOW_FIXTURE_STARTED") != std::string::npos) {
                    child_started = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        require(child_started, "Cancellation fixture child actually started");
        auto cancellation_began = cymcp::Clock::now();
        runtime.cancel(actor, cancelled["jobId"]);
        auto cancelled_result = wait(runtime, actor, cancelled);
        require(cancelled_result["state"] == "Cancelled", "Native subprocess cancellation");
        require(std::chrono::duration<double>(cymcp::Clock::now() - cancellation_began).count() < 5,
                "Silent child cancellation is bounded");
        require(!fs::exists(path(cancelled_result["workspace"]) / "inputs"),
                "Cancelled snapshots cleaned after child termination");
        auto schemas = runtime.host({{"method", "$schemas"}});
        require(schemas.contains("result"), "Native Core schema contracts supplied");
        cymcp::check_schema(schemas["result"]["job"]);
        cytools::Communication communication([&](const Json &request) { return runtime.host(request); });
        auto description = communication.dispatch(
            {{"protocolVersion", "1.0"}, {"id", 1}, {"method", "DescribeTool"}, {"params", Json::object()}});
        require(description["result"]["id"] == "cy.tool.localmeshzml", "Real CyToolsCore C++ dispatch");
        auto port = communication.start_http(0, "free");
        auto url = "http://127.0.0.1:" + std::to_string(port);
        cymcp::HttpRequest announcement;
        announcement.url = url + "/.well-known/cymcp";
        auto advertised = cymcp::HttpClient().perform(announcement);
        require(advertised.status == 200 && advertised.body.find("LocalMeshZML") != std::string::npos,
                "Actual native MCP discovery endpoint");
        {
            cymcp::McpClient client(url + "/mcp");
            client.connect();
            auto tools = client.list_tools();
            require(tools.dump().find("op_generate") != std::string::npos, "Actual HTTP MCP catalogue");
            auto reply = client.call_tool("op_diagnose", {{"parameters", {{"tier", "draft"}}}});
            auto job = reply.at("structuredContent").at("result");
            require(job.contains("jobId"), "Actual MCP operation creates an asynchronous job");
            client.call_tool("cy_finish_task", Json::object());
        }
        communication.stop_http();
#ifdef _WIN32
        auto executable = fixture.parent_path() / "LocalMeshZML.exe";
#else
        auto executable = fixture.parent_path() / "LocalMeshZML";
#endif
        {
            auto stdio_root = temporary / "stdio-product";
            fs::create_directories(stdio_root / "app/schemas");
            for (auto name : {"request.schema.json", "job.schema.json"})
                fs::copy_file(root / "app/schemas" / name, stdio_root / "app/schemas" / name);
            fs::copy_file(root / "app/CMakeLists.txt", stdio_root / "app/CMakeLists.txt");
            cymcp::ProcessOptions options;
            options.executable = executable;
            options.arguments = {"--root", utf8(stdio_root), "--mcp"};
            cymcp::McpClient client(options);
            client.connect();
            require(client.list_tools().dump().find("op_prepare_stage") != std::string::npos,
                    "Actual native stdio MCP catalogue");
        }
        runtime.close();
        std::cout << checks
                  << " native checks passed. Neural outputs use a deterministic protocol fixture; no "
                     "numerical parity claim.\n";
        fs::remove_all(temporary);
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << "\nArtifacts: " << utf8(temporary) << '\n';
        return 1;
    }
}
