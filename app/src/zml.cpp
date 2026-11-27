// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cmath>
#include <cstring>
#include <localmesh/native.hpp>
#include <regex>
#include <set>

namespace lm {
Config Config::from_json(const Json &j, const fs::path &base) {
    Config c;
    c.backend = j.value("backend", "cpu");
    c.pjrt = j.value("pjrt", "cpu");
    c.device = j.value("device", "cpu:0");
    auto resolve = [&](const std::string &s) {
        auto p = path(s);
        return p.is_absolute() ? p : fs::absolute(base / p);
    };
    c.scratch = resolve(j.value("scratch", "../data/scratch"));
    c.descriptor = resolve(j.value("pipeline_descriptor", "../data/models/TRELLIS.2-4B/pipeline.json"));
    c.max_sparse_rows = j.value("max_sparse_rows", 49152u);
    c.max_decoded_rows = j.value("max_decoded_rows", 8000000u);
    c.retain_decoded_checkpoint = j.value("retain_decoded_checkpoint", false);
    auto stages = j.value("stages", Json::object());
    for (auto &[key, value] : stages.items()) {
        auto probe = resolve(value.at("probe"));
#ifdef _WIN32
        if (probe.extension().empty())
            probe += ".exe";
#endif
        c.stages[key] = {probe, resolve(value.at("weights"))};
    }
    c.environment = j.value("environment", std::map<std::string, std::string>{});
#ifdef _WIN32
    auto platform_environment = j.value("windows_environment", std::map<std::string, std::string>{});
#else
    auto platform_environment = j.value("linux_environment", std::map<std::string, std::string>{});
#endif
    for (auto &[key, value] : platform_environment)
        c.environment[key] = value;
    for (auto key : {"ZML_CPU_PJRT_DLL", "ZML_CUDA_PJRT_DLL", "ZML_ROCM_PJRT_DLL", "ZML_VULKAN_PJRT_DLL",
                     "IREE_PJRT_COMPILER_LIB_PATH", "IREE_LLVM_EMBEDDED_LINKER_PATH"}) {
        auto found = c.environment.find(key);
        if (found != c.environment.end() && !found->second.empty())
            found->second = utf8(resolve(found->second));
    }
    return c;
}
Json Config::json() const {
    Json j = {{"format", "localmesh-zml-native-runtime"},
              {"schemaVersion", 1},
              {"backend", backend},
              {"pjrt", pjrt},
              {"device", device},
              {"scratch", utf8(scratch)},
              {"pipeline_descriptor", utf8(descriptor)},
              {"max_sparse_rows", max_sparse_rows},
              {"max_decoded_rows", max_decoded_rows},
              {"retain_decoded_checkpoint", retain_decoded_checkpoint},
              {"environment", environment},
              {"stages", Json::object()}};
    for (auto &[k, s] : stages)
        j["stages"][k] = {{"probe", utf8(s.probe)}, {"weights", utf8(s.weights)}};
    return j;
}
void Config::validate(const std::string &tier) const {
    if (tier != "draft" && tier != "standard" && tier != "high")
        throw cymcp::Error(
            "UnsupportedRecipe",
            "Native recipes currently implement draft, standard and high; max/extreme need the cascade port");
    if (backend != "cpu" && backend != "cuda" && backend != "rocm" && backend != "vulkan")
        throw cymcp::Error("InvalidBackend", "Select cpu, cuda, rocm or vulkan");
    if (pjrt.empty() || device.empty())
        throw cymcp::Error("InvalidConfig", "Expected PJRT and device are required");
    if (!max_sparse_rows || max_sparse_rows > 65536 || !max_decoded_rows || max_decoded_rows > 16777216)
        throw cymcp::Error("InvalidConfig", "Invalid sparse row budget");
    if (!fs::is_regular_file(descriptor))
        throw cymcp::Error("MissingDescriptor",
                           "Select the original TRELLIS.2 pipeline descriptor: " + utf8(descriptor));
    std::vector<std::string> required = {"birefnet_hr",
                                         "dinov3",
                                         "structure",
                                         "structure_flow",
                                         "shape_decode",
                                         "texture_decode",
                                         tier == "draft" ? "shape_512" : "shape_1024",
                                         tier == "draft" ? "texture_512" : "texture_1024"};
    for (auto &key : required) {
        auto it = stages.find(key);
        if (it == stages.end())
            throw cymcp::Error("MissingZmlStage", "Missing ZML stage: " + key);
        auto &s = it->second;
        if (!fs::is_regular_file(s.probe))
            throw cymcp::Error("MissingZmlProbe", key + ": " + utf8(s.probe));
        bool vae = key == "shape_decode" || key == "texture_decode";
        if (vae) {
            auto m = read_json(s.weights / "manifest.json");
            if (m.at("profile") != key)
                throw cymcp::Error("InvalidWeights", "VAE profile mismatch: " + key);
            for (int i = 0; i < 5; i++)
                for (auto phase : {"pre", "post"})
                    if (!(i == 4 && std::string(phase) == "post") &&
                        !fs::is_regular_file(s.weights / (std::to_string(i) + "-" + phase + ".safetensors")))
                        throw cymcp::Error("MissingWeights", key + ": incomplete prepared VAE");
        } else if (!fs::is_regular_file(s.weights))
            throw cymcp::Error("MissingWeights", key + ": " + utf8(s.weights));
    }
    const std::set<std::string> allowed = {"ZML_CPU_PJRT_DLL",
                                           "ZML_CUDA_PJRT_DLL",
                                           "ZML_ROCM_PJRT_DLL",
                                           "ZML_VULKAN_PJRT_DLL",
                                           "IREE_PJRT_COMPILER_LIB_PATH",
                                           "IREE_PJRT_IREE_COMPILER_OPTIONS",
                                           "IREE_LLVM_EMBEDDED_LINKER_PATH",
                                           "IREE_PJRT_ROCM_TARGET",
                                           "HIP_VISIBLE_DEVICES",
                                           "CUDA_VISIBLE_DEVICES",
                                           "VK_DRIVER_FILES",
                                           "VK_ICD_FILENAMES",
                                           "XLA_FLAGS",
                                           "NVIDIA_TF32_OVERRIDE"};
    for (auto &[k, v] : environment)
        if (!allowed.contains(k))
            throw cymcp::Error("InvalidConfig", "Unsupported runtime environment key: " + k);
}
fs::path RunContext::file(const std::string &name) const {
    auto p = workspace / path(name);
    fs::create_directories(p.parent_path());
    return p;
}
void RunContext::verify_placement(const std::string &stage, const std::string &message) {
    static const std::regex expression(R"(backend=(\w+) pjrt=(\w+) device=([^\r\n]+?) shards=(\d+))");
    std::sregex_iterator found(message.begin(), message.end(), expression), end;
    if (found == end)
        throw cymcp::Error("PlacementUnverified", "No ZML placement record for " + stage);
    auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    };
    for (; found != end; ++found) {
        auto &m = *found;
        if (m[1] != config.backend || lower(m[2]) != lower(config.pjrt) ||
            lower(m[3]).find(lower(config.device)) == std::string::npos || m[4] != "1")
            throw cymcp::Error("UnexpectedPlacement", stage + ": " + m.str());
        placements.push_back({{"stage", stage},
                              {"backend", m[1].str()},
                              {"pjrt", m[2].str()},
                              {"device", m[3].str()},
                              {"shards", 1}});
    }
}
namespace {
cymcp::ProcessOptions options(RunContext &c, const fs::path &exe, std::vector<std::string> args) {
    background_policy();
    cymcp::ProcessOptions o;
    o.executable = exe;
    o.arguments = std::move(args);
    o.cwd = c.workspace;
    o.environment = c.config.environment;
    auto scratch = c.file("scratch/.keep").parent_path();
    for (auto key : {"TMPDIR", "TMP", "TEMP", "XDG_CACHE_HOME"})
        o.environment[key] = utf8(scratch);
    o.max_queue_bytes = 32 * 1024 * 1024;
    return o;
}
} // namespace
Floats
RunContext::execute(const std::string &name, std::vector<Floats> inputs,
                    const std::function<std::vector<std::string>(const Stage &, const std::vector<fs::path> &,
                                                                 const fs::path &)> &arguments,
                    std::size_t outputs) {
    check();
    auto &stage = config.stages.at(name);
    auto folder = file("tensors/" + identifier() + "/.keep").parent_path();
    std::vector<fs::path> paths;
    for (std::size_t i = 0; i < inputs.size(); i++) {
        paths.push_back(folder / (std::to_string(i) + ".f32"));
        write_floats(paths.back(), inputs[i]);
    }
    auto output = folder / "output.f32";
    // The worker reads private tensor files; release the potentially multi-GiB staging copy first.
    std::vector<Floats>().swap(inputs);
    cymcp::Process process(options(*this, stage.probe, arguments(stage, paths, output)),
                           cymcp::StdoutFormat::Binary);
    process.close_input();
    cymcp::ProcessLine line;
    std::string diagnostics, prefix;
    while (process.next(line, cancel)) {
        if (line.stderr_stream) {
            if (prefix.size() < 16000)
                prefix += line.text.substr(0, 16000 - prefix.size()) + '\n';
            diagnostics += line.text + '\n';
            if (diagnostics.size() > 8 * 1024 * 1024)
                diagnostics.erase(0, diagnostics.size() - 8 * 1024 * 1024);
            if (log)
                log(line.text);
        }
    }
    if (process.wait(cancel))
        throw cymcp::Error("ZmlFailed",
                           name + ": " + prefix + "\n...\n" +
                               diagnostics.substr(diagnostics.size() > 3000 ? diagnostics.size() - 3000 : 0));
    verify_placement(name, diagnostics);
    auto values = read_floats(output, outputs);
    check();
    fs::remove_all(folder);
    return values;
}
Flow::Flow(RunContext &c, std::string stage, std::string profile, std::size_t rows, std::size_t context_rows,
           std::size_t width)
    : context_(c), stage_(std::move(stage)), rows_(rows), width_(width) {
    auto &s = c.config.stages.at(stage_);
    process_ = std::make_unique<cymcp::Process>(
        options(c, s.probe,
                {profile, c.config.backend, utf8(s.weights), std::to_string(rows),
                 std::to_string(context_rows), "stream"}),
        cymcp::StdoutFormat::Binary);
    if (line() != "ready")
        throw cymcp::Error("ZmlProtocol", "Flow worker did not become ready");
}
Flow::~Flow() {
    if (process_) {
        process_->terminate();
        try {
            process_->wait();
        } catch (...) {
        }
    }
}
std::string Flow::take(std::size_t n) {
    while (buffered_.size() < n) {
        cymcp::ProcessLine part;
        if (!process_->next(part, context_.cancel))
            throw cymcp::Error("ZmlProtocol", "Unexpected EOF from " + stage_);
        if (part.stderr_stream) {
            if (context_.log)
                context_.log(part.text);
        } else
            buffered_ += part.text;
    }
    auto s = buffered_.substr(0, n);
    buffered_.erase(0, n);
    return s;
}
std::string Flow::line() {
    std::string s;
    for (int i = 0; i < 4096; i++) {
        auto c = take(1);
        if (c == "\n")
            return s;
        if (c != "\r")
            s += c;
    }
    throw cymcp::Error("ZmlProtocol", "Oversized placement line");
}
Floats Flow::predict(const Floats &features, const Floats &coords, float timestep, const Floats &cond,
                     const Floats &projection) {
    context_.check();
    process_->write(std::string(1, '\0'), context_.cancel);
    auto send = [&](const Floats &v) {
        process_->write(std::string(reinterpret_cast<const char *>(v.data()), v.size() * 4), context_.cancel);
    };
    send(features);
    send(coords);
    send(Floats{timestep});
    send(cond);
    send(projection);
    context_.verify_placement(stage_, line());
    auto b = take(rows_ * width_ * 4);
    Floats out(rows_ * width_);
    std::memcpy(out.data(), b.data(), b.size());
    for (auto x : out)
        if (!std::isfinite(x))
            throw cymcp::Error("InvalidTensor", "Nonfinite flow result");
    return out;
}
std::vector<float> neighbor_indices(const std::vector<Coord> &coords) {
    auto hash = [](const Coord &coord) {
        uint64_t h = 1469598103934665603ull;
        for (int value : coord)
            h = (h ^ uint32_t(value)) * 1099511628211ull;
        return std::size_t(h ^ (h >> 32));
    };
    std::unordered_map<Coord, std::size_t, decltype(hash)> lookup(0, hash);
    lookup.reserve(coords.size());
    for (std::size_t i = 0; i < coords.size(); i++)
        if (!lookup.emplace(coords[i], i).second)
            throw cymcp::Error("InvalidSparseGrid", "Duplicate coordinates");
    Floats indices(coords.size() * 27);
    for (std::size_t i = 0; i < coords.size(); i++) {
        int tap = 0;
        for (int x = -1; x <= 1; x++)
            for (int y = -1; y <= 1; y++)
                for (int z = -1; z <= 1; z++) {
                    auto it = lookup.find({coords[i][0] + x, coords[i][1] + y, coords[i][2] + z});
                    indices[i * 27 + tap++] = float(it == lookup.end() ? coords.size() : it->second);
                }
    }
    return indices;
}
Sparse upsample(const Sparse &in, const Floats &combined, std::size_t channels, std::size_t target,
                const Guide &guide, std::size_t limit) {
    std::map<Coord, std::size_t> lookup;
    for (std::size_t i = 0; i < guide.coords.size(); i++)
        lookup.emplace(guide.coords[i], i);
    Sparse out;
    out.width = target + channels / 8;
    std::size_t stride = combined.size() / in.coords.size();
    for (std::size_t i = 0; i < in.coords.size(); i++) {
        auto found = lookup.find(in.coords[i]);
        if (found == lookup.end())
            throw cymcp::Error("InvalidSubdivision", "Shape and texture coordinates differ");
        for (int k = 0; k < 8; k++)
            if (guide.active[found->second][k]) {
                if (out.coords.size() >= limit)
                    throw cymcp::Error("ResourceLimit",
                                       "Decoded sparse grid exceeds its configured row budget");
                Coord c;
                for (int a = 0; a < 3; a++)
                    c[a] = in.coords[i][a] * 2 + ((k >> a) & 1);
                out.coords.push_back(c);
                auto begin = combined.begin() + i * stride;
                out.values.insert(out.values.end(), begin + k * target, begin + (k + 1) * target);
                out.values.insert(out.values.end(), begin + target * 8 + k * (channels / 8),
                                  begin + target * 8 + (k + 1) * (channels / 8));
            }
    }
    if (out.coords.empty())
        throw cymcp::Error("EmptySubdivision", "Shape decoder predicted no cells");
    return out;
}
std::pair<Sparse, std::vector<Guide>> decode_vae(RunContext &c, const Sparse &input, const std::string &name,
                                                 const std::vector<Guide> *guided) {
    Sparse s = input;
    std::vector<Guide> guides;
    bool shape = name == "shape_decode";
    std::array<std::size_t, 5> widths = {1024, 512, 256, 128, 64};
    auto profile =
        read_json(c.config.stages.at(name).weights / "manifest.json").at("profile").get<std::string>();
    if (profile != name)
        throw cymcp::Error("InvalidWeights", "VAE profile mismatch");
    auto stage = [&](int level, const std::string &phase, const Sparse &in, std::size_t output) {
        c.check();
        auto neighbors = neighbor_indices(in.coords);
        Floats packed(in.coords.size() * (in.width + 27));
        for (std::size_t i = 0; i < in.coords.size(); i++) {
            std::copy_n(in.values.data() + i * in.width, in.width, packed.data() + i * (in.width + 27));
            std::copy_n(neighbors.data() + i * 27, 27, packed.data() + i * (in.width + 27) + in.width);
        }
        Floats().swap(neighbors);
        std::vector<Floats> inputs;
        inputs.emplace_back(std::move(packed));
        return c.execute(
            name, std::move(inputs),
            [&](const Stage &weights, const std::vector<fs::path> &files, const fs::path &out) {
                return std::vector<std::string>{
                    "infer",
                    profile,
                    std::to_string(level),
                    phase,
                    c.config.backend,
                    utf8(weights.weights / (std::to_string(level) + "-" + phase + ".safetensors")),
                    std::to_string(in.coords.size()),
                    utf8(files[0]),
                    utf8(out)};
            },
            in.coords.size() * output);
    };
    for (int level = 0; level < 5; level++) {
        c.progress((shape ? 68.f : 78.f) + level * (shape ? 2.f : 1.3f),
                   name + " " + std::to_string(level + 1) + "/5");
        if (level == 4) {
            s.values = stage(level, "pre", s, shape ? 7 : 6);
            s.width = shape ? 7 : 6;
            return {std::move(s), std::move(guides)};
        }
        auto target = widths[level + 1];
        auto combined = stage(level, "pre", s, widths[level] + target * 8 + (shape ? 8 : 0));
        Guide guide;
        if (shape) {
            guide.coords = s.coords;
            guide.active.resize(s.coords.size());
            auto stride = widths[level] + target * 8 + 8;
            for (std::size_t i = 0; i < s.coords.size(); i++)
                for (int k = 0; k < 8; k++)
                    guide.active[i][k] = combined[i * stride + stride - 8 + k] > 0;
            guides.push_back(guide);
        } else {
            if (!guided || guided->size() != 4)
                throw cymcp::Error("InvalidSubdivision", "Texture decoder needs four shape guides");
            guide = guided->at(level);
        }
        s = upsample(s, combined, widths[level], target, guide, c.config.max_decoded_rows);
        s.values = stage(level, "post", s, target);
        s.width = target;
    }
    throw cymcp::Error("InternalError", "Invalid VAE level");
}
Json diagnose(const Config &c, const std::string &tier) {
    Json result = {{"ready", false},         {"backend", c.backend},    {"pjrt", c.pjrt},
                   {"device", c.device},     {"inference", "ZML only"}, {"pythonRequired", false},
                   {"stages", Json::array()}};
    for (auto &[name, s] : c.stages)
        result["stages"].push_back({{"id", name},
                                    {"probe", utf8(s.probe)},
                                    {"probeExists", fs::is_regular_file(s.probe)},
                                    {"weights", utf8(s.weights)},
                                    {"weightsExist", fs::exists(s.weights)}});
    try {
        c.validate(tier);
        result["ready"] = true;
        result["note"] = "Files are present; hardware placement is verified during execution.";
    } catch (const std::exception &e) {
        result["error"] = e.what();
    }
    return result;
}
} // namespace lm
