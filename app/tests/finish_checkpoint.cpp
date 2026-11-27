// Developer validation executable; excluded from production archives.
#include <chrono>
#include <cmath>
#include <iostream>
#include <localmesh/native.hpp>
using namespace lm;
int main(int argc, char **argv) {
    if (argc < 3 || argc > 5) {
        std::cerr << "Usage: localmesh_finish_checkpoint CHECKPOINT_JSON OUTPUT_GLB [TARGET_FACES] "
                     "[RUNTIME_JSON]\n";
        return 2;
    }
    try {
        background_policy();
        auto manifest_path = fs::absolute(path(argv[1]));
        auto j = read_json(manifest_path);
        bool latent = j.at("format") == "localmesh-latent-validation-v1";
        if (!latent && j.at("format") != "localmesh-decoded-validation-v1")
            throw std::runtime_error("Unsupported checkpoint format");
        if (latent && argc != 5)
            throw std::runtime_error("Latent checkpoints need an explicit runtime configuration");
        auto load = [&](const std::string &name) {
            Sparse s;
            auto rows = j.at(name).at("rows").get<std::size_t>();
            s.width = j.at(name).at("width").get<std::size_t>();
            if (!rows || rows > (latent ? 65536u : 16777216u) ||
                (latent ? s.width != 32 : (s.width > 7 || s.width < 6)))
                throw std::runtime_error("Invalid sparse checkpoint dimensions");
            auto coords = read_floats(manifest_path.parent_path() / (name + "-coords.f32"), rows * 3);
            s.coords.resize(rows);
            for (std::size_t i = 0; i < rows; i++)
                for (int axis = 0; axis < 3; axis++) {
                    auto f = coords[i * 3 + axis];
                    if (f < 0 || f >= 2048 || f != std::floor(f))
                        throw std::runtime_error("Invalid sparse coordinate");
                    s.coords[i][axis] = int(f);
                }
            s.values = read_floats(manifest_path.parent_path() / (name + "-values.f32"), rows * s.width);
            return s;
        };
        auto began = std::chrono::steady_clock::now();
        auto shape = load("shape"), texture = load("texture");
        RunContext context;
        auto output = fs::absolute(path(argv[2]));
        fs::create_directories(output.parent_path());
        context.workspace = output.parent_path() / ("resume-" + identifier());
        cymcp::private_directory(context.workspace);
        context.progress = [](float percent, const std::string &step) {
            std::cout << percent << "% " << step << '\n' << std::flush;
        };
        context.log = [&](const std::string &line) {
            std::ofstream log(context.workspace / "workers.log", std::ios::app);
            log << line << '\n';
        };
        MemoryWatch memory(context.cancel);
        auto placements = j.value("placements", Json::array());
        if (latent) {
            auto runtime_file = fs::absolute(path(argv[4]));
            context.config = Config::from_json(read_json(runtime_file), runtime_file.parent_path());
            context.config.validate(j.value("tier", "draft"));
            auto [decoded, guides] = decode_vae(context, shape, "shape_decode");
            auto [materials, unused] = decode_vae(context, texture, "texture_decode", &guides);
            shape = std::move(decoded);
            texture = std::move(materials);
            for (auto &placement : context.placements)
                placements.push_back(placement);
            Json saved = j;
            saved["format"] = "localmesh-decoded-validation-v1";
            saved["placements"] = placements;
            for (auto item : {std::pair{"shape", &shape}, std::pair{"texture", &texture}}) {
                Floats coordinates;
                coordinates.reserve(item.second->coords.size() * 3);
                for (auto &coord : item.second->coords)
                    for (auto axis : coord)
                        coordinates.push_back(float(axis));
                auto stem = std::string("validation-decoded/") + item.first;
                write_floats(context.file(stem + "-coords.f32"), coordinates);
                write_floats(context.file(stem + "-values.f32"), item.second->values);
                saved[item.first] = {{"rows", item.second->coords.size()}, {"width", item.second->width}};
            }
            write_json(context.file("validation-decoded/checkpoint.json"), saved);
        }
        auto mesh = extract_mesh(shape, j.at("resolution"));
        auto source_faces = mesh.indices.size() / 3;
        auto obj = fs::absolute(path(argv[2]));
        obj.replace_extension(".obj");
        auto quads = mesh;
        for (auto &v : quads.vertices)
            v.position = {v.position.x, v.position.z, -v.position.y};
        write_obj(obj, quads);
        std::cout << "Extracted " << source_faces << " triangles\n" << std::flush;
        simplify_mesh(mesh, argc >= 4 ? std::stoi(argv[3]) : j.value("target_faces", 50000), context.cancel,
                      context.progress);
        std::cout << "Reduced to " << mesh.indices.size() / 3 << " triangles\n" << std::flush;
        bake_material(mesh, texture, j.at("resolution"), j.at("texture_size"), context.cancel,
                      context.progress);
        write_glb(output, mesh);
        auto report = output;
        report.replace_extension(".json");
        write_json(report, {{"mesh_file", utf8(output)},
                            {"quad_obj", utf8(obj)},
                            {"source_faces", source_faces},
                            {"geometry_processing", mesh.processing},
                            {"faces", mesh.indices.size() / 3},
                            {"vertices", mesh.vertices.size()},
                            {"seed", j.value("seed", 0u)},
                            {"placements", placements},
                            {"input_sha256", j.value("input_sha256", "")},
                            {"origin_os", j.value("origin_os", "unspecified")},
#ifdef _WIN32
                            {"finishing_os", "windows"},
#else
                            {"finishing_os", "linux"},
#endif
                            {"seconds",
                             std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count()},
                            {"source", utf8(manifest_path)}});
        memory.stop();
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
