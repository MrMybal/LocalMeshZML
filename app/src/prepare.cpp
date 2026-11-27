// SPDX-License-Identifier: Apache-2.0
// Native, streaming SafeTensors preparation; recipes follow zml_lib converters.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <localmesh/native.hpp>
#include <set>
#include <sstream>

namespace lm {
namespace {
struct Tensor {
    std::string dtype;
    std::vector<uint64_t> shape;
    uint64_t offset = 0, bytes = 0;
};
std::size_t element_size(const std::string &t) {
    if (t == "F32")
        return 4;
    if (t == "F16" || t == "BF16")
        return 2;
    if (t == "F8_E4M3")
        return 1;
    if (t == "I64" || t == "C64")
        return 8;
    throw cymcp::Error("UnsupportedWeights", "Unsupported SafeTensors dtype: " + t);
}
uint64_t elements(const std::vector<uint64_t> &shape) {
    uint64_t n = 1;
    for (auto d : shape) {
        if (!d || n > uint64_t(SIZE_MAX) / d)
            throw cymcp::Error("InvalidWeights", "Invalid tensor dimensions");
        n *= d;
    }
    return n;
}
class Checkpoint {
    std::ifstream stream_;
    uint64_t start_ = 0;

  public:
    std::map<std::string, Tensor> tensors;
    explicit Checkpoint(const fs::path &file) : stream_(file, std::ios::binary) {
        uint64_t length = 0;
        stream_.read(reinterpret_cast<char *>(&length), 8);
        auto size = fs::file_size(file);
        if (!stream_ || length > 64 * 1024 * 1024 || size < 8 || length > size - 8)
            throw cymcp::Error("InvalidWeights", "Invalid SafeTensors header length");
        std::string header(std::size_t(length), '\0');
        stream_.read(header.data(), std::streamsize(length));
        auto json = Json::parse(header);
        start_ = 8 + length;
        std::vector<std::pair<uint64_t, uint64_t>> ranges;
        for (auto &[name, spec] : json.items()) {
            if (name == "__metadata__")
                continue;
            Tensor t;
            t.dtype = spec.at("dtype");
            t.shape = spec.at("shape").get<std::vector<uint64_t>>();
            auto offsets = spec.at("data_offsets").get<std::array<uint64_t, 2>>();
            auto width = element_size(t.dtype);
            auto n = elements(t.shape);
            if (n > UINT64_MAX / width || offsets[1] < offsets[0] || offsets[1] - offsets[0] != n * width ||
                offsets[1] > size - start_)
                throw cymcp::Error("InvalidWeights", "Invalid tensor offsets for " + name);
            t.offset = offsets[0];
            t.bytes = offsets[1] - offsets[0];
            tensors[name] = t;
            ranges.push_back({offsets[0], offsets[1]});
        }
        std::sort(ranges.begin(), ranges.end());
        uint64_t next = 0;
        for (auto range : ranges) {
            if (range.first != next)
                throw cymcp::Error("InvalidWeights", "Overlapping or gapped SafeTensors data");
            next = range.second;
        }
        if (next != size - start_)
            throw cymcp::Error("InvalidWeights", "Unreferenced SafeTensors bytes");
    }
    std::vector<unsigned char> read(const std::string &name) {
        auto &t = tensors.at(name);
        if (t.bytes > 512 * 1024 * 1024)
            throw cymcp::Error("ResourceLimit", "A checkpoint tensor exceeds the 512 MiB conversion budget");
        std::vector<unsigned char> data(std::size_t(t.bytes));
        stream_.clear();
        stream_.seekg(std::streamoff(start_ + t.offset));
        stream_.read(reinterpret_cast<char *>(data.data()), std::streamsize(data.size()));
        if (!stream_)
            throw cymcp::Error("ReadFailed", "Truncated checkpoint tensor");
        return data;
    }
};
float scalar(const unsigned char *bytes, const std::string &dtype) {
    if (dtype == "F32") {
        float v;
        std::memcpy(&v, bytes, 4);
        return v;
    }
    if (dtype == "BF16") {
        uint16_t bits;
        std::memcpy(&bits, bytes, 2);
        return std::bit_cast<float>(uint32_t(bits) << 16);
    }
    if (dtype == "F16") {
        uint16_t b;
        std::memcpy(&b, bytes, 2);
        float sign = b & 0x8000 ? -1.f : 1.f;
        int exponent = (b >> 10) & 31, mantissa = b & 1023;
        if (exponent == 31)
            return mantissa ? std::numeric_limits<float>::quiet_NaN()
                            : sign * std::numeric_limits<float>::infinity();
        return exponent ? sign * std::ldexp(1.f + mantissa / 1024.f, exponent - 15)
                        : sign * std::ldexp(float(mantissa), -24);
    }
    if (dtype == "F8_E4M3") {
        unsigned b = *bytes;
        float sign = b & 128 ? -1.f : 1.f;
        int exponent = (b >> 3) & 15, mantissa = b & 7;
        if (exponent == 15 && mantissa == 7)
            return std::numeric_limits<float>::quiet_NaN();
        return exponent ? sign * std::ldexp(1.f + mantissa / 8.f, exponent - 7)
                        : sign * std::ldexp(float(mantissa), -9);
    }
    throw cymcp::Error("UnsupportedWeights", "Expected floating-point weights");
}
std::map<std::string, std::vector<uint64_t>> schema(RunContext &context, const fs::path &probe,
                                                    const std::vector<std::string> &args) {
    cymcp::ProcessOptions options;
    options.executable = probe;
    options.arguments = args;
    options.cwd = context.workspace;
    options.environment = context.config.environment;
    cymcp::Process process(options);
    process.close_input();
    cymcp::ProcessLine line;
    std::map<std::string, std::vector<uint64_t>> result;
    while (process.next(line, context.cancel)) {
        if (line.stderr_stream) {
            if (context.log)
                context.log(line.text);
            continue;
        }
        std::istringstream row(line.text);
        std::string key;
        row >> key;
        if (key.empty())
            continue;
        std::vector<uint64_t> dims;
        uint64_t d;
        while (row >> d)
            dims.push_back(d);
        if (dims.empty() || !result.emplace(key, dims).second)
            throw cymcp::Error("InvalidProbeSchema", "Invalid or duplicate native schema tensor");
    }
    if (process.wait(context.cancel) || result.empty())
        throw cymcp::Error("InvalidProbeSchema", "Native probe could not describe its tensors");
    return result;
}
struct Conversion {
    std::string source, dtype;
    std::vector<uint64_t> shape;
    bool relative_bias = false;
};
void write_tensors(const fs::path &file, Checkpoint &source, const std::map<std::string, Conversion> &rules,
                   const Json &metadata, RunContext &context) {
    Json header = {{"__metadata__", metadata}};
    uint64_t offset = 0;
    for (auto &[key, r] : rules) {
        uint64_t size = elements(r.shape) * element_size(r.dtype);
        header[key] = {
            {"dtype", r.dtype}, {"shape", r.shape}, {"data_offsets", Json::array({offset, offset + size})}};
        offset += size;
    }
    auto text = header.dump();
    while (text.size() % 8)
        text += ' ';
    uint64_t length = text.size();
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<char *>(&length), 8);
    out.write(text.data(), std::streamsize(text.size()));
    std::size_t completed = 0;
    for (auto &[key, r] : rules) {
        context.check();
        std::vector<unsigned char> bytes;
        if (r.relative_bias) {
            auto table = source.read(r.source + ".relative_position_bias_table"),
                 indices = source.read(r.source + ".relative_position_index");
            auto &tab = source.tensors.at(r.source + ".relative_position_bias_table");
            auto &ind = source.tensors.at(r.source + ".relative_position_index");
            if (tab.dtype != "F16" || tab.shape != std::vector<uint64_t>{529, r.shape[0]} ||
                ind.dtype != "I64" || ind.shape != std::vector<uint64_t>{144, 144})
                throw cymcp::Error("InvalidWeights", "Invalid relative-position weights: " + key);
            bytes.resize(std::size_t(elements(r.shape) * 2));
            for (std::size_t i = 0; i < 144 * 144; i++) {
                int64_t index;
                std::memcpy(&index, indices.data() + i * 8, 8);
                if (index < 0 || index >= 529)
                    throw cymcp::Error("InvalidWeights", "Relative position index is out of bounds");
                for (std::size_t head = 0; head < r.shape[0]; head++)
                    std::memcpy(bytes.data() + (head * 144 * 144 + i) * 2,
                                table.data() + (std::size_t(index) * r.shape[0] + head) * 2, 2);
            }
        } else {
            auto &tensor = source.tensors.at(r.source);
            bytes = source.read(r.source);
            if (elements(tensor.shape) != elements(r.shape))
                throw cymcp::Error("InvalidWeights", "Tensor shape mismatch: " + key);
            auto element = element_size(tensor.dtype);
            if (r.dtype == tensor.dtype) {
                for (std::size_t i = 0; i < bytes.size(); i += element)
                    if (!std::isfinite(scalar(bytes.data() + i, tensor.dtype)))
                        throw cymcp::Error("InvalidWeights", "Nonfinite checkpoint tensor: " + key);
            } else {
                Floats output(std::size_t(elements(r.shape)));
                for (std::size_t i = 0; i < output.size(); i++) {
                    output[i] = scalar(bytes.data() + i * element, tensor.dtype);
                    if (!std::isfinite(output[i]))
                        throw cymcp::Error("InvalidWeights", "Nonfinite checkpoint tensor: " + key);
                }
                bytes.resize(output.size() * 4);
                std::memcpy(bytes.data(), output.data(), bytes.size());
            }
        }
        out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
        if (!out)
            throw cymcp::Error("WriteFailed", utf8(file));
        context.progress(10 + 80.f * float(++completed) / rules.size(), "Preparing " + key);
    }
}
void flow_config(const Json &data, const std::string &profile) {
    std::string expected = profile == "structure" ? "SparseStructureFlowModel" : "SLatFlowModel";
    auto name = data.at("name").get<std::string>();
    if (name != expected && !(expected == "SLatFlowModel" && name == "ElasticSLatFlowModel"))
        throw cymcp::Error("InvalidWeights", "Wrong flow model class");
    auto &args = data.at("args");
    Json exact = {{"in_channels", profile == "structure" ? 8
                                  : profile == "texture" ? 64
                                                         : 32},
                  {"out_channels", profile == "structure" ? 8 : 32},
                  {"model_channels", 1536},
                  {"cond_channels", 1024},
                  {"num_blocks", 30},
                  {"num_heads", 12},
                  {"pe_mode", "rope"},
                  {"share_mod", true},
                  {"qk_rms_norm", true},
                  {"qk_rms_norm_cross", true}};
    for (auto &[k, v] : exact.items())
        if (!args.contains(k) || args.at(k) != v)
            throw cymcp::Error("InvalidWeights", "Unsupported flow configuration: " + k);
    if (int(1536 * args.at("mlp_ratio").get<double>()) != 8192 ||
        args.value("image_attn_mode", "cross") != "cross")
        throw cymcp::Error("InvalidWeights", "Unsupported flow feed-forward width or attention mode");
}
} // namespace
Json prepare_checkpoint(RunContext &context, const std::string &stage, const fs::path &checkpoint,
                        const fs::path &config_file, const fs::path &destination) {
    context.check();
    if (fs::exists(destination))
        throw cymcp::Error("DestinationExists",
                           "Prepared weights already exist; select another model installation");
    auto found = context.config.stages.find(stage);
    if (found == context.config.stages.end() || !fs::is_regular_file(found->second.probe))
        throw cymcp::Error("MissingZmlProbe", "Configure the native probe for " + stage + " first");
    fs::create_directories(destination.parent_path());
    auto staging = destination.parent_path() / (".prepare-" + identifier());
    bool vae = stage == "shape_decode" || stage == "texture_decode";
    if (vae)
        fs::create_directory(staging);
    Checkpoint input(checkpoint);
    std::set<std::string> used;
    Json model_config;
    bool flow = stage == "structure_flow" || stage.rfind("shape_", 0) == 0 && !vae ||
                stage.rfind("texture_", 0) == 0 && !vae;
    std::string profile = stage == "structure_flow"       ? "structure"
                          : stage.rfind("shape_", 0) == 0 ? "shape"
                                                          : "texture";
    std::string storage;
    try {
        context.progress(1, "Hashing source checkpoint");
        auto original_sha = cymcp::sha256_file(checkpoint, context.cancel);
        if (flow) {
            model_config = read_json(config_file);
            flow_config(model_config, profile);
        }
        if (vae) {
            model_config = read_json(config_file);
            auto &args = model_config.at("args");
            std::string expected =
                stage == "shape_decode" ? "FlexiDualGridVaeDecoder" : "SparseUnetVaeDecoder";
            if (model_config.at("name") != expected ||
                args.at("model_channels") != Json::array({1024, 512, 256, 128, 64}) ||
                args.at("latent_channels") != 32 || args.at("num_blocks") != Json::array({4, 16, 8, 4, 0}))
                throw cymcp::Error("InvalidWeights", "Unsupported native VAE architecture");
            storage = args.value("use_fp8", false) ? "fp8" : args.value("use_fp16", false) ? "fp16" : "";
            if (storage.empty())
                throw cymcp::Error("InvalidWeights", "Expected FP8 or FP16 sparse VAE weights");
        }
        for (int level = 0; level < (vae ? 5 : 1); level++)
            for (auto phase : vae &&level != 4 ? std::vector<std::string>{"pre", "post"}
                                               : std::vector<std::string>{"pre"}) {
                auto dimensions =
                    schema(context, found->second.probe,
                           vae    ? std::vector<std::string>{"schema", stage, std::to_string(level), phase}
                           : flow ? std::vector<std::string>{profile, "schema"}
                           : stage == "structure" ? std::vector<std::string>{"schema", "official"}
                                                  : std::vector<std::string>{"schema"});
                std::map<std::string, Conversion> rules;
                for (auto &[key, shape] : dimensions) {
                    Conversion conversion;
                    conversion.source = key;
                    conversion.shape = shape;
                    if (stage == "birefnet_hr" && key.ends_with(".relative_bias")) {
                        conversion.relative_bias = true;
                        conversion.source = key.substr(0, key.size() - 14);
                        conversion.dtype = "F16";
                        used.insert(conversion.source + ".relative_position_bias_table");
                        used.insert(conversion.source + ".relative_position_index");
                    } else {
                        auto it = input.tensors.find(key);
                        if (it == input.tensors.end())
                            throw cymcp::Error("MissingWeights", "Missing checkpoint tensor: " + key);
                        auto &tensor = it->second;
                        auto original_shape = tensor.shape;
                        if (vae && original_shape.size() == 5 && shape.size() == 2) {
                            if (original_shape[1] != 3 || original_shape[2] != 3 || original_shape[3] != 3)
                                throw cymcp::Error("InvalidWeights", "Unexpected sparse convolution kernel");
                            original_shape = {original_shape[0], 27 * original_shape[4]};
                        }
                        if (original_shape != shape)
                            throw cymcp::Error("InvalidWeights", "Wrong tensor dimensions: " + key);
                        if (stage == "birefnet_hr" && tensor.dtype != "F16" ||
                            stage == "structure" && tensor.dtype != "F16" && tensor.dtype != "F32" ||
                            vae && storage == "fp8" && tensor.dtype != "F8_E4M3" ||
                            vae && storage == "fp16" && tensor.dtype != "F16" && tensor.dtype != "F32")
                            throw cymcp::Error("InvalidWeights", "Unexpected tensor storage: " + key);
                        conversion.dtype = stage == "birefnet_hr" ? "F16"
                                           : tensor.dtype == "F8_E4M3" && shape.size() == 2 &&
                                                   (!flow || key.ends_with(".weight"))
                                               ? "F8_E4M3"
                                               : "F32";
                        if (!used.insert(key).second)
                            throw cymcp::Error("InvalidProbeSchema", "Duplicate tensor across VAE stages");
                    }
                    rules[key] = conversion;
                }
                write_tensors(
                    vae ? staging / (std::to_string(level) + "-" + phase + ".safetensors") : staging, input,
                    rules, {{"source_sha256", original_sha}, {"profile", vae ? stage : profile}}, context);
            }
        for (auto &[key, tensor] : input.tensors)
            if (!used.contains(key)) {
                bool allowed = stage == "birefnet_hr" && (key.ends_with(".num_batches_tracked") ||
                                                          key.rfind("decoder.conv_ms_spvn_", 0) == 0 ||
                                                          key.rfind("decoder.gdt_convs_pred_", 0) == 0);
                if (flow && profile == "structure" && key == "rope_phases") {
                    if (tensor.dtype != "C64" || tensor.shape != std::vector<uint64_t>{4096, 64})
                        throw cymcp::Error("InvalidWeights", "Invalid cached rotary table");
                    auto bytes = input.read(key);
                    for (int row = 0; row < 4096; row++)
                        for (int lane = 0; lane < 64; lane++) {
                            float angle = 0;
                            if (lane < 63) {
                                int xyz[3] = {row / 256, (row / 16) % 16, row % 16};
                                angle = xyz[lane / 21] / std::pow(10000.f, float(lane % 21) / 21);
                            }
                            float real, imaginary;
                            std::memcpy(&real, bytes.data() + (row * 64 + lane) * 8, 4);
                            std::memcpy(&imaginary, bytes.data() + (row * 64 + lane) * 8 + 4, 4);
                            if (!std::isfinite(real) || !std::isfinite(imaginary) ||
                                std::abs(real - std::cos(angle)) > 2e-5f ||
                                std::abs(imaginary - std::sin(angle)) > 2e-5f)
                                throw cymcp::Error("InvalidWeights",
                                                   "Cached rotary table differs from the native graph");
                        }
                    allowed = true;
                }
                if (!allowed)
                    throw cymcp::Error("InvalidWeights", "Unexpected source checkpoint tensor: " + key);
            }
        if (vae)
            write_json(staging / "manifest.json", {{"profile", stage},
                                                   {"source_sha256", original_sha},
                                                   {"tensors", used.size()},
                                                   {"storage", storage}});
        context.check();
        fs::rename(staging, destination);
        Json receipt = {{"stage", stage},
                        {"nativePreparationVersion", 2},
                        {"source_sha256", original_sha},
                        {"source", utf8(checkpoint)},
                        {"weights", utf8(destination)},
                        {"tensors", used.size()},
                        {"nativePreparation", true},
                        {"createdAt", timestamp()}};
        write_json(destination.parent_path() / (stage + "-installation.json"), receipt);
        context.progress(100, "Prepared native ZML weights");
        return receipt;
    } catch (...) {
        std::error_code ec;
        if (vae)
            fs::remove_all(staging, ec);
        else
            fs::remove(staging, ec);
        throw;
    }
}
} // namespace lm
