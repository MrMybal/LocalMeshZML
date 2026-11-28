// SPDX-License-Identifier: Apache-2.0
// Native, streaming SafeTensors preparation; recipes follow zml_lib converters.
#include "zml_host_bridge.hpp"
#include <algorithm>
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
class Checkpoint {
    std::ifstream stream_;

  public:
    fs::path file;
    std::map<std::string, Tensor> tensors;
    Checkpoint(const fs::path &source, RunContext &context)
        : stream_(source, std::ios::binary), file(source) {
        if (!stream_)
            throw cymcp::Error("ReadFailed", "Cannot open source checkpoint");
        HostCall call(&context);
        struct Visit {
            HostCall &call;
            std::map<std::string, Tensor> &tensors;
            static int run(void *user, const zml_host_tensor_info *info) noexcept {
                auto &self = *static_cast<Visit *>(user);
                return self.call.invoke([&] {
                    Tensor tensor{info->dtype, {}, info->absolute_offset, info->bytes};
                    if (info->rank)
                        tensor.shape.assign(info->shape, info->shape + info->rank);
                    self.tensors.emplace(info->name, std::move(tensor));
                });
            }
        } visitor{call, tensors};
        auto filename = utf8(file);
        call.finish(
            zml_host_inspect_checkpoint(filename.c_str(), nullptr, Visit::run, &visitor, &call.control));
    }
    // Only the model-specific complex rotary cache is read here. Generic header
    // validation and all floating-point conversion belong to zml_host.
    std::vector<unsigned char> read(const std::string &name) {
        const auto &tensor = tensors.at(name);
        if (tensor.bytes > 512 * 1024 * 1024)
            throw cymcp::Error("ResourceLimit", "Cached rotary table exceeds its read budget");
        std::vector<unsigned char> bytes(size_t(tensor.bytes));
        stream_.clear();
        stream_.seekg(std::streamoff(tensor.offset));
        stream_.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(bytes.size()));
        if (!stream_)
            throw cymcp::Error("ReadFailed", "Truncated cached rotary table");
        return bytes;
    }
};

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
    Json recipe = {
        {"version", 1}, {"tensors", Json::object()}, {"ignore", Json::array()}, {"metadata", metadata}};
    std::set<std::string> mapped;
    for (const auto &[key, rule] : rules) {
        Json entry = {{"source", rule.source}, {"shape", rule.shape}, {"dtype", rule.dtype}};
        if (rule.relative_bias) {
            const auto table = rule.source + ".relative_position_bias_table";
            const auto index = rule.source + ".relative_position_index";
            const auto &tab = source.tensors.at(table), &ind = source.tensors.at(index);
            if (rule.shape.size() != 3 || rule.shape[1] != 144 || rule.shape[2] != 144 ||
                tab.dtype != "F16" || tab.shape != std::vector<uint64_t>{529, rule.shape[0]} ||
                ind.dtype != "I64" || ind.shape != std::vector<uint64_t>{144, 144})
                throw cymcp::Error("InvalidWeights", "Invalid relative-position weights: " + key);
            entry["transform"] = "relative_bias";
            mapped.insert(table);
            mapped.insert(index);
        } else {
            const auto &tensor = source.tensors.at(rule.source);
            if (tensor.shape.size() == 5 && rule.shape.size() == 2)
                entry["transform"] = "sparse_kernel";
            mapped.insert(rule.source);
        }
        recipe["tensors"][key] = std::move(entry);
    }
    // Other VAE phases are explicitly excluded from this phase's file. The
    // caller still validates the union against the complete model schema.
    for (const auto &[name, unused] : source.tensors) {
        (void)unused;
        if (!mapped.contains(name))
            recipe["ignore"].push_back(name);
    }
    HostCall call(&context);
    call.on_progress = [&](uint64_t done, uint64_t total) {
        if (context.progress)
            context.progress(10 + (total ? 80.f * float(done) / float(total) : 80.f),
                             "Preparing ZML weights");
    };
    zml_host_prepare_options options{1024 * 1024, 64 * 1024 * 1024, 0};
    zml_host_receipt receipt{};
    auto input = utf8(source.file), output = utf8(file), specification = recipe.dump();
    call.finish(zml_host_prepare_checkpoint(input.c_str(), output.c_str(), specification.c_str(), &options,
                                            &receipt, &call.control));
    if (metadata.at("source_sha256").get<std::string>() != receipt.source_sha256)
        throw cymcp::Error("InvalidWeights", "Source checkpoint changed during preparation");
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
    auto final_receipt = destination;
    final_receipt += ".receipt.json";
    if (fs::exists(destination) || fs::exists(final_receipt))
        throw cymcp::Error("DestinationExists",
                           "Prepared weights already exist; select another model installation");
    auto found = context.config.stages.find(stage);
    if (found == context.config.stages.end() || !fs::is_regular_file(found->second.probe))
        throw cymcp::Error("MissingZmlProbe", "Configure the native probe for " + stage + " first");
    fs::create_directories(destination.parent_path());
    auto staging = destination.parent_path() / (".prepare-" + identifier());
    auto staged_receipt = staging;
    staged_receipt += ".receipt.json";
    bool vae = stage == "shape_decode" || stage == "texture_decode";
    if (vae)
        fs::create_directory(staging);
    std::set<std::string> used;
    Json model_config;
    bool flow = stage == "structure_flow" || stage.rfind("shape_", 0) == 0 && !vae ||
                stage.rfind("texture_", 0) == 0 && !vae;
    std::string profile = stage == "structure_flow"       ? "structure"
                          : stage.rfind("shape_", 0) == 0 ? "shape"
                                                          : "texture";
    std::string storage;
    try {
        Checkpoint input(checkpoint, context);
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
                        conversion.dtype =
                            stage == "birefnet_hr" ? "F16"
                            : tensor.dtype == "F8_E4M3" && shape.size() == 2 && key.ends_with(".weight")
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
        if (!vae) {
            try {
                fs::rename(staged_receipt, final_receipt);
            } catch (...) {
                std::error_code ec;
                fs::rename(destination, staging, ec);
                throw;
            }
        }
        Json receipt = {{"stage", stage},
                        {"nativePreparationVersion", 2},
                        {"source_sha256", original_sha},
                        {"source", utf8(checkpoint)},
                        {"weights", utf8(destination)},
                        {"tensors", used.size()},
                        {"nativePreparation", true},
                        {"nativeHostLibrary", zml_host_version()},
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
        fs::remove(staged_receipt, ec);
        throw;
    }
}
} // namespace lm
