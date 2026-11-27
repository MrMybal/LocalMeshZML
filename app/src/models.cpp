// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cytools/modelhub.hpp>
#include <localmesh/native.hpp>
#include <set>

namespace lm {
namespace {
Json options(const fs::path &root) {
    Json result = {{"startService", true}, {"startTimeoutMs", 15000}, {"requestTimeoutMs", 5000}};
    auto settings = root / "data/settings/model-hub.json";
    if (fs::is_regular_file(settings))
        result.update(read_json(settings));
    return result;
}
Json call(cytools::ModelHub &hub, const std::string &command, Json args = Json::object()) {
    return hub.call({{"command", command}, {"arguments", std::move(args)}});
}
void leave(cytools::ModelHub &hub, const Json &install) noexcept {
    try {
        if (install.contains("ticket"))
            call(hub, "install_leave", {{"job", install.at("job")}, {"ticket", install.at("ticket")}});
    } catch (...) {
    }
}
Json await(cytools::ModelHub &hub, const Json &install, const cymcp::Cancellation &cancellation,
           const std::function<void(const Json &)> &progress = {}) {
    try {
        for (;;) {
            cancellation.check();
            auto job = call(hub, "jobs_get", {{"id", install.at("job")}}).at("job");
            if (progress)
                progress(job);
            auto state = job.value("state", "");
            if (state != "running") {
                if (state != "done")
                    throw cymcp::Error(job.value("code", "ModelJobFailed"),
                                       job.value("message", "Shared model operation failed"));
                auto result = job.value("result", Json::object());
                if (result.contains("model") && result.at("model").value("state", "") != "ready")
                    throw cymcp::Error("ModelNotReady",
                                       "Shared model is " + result.at("model").value("state", "unknown"));
                return result;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
    } catch (...) {
        leave(hub, install);
        throw;
    }
}
Json requirement(const Json &item) {
    return {{"repository", item.at("repository")},
            {"revision", item.at("revision")},
            {"sha256", item.at("sha256")},
            {"integrity", "hashes"}};
}
fs::path resolved(const Json &verdict) {
    if (verdict.value("status", "") != "ready")
        throw cymcp::Error("ModelNotReady", "Shared model is " + verdict.value("status", "unknown"));
    auto entry = verdict.value("entry", "");
    auto p = path(entry.empty() ? verdict.value("path", "") : entry);
    if (!p.is_absolute() || !fs::exists(p))
        throw cymcp::Error("InvalidModelReference",
                           "Shared model does not resolve to an existing absolute path");
    return p;
}
Config configuration(const fs::path &root) {
    auto file = root / "data/settings/zml-runtime.json";
    if (!fs::is_regular_file(file))
        file = root / "app/runtime-default.json";
    return Config::from_json(read_json(file), file.parent_path());
}
void ensure_root(cytools::ModelHub &hub, const fs::path &model_root) {
    auto roots = call(hub, "roots_list");
    for (auto &item : roots.at("roots")) {
        if (!item.value("enabled", true))
            continue;
        auto canonical = fs::weakly_canonical(model_root);
        auto watched = fs::weakly_canonical(path(item.at("path")));
        auto relative = canonical.lexically_relative(watched);
        if (canonical == watched || (!relative.empty() && *relative.begin() != ".."))
            return;
    }
    call(hub, "roots_add", {{"path", utf8(model_root)}, {"label", "LocalMeshZML"}, {"recursive", false}});
}
} // namespace
Json synchronize_models(const fs::path &root, const cymcp::Cancellation &cancellation) {
    cytools::ModelHub hub(options(root));
    auto state = call(hub, "hub_status");
    auto config = configuration(root);
    auto cache_file = root / "data/settings/model-inventory.json";
    Json cache = Json::object();
    try {
        if (fs::is_regular_file(cache_file))
            cache = read_json(cache_file);
    } catch (...) {
    }
    Json records = Json::array();
    std::set<std::string> seen;
    for (auto &[stage, descriptor] : config.stages) {
        cancellation.check();
        auto weights = descriptor.weights;
        if (!fs::exists(weights))
            continue;
        auto canonical = fs::weakly_canonical(weights);
        if (!seen.insert(utf8(canonical)).second)
            continue;
        std::vector<fs::path> files;
        bool directory = fs::is_directory(weights);
        if (directory) {
            if (!fs::is_regular_file(weights / "manifest.json"))
                continue;
            files.push_back(weights / "manifest.json");
            for (int level = 0; level < 5; level++)
                for (auto phase : {"pre", "post"})
                    if (!(level == 4 && std::string(phase) == "post"))
                        files.push_back(weights / (std::to_string(level) + "-" + phase + ".safetensors"));
        } else
            files.push_back(weights);
        try {
            auto parent = directory ? canonical : canonical.parent_path();
            Json entries = Json::array();
            std::string statistics;
            for (auto &file : files) {
                cancellation.check();
                auto key = utf8(fs::weakly_canonical(file));
                auto size = fs::file_size(file);
                auto modified = fs::last_write_time(file).time_since_epoch().count();
                statistics += std::to_string(modified) + ":" + std::to_string(size) + ";";
                auto previous = cache.value(key, Json::object());
                auto hash = previous.value("size", uint64_t(-1)) == size &&
                                    previous.value("modified", int64_t(-1)) == modified
                                ? previous.value("sha256", "")
                                : std::string();
                if (hash.empty())
                    hash = cymcp::sha256_file(file, cancellation);
                cache[key] = {{"size", size}, {"modified", modified}, {"sha256", hash}};
                entries.push_back({{"path", utf8(fs::weakly_canonical(file).lexically_relative(parent))},
                                   {"size", size},
                                   {"sha256", hash}});
            }
            ensure_root(hub, parent);
            Json package = {{"identity", {{"name", "LocalMeshZML / " + stage}, {"variant", "native-zml-v1"}}},
                            {"classification", {{"format", "safetensors"}, {"modality", "image"}}},
                            {"entry", directory ? "" : utf8(canonical.filename())},
                            {"files", entries}};
            if (stage == "dinov3") {
                auto catalog = read_json(root / "app/model-catalog.json");
                for (auto &item : catalog.at("models"))
                    if (item.at("stage") == "dinov3" && entries.at(0).at("sha256") == item.at("sha256")) {
                        package["identity"]["repository"] = item.at("repository");
                        package["identity"]["revision"] = item.at("revision");
                        package["identity"].erase("variant");
                    }
            }
            auto id =
                "lmz-register-" + cymcp::sha256(utf8(canonical) + entries.dump() + statistics).substr(0, 48);
            auto install = call(
                hub, "models_register",
                {{"root", utf8(parent)}, {"package", package}, {"verify", "hashes"}, {"idempotencyKey", id}});
            auto result = await(hub, install, cancellation);
            records.push_back(
                {{"stage", stage}, {"status", "ready"}, {"path", utf8(canonical)}, {"registration", result}});
        } catch (const cymcp::Error &error) {
            if (cancellation.cancelled())
                throw;
            records.push_back(
                {{"stage", stage}, {"status", "error"}, {"code", error.code}, {"message", error.what()}});
        }
    }
    write_json(cache_file, cache);
    bool errors = false;
    for (auto &record : records)
        if (record.at("status") != "ready")
            errors = true;
    return {{"state", errors ? "CompletedWithErrors" : "Completed"},
            {"service", state},
            {"models", records},
            {"detected", records.size()}};
}
Json install_models(RunContext &context, const fs::path &root, const Json &parameters,
                    const std::string &credential) {
    if (!parameters.value("license_accepted", false))
        throw cymcp::Error("LicenseAcceptanceRequired",
                           "Review the separate model licences before downloading");
    auto tier = parameters.value("tier", "draft");
    auto catalog = read_json(root / "app/model-catalog.json");
    auto descriptor = root / "app" / path(catalog.at("pipeline"));
    if (cymcp::sha256_file(descriptor, context.cancel) != catalog.at("pipeline_sha256").get<std::string>())
        throw cymcp::Error("IntegrityError", "Bundled pipeline descriptor changed");
    cytools::ModelHub hub(options(root));
    call(hub, "hub_status");
    std::vector<Json> selected;
    for (auto &item : catalog.at("models")) {
        auto applicability = item.value("tier", "all");
        if (applicability == "all" ||
            (tier == "draft" ? applicability == "draft" : applicability == "standard"))
            selected.push_back(item);
    }
    Json installed = Json::object();
    auto installation_file = root / "data/settings/installed-models.json";
    if (fs::is_regular_file(installation_file))
        installed = read_json(installation_file);
    std::size_t index = 0;
    for (auto &item : selected) {
        context.check();
        auto stage = item.at("stage").get<std::string>();
        auto exact = requirement(item);
        auto check = call(hub, "models_check", exact);
        auto status = check.value("status", "unknown");
        if (status != "ready") {
            if (status != "absent" && status != "installing")
                throw cymcp::Error("ModelNotReady",
                                   stage + ": " + status + "; verify or repair the shared installation");
            if (item.value("gated", false) && credential.empty())
                throw cymcp::Error("ProviderAccessRequired",
                                   "DINOv3 requires provider approval and a local Hugging Face read token, "
                                   "or a registered existing checkpoint. " +
                                       item.at("url").get<std::string>());
            Json request = {{"repository", item.at("repository")},
                            {"revision", item.at("revision")},
                            {"file", item.at("file")},
                            {"sha256", item.at("sha256")},
                            {"idempotencyKey", "localmeshzml-v1-" + item.at("sha256").get<std::string>()}};
            auto ticket = hub.install(request, credential);
            await(hub, ticket, context.cancel, [&](const Json &job) {
                double done = job.value("done", 0.0),
                       total = job.value("total", item.at("size").get<double>());
                float fraction = total > 0 ? float(std::clamp(done / total, 0.0, 1.0)) : 0;
                context.progress(60 * (float(index) + fraction) / selected.size(),
                                 "Downloading " + stage + " (CyModelHub)");
            });
            check = call(hub, "models_check", exact);
        }
        auto file = resolved(check);
        installed[stage] = {{"path", utf8(file)},
                            {"sha256", item.at("sha256")},
                            {"repository", item.at("repository")},
                            {"revision", item.at("revision")},
                            {"file", item.at("file")}};
        write_json(installation_file, installed);
        context.progress(60 * float(++index) / selected.size(), "Available: " + stage);
    }
    auto config = configuration(root);
    config.descriptor = descriptor;
    if (auto dino = installed.find("dinov3"); dino != installed.end())
        config.stages["dinov3"].weights = path(dino->at("path"));
    write_json(root / "data/settings/zml-runtime.json", config.json());
    Json prepared = Json::array();
    if (parameters.value("prepare", true)) {
        for (auto &item : selected) {
            context.check();
            auto stage = item.at("stage").get<std::string>();
            if (stage == "dinov3")
                continue;
            bool vae = stage == "shape_decode" || stage == "texture_decode";
            auto destination = root / "data/models/prepared" / (stage + (vae ? "" : ".safetensors"));
            auto source = path(installed.at(stage).at("path"));
            fs::path metadata;
            if (item.contains("model_config")) {
                metadata = root / "app" / path(item.at("model_config"));
                if (cymcp::sha256_file(metadata, context.cancel) !=
                    item.at("config_sha256").get<std::string>())
                    throw cymcp::Error("IntegrityError", "Bundled model config changed: " + stage);
            }
            context.config = config;
            if (!fs::exists(destination)) {
                auto receipt = prepare_checkpoint(context, stage, source, metadata, destination);
                prepared.push_back(receipt);
            } else {
                auto receipt_file = destination.parent_path() / (stage + "-installation.json");
                if (!fs::is_regular_file(receipt_file) ||
                    read_json(receipt_file).value("source_sha256", "") !=
                        item.at("sha256").get<std::string>())
                    throw cymcp::Error("IntegrityError",
                                       "Existing prepared model has no matching source receipt: " + stage);
                if ((stage == "structure_flow" || stage.starts_with("shape_") && !vae ||
                     stage.starts_with("texture_") && !vae) &&
                    read_json(receipt_file).value("nativePreparationVersion", 0) < 2)
                    throw cymcp::Error("PreparationUpgradeRequired",
                                       "Prepare flow weights again with native preparation version 2: " +
                                           stage);
            }
            config.stages.at(stage).weights = destination;
            write_json(root / "data/settings/zml-runtime.json", config.json());
        }
    }
    context.progress(100, "Model installation completed");
    return {{"installed", true},
            {"prepared", parameters.value("prepare", true)},
            {"models", installed},
            {"receipts", prepared},
            {"pipeline_descriptor", utf8(descriptor)}};
}
} // namespace lm
