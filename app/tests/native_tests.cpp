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
    if (argc != 3)
        return 2;
    fs::path temporary = fs::temp_directory_path() / ("localmesh-native-test-" + identifier());
    try {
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
        auto fixture = fs::absolute(path(argv[2]));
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
        auto obj = temporary / "cube.obj";
        write_obj(obj, mesh);
        require(fs::file_size(obj) > 0, "Quad OBJ written");
        Sparse materials;
        materials.width = 6;
        for (auto &coord : cube.coords) {
            materials.coords.push_back(coord);
            materials.values.insert(materials.values.end(), {.4f, -.4f, 0.f, 0.f, 0.f, 1.f});
        }
        bake_material(mesh, materials, 2, 64, {});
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
        Runtime runtime(root);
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
