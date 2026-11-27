// Real-checkpoint integration utility. Not a fixture and not included in releases.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <localmesh/native.hpp>
#include <numeric>
using namespace lm;
int main(int argc, char **argv) {
    if (argc < 3 || argc > 4) {
        std::cerr << "Usage: localmesh_real_models RUNTIME_JSON OUTPUT_DIRECTORY [STAGE_PREFIX]\n";
        return 2;
    }
    fs::path output = fs::absolute(path(argv[2]));
    Json report = {{"realCheckpoints", true}, {"tests", Json::array()}};
    try {
        background_policy();
        fs::create_directories(output);
        auto config_file = fs::absolute(path(argv[1]));
        RunContext c;
        c.config = Config::from_json(read_json(config_file), config_file.parent_path());
        c.config.validate("draft");
        c.workspace = output / ("work-" + identifier());
        fs::create_directories(c.workspace);
        std::ofstream log(output / "workers.log", std::ios::app);
        c.log = [&](const std::string &s) { log << s << '\n' << std::flush; };
        std::string prefix = argc == 4 ? argv[3] : "";
        auto pattern = [](std::size_t size) {
            Floats values(size);
            for (std::size_t i = 0; i < size; i++)
                values[i] = .01f * (int(i % 17) - 8);
            return values;
        };
        auto record = [&](const std::string &name, const std::function<Floats()> &run) {
            if (!name.starts_with(prefix))
                return;
            std::cout << "Running " << name << '\n' << std::flush;
            auto start = std::chrono::steady_clock::now();
            auto values = run();
            double sum = 0, square = 0;
            for (auto f : values) {
                if (!std::isfinite(f))
                    throw std::runtime_error("Non-finite actual model output");
                sum += f;
                square += double(f) * f;
            }
            if (values.empty())
                throw std::runtime_error("Empty actual model output");
            auto file = output / (name + ".f32");
            write_floats(file, values);
            report["tests"].push_back(
                {{"stage", name},
                 {"values", values.size()},
                 {"min", *std::min_element(values.begin(), values.end())},
                 {"max", *std::max_element(values.begin(), values.end())},
                 {"mean", sum / values.size()},
                 {"rms", std::sqrt(square / values.size())},
                 {"seconds", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()},
                 {"sha256", cymcp::sha256_file(file)}});
            report["placements"] = c.placements;
            write_json(output / "real-models.json", report);
            std::cout << "Passed " << name << '\n' << std::flush;
        };
        record("birefnet_hr", [&] {
            return c.execute(
                "birefnet_hr", {pattern(3 * 64 * 64)},
                [&](const Stage &s, const std::vector<fs::path> &in, const fs::path &out) {
                    return std::vector<std::string>{c.config.backend, utf8(s.weights), "64", "64",
                                                    utf8(in[0]),      utf8(out),       "1",  "--staged"};
                },
                64 * 64);
        });
        record("dinov3", [&] {
            return c.execute(
                "dinov3", {pattern(3 * 16 * 16)},
                [&](const Stage &s, const std::vector<fs::path> &in, const fs::path &out) {
                    return std::vector<std::string>{c.config.backend, utf8(s.weights), "16", "16",
                                                    utf8(in[0]),      utf8(out)};
                },
                6 * 1024);
        });
        record("structure", [&] {
            return c.execute(
                "structure", {pattern(8)},
                [&](const Stage &s, const std::vector<fs::path> &in, const fs::path &out) {
                    return std::vector<std::string>{
                        "decode", "official", c.config.backend, utf8(s.weights), "1",
                        "1",      "1",        utf8(in[0]),      utf8(out),       "1"};
                },
                64);
        });
        for (auto profile : {"structure", "shape", "texture"}) {
            std::string p = profile;
            auto key = p == "structure" ? "structure_flow" : p + "_512";
            record(key, [&] {
                Flow flow(c, key, p, 1, 1, p == "structure" ? 8 : 32);
                return flow.predict(pattern(p == "structure" ? 8
                                            : p == "shape"   ? 32
                                                             : 64),
                                    {0, 0, 0}, .5f, pattern(1024), {0});
            });
        }
        const std::size_t rows = 513;
        std::vector<Coord> coordinates;
        for (std::size_t i = 0; i < rows; i++)
            coordinates.push_back({int(i), 0, 0});
        auto neighbors = neighbor_indices(coordinates);
        std::array<std::size_t, 5> widths = {1024, 512, 256, 128, 64};
        for (std::string key : {"shape_decode", "texture_decode"})
            for (int level = 0; level < 5; level++)
                for (std::string phase : {"pre", "post"}) {
                    if (level == 4 && phase == "post")
                        continue;
                    auto input_width = phase == "post" ? widths[level + 1] + widths[level] / 8
                                       : level         ? widths[level]
                                                       : 32;
                    auto output_width = phase == "post" ? widths[level + 1]
                                        : level == 4    ? (key == "shape_decode" ? 7 : 6)
                                                        : widths[level] + widths[level + 1] * 8 +
                                                           (key == "shape_decode" ? 8 : 0);
                    record(key + "_" + std::to_string(level) + "_" + phase, [&] {
                        Floats input(rows * (input_width + 27));
                        auto values = pattern(rows * input_width);
                        for (std::size_t i = 0; i < rows; i++) {
                            std::copy_n(values.data() + i * input_width, input_width,
                                        input.data() + i * (input_width + 27));
                            std::copy_n(neighbors.data() + i * 27, 27,
                                        input.data() + i * (input_width + 27) + input_width);
                        }
                        return c.execute(
                            key, {std::move(input)},
                            [&](const Stage &s, const std::vector<fs::path> &in, const fs::path &out) {
                                return std::vector<std::string>{
                                    "infer",
                                    key,
                                    std::to_string(level),
                                    phase,
                                    c.config.backend,
                                    utf8(s.weights / (std::to_string(level) + "-" + phase + ".safetensors")),
                                    std::to_string(rows),
                                    utf8(in[0]),
                                    utf8(out)};
                            },
                            rows * output_width);
                    });
                }
        if (report["tests"].empty())
            throw std::runtime_error("No stage matched the requested prefix");
        report["success"] = true;
        report["placements"] = c.placements;
        write_json(output / "real-models.json", report);
        fs::remove_all(c.workspace);
        return 0;
    } catch (const std::exception &e) {
        report["success"] = false;
        report["error"] = e.what();
        if (fs::exists(output))
            write_json(output / "real-models.json", report);
        std::cerr << e.what() << '\n';
        return 1;
    }
}
