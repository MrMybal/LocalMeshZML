// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <localmesh/native.hpp>
#include <set>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace lm {
namespace {
Json object_schema(Json properties = Json::object(), Json required = Json::array()) {
    return {{"type", "object"},
            {"properties", std::move(properties)},
            {"required", std::move(required)},
            {"additionalProperties", false}};
}
Json field(std::string type, Json value = nullptr) {
    Json j = {{"type", type}};
    if (!value.is_null())
        j["default"] = value;
    return j;
}
bool terminal(const Json &j) {
    auto s = j.value("state", "");
    return s == "Completed" || s == "Failed" || s == "Cancelled";
}
Json inline_schema(Json schema, const Json &root, int depth = 0) {
    if (depth > 40)
        throw cymcp::Error("InvalidSchema", "Recursive schema");
    if (schema.is_object()) {
        if (schema.contains("$ref")) {
            auto ref = schema.at("$ref").get<std::string>();
            if (ref.rfind("#/", 0) != 0)
                throw cymcp::Error("InvalidSchema", "Only local schema references are accepted");
            return inline_schema(root.at(Json::json_pointer(ref.substr(1))), root, depth + 1);
        }
        schema.erase("$id");
        schema.erase("$defs");
        for (auto &[k, v] : schema.items())
            v = inline_schema(v, root, depth + 1);
    } else if (schema.is_array())
        for (auto &v : schema)
            v = inline_schema(v, root, depth + 1);
    return schema;
}
Json defaults(Json value, const Json &schema) {
    auto properties = schema.value("properties", Json::object());
    if (value.is_object())
        for (auto &[k, s] : properties.items()) {
            if (!value.contains(k) && s.contains("default"))
                value[k] = s.at("default");
            if (value.contains(k))
                value[k] = defaults(value[k], s);
        }
    return value;
}
bool purge_job(Json &job, const fs::path &root) {
    std::error_code error;
    auto workspace = path(job.at("workspace"));
    auto resolved = fs::weakly_canonical(workspace, error);
    auto expected = fs::weakly_canonical(root / "data/jobs", error);
    if (error || resolved.parent_path() != expected) {
        job["cleanupError"] = "Refused cleanup outside the canonical jobs root";
        return false;
    }
    fs::remove_all(workspace, error);
    if (error) {
        job["cleanupError"] = error.message();
        return false;
    }
    job["artifactsDeleted"] = true;
    job["outputs"] = nullptr;
    job["parameters"] = Json::object();
    job.erase("cleanupError");
    return true;
}
Json estimate(const Json &p) {
    return {{"ramBytes", p.value("tier", "draft") == "draft" ? uint64_t(12) * 1024 * 1024 * 1024
                                                             : uint64_t(24) * 1024 * 1024 * 1024},
            {"diskBytes", p.value("tier", "draft") == "draft" ? uint64_t(8) * 1024 * 1024 * 1024
                                                              : uint64_t(16) * 1024 * 1024 * 1024},
            {"vramEstimateKnown", false},
            {"note", "Host estimates only; ZML compiled graph memory depends on weights and sparse rows."}};
}
} // namespace
Json manifest() {
#ifdef _WIN32
    constexpr auto standalone = "LocalMeshZML.exe";
    constexpr auto executable = "LocalMeshZML-cli.exe --cli";
#else
    constexpr auto standalone = "LocalMeshZML";
    constexpr auto executable = "LocalMeshZML-cli --cli";
#endif
    Json properties = {
        {"image", field("string")},
        {"tier",
         {{"type", "string"}, {"enum", Json::array({"draft", "standard", "high"})}, {"default", "draft"}}},
        {"seed", {{"type", "integer"}, {"minimum", -1}, {"maximum", 2147483647}, {"default", -1}}},
        {"fill_holes", field("boolean", true)},
        {"export_quads", field("boolean", false)},
        {"target_faces",
         {{"type", "integer"},
          {"default", 50000},
          {"anyOf", Json::array({{{"const", 0}}, {{"minimum", 4}, {"maximum", 2000000}}})}}},
        {"real_size_mm", {{"type", "number"}, {"exclusiveMinimum", 0}}},
        {"texture_size", {{"type", "integer"}, {"minimum", 64}, {"maximum", 8192}}}};
    properties["image"]["minLength"] = 1;
    properties["image"]["description"] =
        "Absolute local PNG/JPEG/BMP image; automatically copied into the private task workspace.";
    for (auto k : {"steps_structure", "steps_shape", "steps_texture"})
        properties[k] = {{"type", "integer"}, {"minimum", 1}, {"maximum", 200}};
    for (auto k : {"shape_guidance", "texture_guidance"})
        properties[k] = {{"type", "number"}, {"minimum", 0}, {"maximum", 30}};
    Json output = {{"type", "object"},
                   {"properties",
                    {{"mesh_file", field("string")},
                     {"mimeType", {{"const", "model/gltf-binary"}}},
                     {"report_file", field("string")},
                     {"seed", field("integer")},
                     {"faces", field("integer")},
                     {"source_faces", field("integer")},
                     {"geometry_processing", field("object")},
                     {"vertices", field("integer")},
                     {"quad_obj", field("string")},
                     {"quad_count", field("integer")},
                     {"tier", field("string")},
                     {"resolution", field("integer")},
                     {"latent_cells", field("integer")},
                     {"decoded_cells", field("integer")},
                     {"backend", field("string")},
                     {"pjrt", field("string")},
                     {"device", field("string")},
                     {"native", {{"const", true}}},
                     {"placements", {{"type", "array"}}},
                     {"seconds", field("number")}}},
                   {"required", Json::array({"mesh_file", "mimeType", "report_file", "seed", "faces",
                                             "vertices", "placements"})},
                   {"additionalProperties", false}};
    Json operations = Json::array();
    auto op = [&](std::string id, std::string name, std::string description, Json input, Json out,
                  bool progress) {
        operations.push_back({{"id", id},
                              {"name", name},
                              {"description", description},
                              {"inputSchema", input},
                              {"outputSchema", out},
                              {"resourceRequirements", Json::object()},
                              {"supportedBackends", Json::array()},
                              {"permissions", Json::array()},
                              {"canRunAsync", true},
                              {"canCancel", true},
                              {"supportsProgress", progress}});
    };
    op("generate", "Generate mesh",
       "Generate a textured GLB using native ZML inference. Poll the job until Completed; export results "
       "before finishing an AI task.",
       object_schema(properties, Json::array({"image"})), output, true);
    op("diagnose", "Inspect ZML runtime",
       "Inspect configured native probes and prepared model files; this does not prove numerical parity or "
       "hardware availability.",
       object_schema({{"tier", properties["tier"]}}), {{"type", "object"}}, false);
    op("prepare_stage", "Prepare native weights",
       "Convert a local original checkpoint to the ZML layout without Python. This explicitly installs "
       "persistent model weights outside task cleanup.",
       object_schema(
           {{"stage",
             {{"type", "string"},
              {"enum", Json::array({"birefnet_hr", "structure", "structure_flow", "shape_512", "shape_1024",
                                    "texture_512", "texture_1024", "shape_decode", "texture_decode"})}}},
            {"checkpoint", field("string")},
            {"model_config", field("string", "")}},
           Json::array({"stage", "checkpoint"})),
       {{"type", "object"}}, true);
    op("install_models", "Install model pack",
       "Download exact pinned model artifacts through CyToolsCore's native CyModelHub client and optionally "
       "prepare their ZML checkpoints. Persistent models are never deleted with task files.",
       object_schema({{"tier",
                       {{"type", "string"},
                        {"enum", Json::array({"draft", "standard", "high"})},
                        {"default", "draft"}}},
                      {"license_accepted", field("boolean", false)},
                      {"prepare", field("boolean", true)}}),
       {{"type", "object"}}, true);
    operations.back()["permissions"] = Json::array({"network", "filesystemExternal"});
    op("model_hub_sync", "Synchronize local models",
       "Rescan persistent configured checkpoints and register them in place with the optional shared native "
       "model service.",
       object_schema(), {{"type", "object"}}, false);
    op("model_hub_sync_status", "Shared model status",
       "Read startup model detection and registration status.", object_schema(), {{"type", "object"}}, false);
    return {
        {"schemaVersion", 1},
        {"protocolVersion", "1.0"},
        {"id", "cy.tool.localmeshzml"},
        {"name", "LocalMeshZML"},
        {"version", "0.1.0"},
        {"description",
         "Native LocalMesh desktop using ZML, CyToolsCore C++ and CyUI. No Python or PyTorch runtime."},
        {"vendor", "Cyberalien"},
        {"author", "Cyberalien"},
        {"license", "Apache-2.0"},
        {"executable", executable},
        {"standaloneExecutable", standalone},
        {"categories", Json::array({"3d"})},
        {"tags", Json::array({"ZML", "native", "mesh"})},
        {"capabilities", Json::array({"jobs", "cancellation"})},
        {"platforms", Json::array({{{"os", "Windows"},
                                    {"architecture", "x64"},
                                    {"status", "Experimental"},
                                    {"computeBackends", Json::array({"CPU", "CUDA", "ROCm", "Vulkan"})}},
                                   {{"os", "Linux"},
                                    {"architecture", "x64"},
                                    {"status", "Experimental"},
                                    {"computeBackends", Json::array({"CPU", "CUDA", "ROCm", "Vulkan"})}}})},
        {"interfaces", Json::array({"Native", "CLI", "HTTP", "MCP", "ImGui"})},
        {"runtimeRequirements", Json::array()},
        {"concurrency", {{"policy", "Sequential"}, {"maxWorkers", 1}}},
        {"backends", Json::array()},
        {"operations", operations}};
}
struct Runtime::Lifetime {
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit Lifetime(const fs::path &file) {
        handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            throw cymcp::Error("Busy", "Another LocalMeshZML host owns this data directory");
    }
    ~Lifetime() {
        if (handle != INVALID_HANDLE_VALUE)
            CloseHandle(handle);
    }
#else
    int handle = -1;
    explicit Lifetime(const fs::path &file) {
        handle = ::open(file.c_str(), O_CREAT | O_RDWR, 0600);
        if (handle < 0 || flock(handle, LOCK_EX | LOCK_NB)) {
            if (handle >= 0)
                ::close(handle);
            throw cymcp::Error("Busy", "Another LocalMeshZML host owns this data directory");
        }
    }
    ~Lifetime() {
        if (handle >= 0) {
            flock(handle, LOCK_UN);
            ::close(handle);
        }
    }
#endif
};
struct Runtime::Job {
    Json data;
    cymcp::Cancellation cancellation;
    Config config;
    std::string credential;
    cymcp::Clock::time_point queue_deadline = cymcp::Clock::time_point::max();
    double execution_timeout = 0;
    int priority = 3;
};
Runtime::Runtime(fs::path r, GenerationMemory memory)
    : root(fs::absolute(std::move(r))), generation_memory_(memory) {
    background_policy();
    fs::create_directories(root / "data/jobs");
    fs::create_directories(root / "data/settings");
    lifetime_ = std::make_unique<Lifetime>(root / "data/runtime.lock");
    auto request_schema = read_json(root / "app/schemas/request.schema.json");
    for (auto &branch : request_schema.at("allOf")) {
        auto method = branch.at("if").at("properties").at("method").at("const").get<std::string>();
        controls_[method] = inline_schema(branch.at("then").at("properties").at("params"), request_schema);
        cymcp::check_schema(controls_.at(method));
    }
    thread_ = std::thread([this] { work(); });
    if (fs::is_regular_file(root / "app/model-catalog.json"))
        model_thread_ = std::thread([this] { model_work(); });
    else
        model_status_ = {{"state", "NotConfigured"}};
}
Runtime::~Runtime() {
    close();
}
void Runtime::close() {
    {
        std::lock_guard lock(mutex_);
        if (stopping_)
            return;
        stopping_ = true;
        model_cancellation_.cancel();
        std::fill(provider_credential_.begin(), provider_credential_.end(), '\0');
        provider_credential_.clear();
        for (auto &[k, j] : jobs_)
            if (!terminal(j->data))
                j->cancellation.cancel();
    }
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
    if (model_thread_.joinable())
        model_thread_.join();
    std::lock_guard lock(mutex_);
    for (auto &[id, s] : sessions_)
        if (s.temporary)
            for (auto &[k, j] : jobs_)
                if (j->data["sessionId"] == id) {
                    purge_job(j->data, root);
                }
    lifetime_.reset();
}
std::string Runtime::session(const std::string &principal, bool temporary) {
    std::lock_guard lock(mutex_);
    auto id = identifier();
    sessions_[id] = {principal, temporary, false};
    return id;
}
Json Runtime::job(const std::string &principal, const std::string &id) {
    std::lock_guard lock(mutex_);
    auto it = jobs_.find(id);
    if (it == jobs_.end() || it->second->data["clientId"] != principal)
        throw cymcp::Error("AccessDenied", "Job is not owned by this client");
    return it->second->data;
}
void Runtime::cancel(const std::string &principal, const std::string &id) {
    std::lock_guard lock(mutex_);
    auto it = jobs_.find(id);
    if (it == jobs_.end() || it->second->data["clientId"] != principal)
        throw cymcp::Error("AccessDenied", "Job is not owned by this client");
    if (!terminal(it->second->data)) {
        it->second->cancellation.cancel();
        it->second->data["state"] = "Cancelling";
    }
    cv_.notify_all();
}
Json Runtime::submit(const std::string &principal, const std::string &session_id,
                     const std::string &operation, Json parameters, Json options) {
    auto effective = manifest();
    Json descriptor;
    for (auto &op : effective.at("operations"))
        if (op.at("id") == operation)
            descriptor = op;
    if (descriptor.is_null())
        throw cymcp::Error("UnknownOperation", operation);
    parameters = defaults(parameters, descriptor.at("inputSchema"));
    cymcp::validate(parameters, descriptor.at("inputSchema"));
    Config config;
    auto cfg = root / "data/settings/zml-runtime.json";
    if (fs::is_regular_file(cfg))
        config = Config::from_json(read_json(cfg), cfg.parent_path());
    std::lock_guard lock(mutex_);
    auto s = sessions_.find(session_id);
    if (s == sessions_.end() || s->second.owner != principal || s->second.closing)
        throw cymcp::Error("AccessDenied", "Session is not owned by this client or is closing");
    if (stopping_)
        throw cymcp::Error("Closing", "Runtime is stopping");
    auto j = std::make_shared<Job>();
    auto id = identifier();
    j->config = std::move(config);
    if (operation == "install_models") {
        j->credential = provider_credential_;
        if (j->credential.empty()) {
            auto value = std::getenv("HF_TOKEN");
            if (value)
                j->credential = value;
        }
    }
    j->data = {{"jobId", id},
               {"clientId", principal},
               {"sessionId", session_id},
               {"workspaceId", id},
               {"workspace", utf8(root / "data/jobs" / id)},
               {"toolId", "cy.tool.localmeshzml"},
               {"operationId", operation},
               {"backendId", ""},
               {"modelId", ""},
               {"createdAt", timestamp()},
               {"startedAt", nullptr},
               {"finishedAt", nullptr},
               {"parameters", parameters},
               {"priority", "Normal"},
               {"state", "Queued"},
               {"progress", {{"percent", 0}}},
               {"outputs", nullptr},
               {"error", nullptr}};
    auto priority = options.value("priority", "Normal");
    const std::map<std::string, int> priorities = {{"Critical", 0}, {"Interactive", 1}, {"High", 2},
                                                   {"Normal", 3},   {"Low", 4},         {"Background", 5}};
    j->priority = priorities.at(priority);
    j->data["priority"] = priority;
    if (options.contains("queueTimeout"))
        j->queue_deadline =
            cymcp::Clock::now() +
            std::chrono::milliseconds(int64_t(options.at("queueTimeout").get<double>() * 1000));
    j->execution_timeout = options.value("executionTimeout", 0.0);
    jobs_[id] = j;
    queue_.push_back(j);
    std::stable_sort(queue_.begin(), queue_.end(),
                     [](const auto &a, const auto &b) { return a->priority < b->priority; });
    cv_.notify_all();
    return j->data;
}
void Runtime::work() {
    for (;;) {
        std::shared_ptr<Job> j;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stopping_)
                    return;
                continue;
            }
            j = queue_.front();
            queue_.pop_front();
            j->data["state"] = "Running";
            j->data["startedAt"] = timestamp();
        }
        auto workspace = path(j->data.at("workspace"));
        std::unique_lock workload(workload_mutex_);
        Json outputs, error = nullptr;
        std::string state = "Completed";
        MemoryWatch memory(j->cancellation);
        try {
            if (cymcp::Clock::now() > j->queue_deadline)
                throw cymcp::Error("QueueTimeout", "Queue deadline exceeded");
            if (j->execution_timeout > 0)
                j->cancellation.deadline =
                    cymcp::Clock::now() + std::chrono::milliseconds(int64_t(j->execution_timeout * 1000));
            j->cancellation.check();
            fs::create_directories(workspace / "logs");
            auto logfile = workspace / "logs/worker.log";
            RunContext context{j->config, workspace, j->cancellation,
                               [&](float percent, const std::string &step) {
                                   j->cancellation.check();
                                   std::lock_guard lock(mutex_);
                                   j->data["progress"] = {{"percent", std::clamp(percent, 0.f, 100.f)},
                                                          {"currentStep", step}};
                               },
                               [&](const std::string &line) {
                                   std::ofstream out(logfile, std::ios::app);
                                   out << cymcp::redact_error_message(
                                              line, j->credential.empty()
                                                        ? std::vector<std::string>{}
                                                        : std::vector<std::string>{j->credential})
                                       << '\n';
                               }};
            context.generation_memory = generation_memory_;
            if (j->data["operationId"] == "install_models") {
                outputs = install_models(context, root, j->data.at("parameters"), j->credential);
                rescan_models();
            } else if (j->data["operationId"] == "model_hub_sync") {
                rescan_models();
                outputs = model_status();
            } else if (j->data["operationId"] == "model_hub_sync_status")
                outputs = model_status();
            else if (j->data["operationId"] == "diagnose")
                outputs = diagnose(j->config, j->data.at("parameters").value("tier", "draft"));
            else if (j->data["operationId"] == "prepare_stage") {
                auto parameters = j->data.at("parameters");
                std::string stage = parameters.at("stage");
                bool vae = stage == "shape_decode" || stage == "texture_decode";
                auto destination = root / "data/models/prepared" / (stage + (vae ? "" : ".safetensors"));
                outputs = prepare_checkpoint(context, stage, path(parameters.at("checkpoint")),
                                             path(parameters.value("model_config", "")), destination);
                auto settings = root / "data/settings/zml-runtime.json";
                auto config = j->config;
                config.stages.at(stage).weights = destination;
                write_json(settings, config.json());
            } else {
                auto parameters = j->data.at("parameters");
                auto source = fs::weakly_canonical(fs::absolute(path(parameters.at("image"))));
                auto jobs_root = fs::weakly_canonical(root / "data/jobs");
                auto relative = source.lexically_relative(jobs_root);
                if (!relative.empty() && *relative.begin() != "..") {
                    std::lock_guard access(mutex_);
                    auto owner = jobs_.find(utf8(*relative.begin()));
                    if (owner == jobs_.end() || owner->second->data["clientId"] != j->data["clientId"])
                        throw cymcp::Error("AccessDenied", "Input belongs to another client's private job");
                }
                if (!fs::is_regular_file(source) || fs::file_size(source) > 128 * 1024 * 1024)
                    throw cymcp::Error("InvalidImage", "Select a regular image of at most 128 MiB");
                auto snapshot = context.file("inputs/" + identifier() + utf8(source.extension()));
                std::ifstream input(source, std::ios::binary);
                std::ofstream output(snapshot, std::ios::binary);
                std::vector<char> buffer(64 * 1024);
                uint64_t copied = 0;
                while (input) {
                    j->cancellation.check();
                    input.read(buffer.data(), buffer.size());
                    auto n = input.gcount();
                    copied += uint64_t(n);
                    if (copied > 128 * 1024 * 1024)
                        throw cymcp::Error("InputTooLarge", "Image changed during import");
                    output.write(buffer.data(), n);
                }
                output.close();
                if (!input.eof() || !output)
                    throw cymcp::Error("ImportFailed", "Could not create a private input snapshot");
                parameters["image"] = utf8(snapshot);
                write_json(context.file("inputs/provenance.json"),
                           {{"source", utf8(source)}, {"snapshot", utf8(snapshot)}, {"bytes", copied}});
                outputs = generate(context, parameters);
                auto descriptor = manifest();
                cymcp::validate(outputs, descriptor.at("operations").at(0).at("outputSchema"));
            }
            j->cancellation.check();
        } catch (const cymcp::Error &e) {
            state = memory.pressured() ? "Failed" : j->cancellation.cancelled() ? "Cancelled" : "Failed";
            error = {{"code", memory.pressured() ? "ResourcePressure" : e.code},
                     {"message",
                      cymcp::redact_error_message(e.what(), j->credential.empty()
                                                                ? std::vector<std::string>{}
                                                                : std::vector<std::string>{j->credential})},
                     {"recoverable", true}};
        } catch (const std::exception &e) {
            state = j->cancellation.cancelled() ? "Cancelled" : "Failed";
            error = {{"code", "GenerationFailed"},
                     {"message",
                      cymcp::redact_error_message(e.what(), j->credential.empty()
                                                                ? std::vector<std::string>{}
                                                                : std::vector<std::string>{j->credential})},
                     {"recoverable", true}};
        }
        memory.stop();
        if (memory.pressured()) {
            state = "Failed";
            error = {{"code", "ResourcePressure"},
                     {"message", "Stopped to preserve available memory for other applications"},
                     {"recoverable", true}};
        }
        std::fill(j->credential.begin(), j->credential.end(), '\0');
        j->credential.clear();
        std::error_code ec;
        fs::remove_all(workspace / "inputs", ec);
        fs::remove_all(workspace / "tensors", ec);
        fs::remove_all(workspace / "scratch", ec);
        {
            std::lock_guard lock(mutex_);
            j->data["state"] = state;
            j->data["outputs"] = state == "Completed" ? outputs : Json(nullptr);
            j->data["error"] = error;
            j->data["finishedAt"] = timestamp();
            write_json(workspace / "job.json", j->data);
            auto s = sessions_.find(j->data.at("sessionId"));
            if (s != sessions_.end() && s->second.closing && s->second.temporary) {
                purge_job(j->data, root);
            }
        }
        cv_.notify_all();
    }
}
Json Runtime::request(const std::string &actor, const std::string &method, const Json &p) {
    if (actor.empty())
        throw cymcp::Error("AccessDenied", "Authenticated host identity required");
    if (!controls_.contains(method))
        throw cymcp::Error("UnsupportedOperation", method);
    cymcp::validate(p, controls_.at(method));
    auto descriptor = manifest();
    if (method == "DescribeTool")
        return descriptor;
    if (method == "GetCapabilities")
        return {{"native", true},
                {"pythonRequired", false},
                {"concurrency", "Sequential"},
                {"resourcePolicy", background_policy()},
                {"operations", descriptor["operations"]}};
    if (method == "ListOperations")
        return descriptor.at("operations");
    if (method == "DescribeOperation") {
        for (auto &op : descriptor.at("operations"))
            if (op.at("id") == p.at("operationId"))
                return op;
        throw cymcp::Error("UnknownOperation", "Unknown operation");
    }
    if (method == "ListBackends" || method == "ListModels")
        return Json::array();
    if (method == "Diagnose") {
        auto cfg = root / "data/settings/zml-runtime.json";
        return fs::is_regular_file(cfg)
                   ? diagnose(Config::from_json(read_json(cfg), cfg.parent_path()), "draft")
                   : Json{{"ready", false},
                          {"error", "Configure ZML probes and weights in the desktop interface."}};
    }
    if (method == "CreateSession")
        return {{"sessionId", session(actor, p.value("temporary", true))}};
    if (method == "GetJob")
        return job(actor, p.at("jobId"));
    if (method == "CancelJob") {
        cancel(actor, p.at("jobId"));
        return job(actor, p.at("jobId"));
    }
    if (method == "SubmitJob") {
        if (!p.value("backendId", "").empty() || !p.value("modelId", "").empty())
            throw cymcp::Error("InvalidParameters",
                               "Choose the ZML device and model paths in host runtime settings");
        return submit(actor, p.at("sessionId"), p.at("operationId"), p.at("parameters"), p);
    }
    if (method == "EstimateResources")
        return estimate(p.value("parameters", Json::object()));
    if (method == "CanRun") {
        auto schema =
            request(actor, "DescribeOperation", {{"operationId", p.at("operationId")}}).at("inputSchema");
        cymcp::validate(defaults(p.at("parameters"), schema), schema);
        return {{"canRun", true},
                {"resources", estimate(p.at("parameters"))},
                {"note", "Model files are checked when the job starts."}};
    }
    if (method == "ListJobs") {
        std::lock_guard lock(mutex_);
        Json out = Json::array();
        for (auto &[id, j] : jobs_)
            if (j->data["clientId"] == actor)
                out.push_back(j->data);
        return out;
    }
    if (method == "GetRuntimeStatus") {
        std::lock_guard lock(mutex_);
        return {{"state", stopping_ ? "Stopping" : "Ready"},
                {"queued", queue_.size()},
                {"native", true},
                {"pythonRequired", false}};
    }
    if (method == "GetEvents")
        return {{"events", Json::array()}, {"nextSequence", 0}};
    if (method == "KeepTaskAlive") {
        std::lock_guard lock(mutex_);
        auto it = sessions_.find(p.at("sessionId"));
        if (it == sessions_.end() || it->second.owner != actor || it->second.closing)
            throw cymcp::Error("AccessDenied", "Unknown or closing task");
        return {{"sessionId", p.at("sessionId")}};
    }
    if (method == "FinishTask" || method == "CloseSession") {
        std::lock_guard lock(mutex_);
        auto id = p.at("sessionId").get<std::string>();
        auto it = sessions_.find(id);
        if (it == sessions_.end() || it->second.owner != actor)
            throw cymcp::Error("AccessDenied", "Unknown task");
        it->second.closing = true;
        bool pending = false;
        for (auto &[key, j] : jobs_)
            if (j->data["sessionId"] == id) {
                if (!terminal(j->data)) {
                    j->cancellation.cancel();
                    pending = true;
                } else if (it->second.temporary) {
                    auto w = path(j->data.at("workspace"));
                    if (w.parent_path() != root / "data/jobs")
                        throw cymcp::Error("InvalidWorkspace", "Refused task cleanup outside jobs root");
                    purge_job(j->data, root);
                }
            }
        return {{"sessionId", id}, {"pending", pending}, {"finished", !pending}};
    }
    if (method == "ExportJob") {
        auto data = job(actor, p.at("jobId"));
        if (data.at("state") == "Failed" && data.at("error").is_object())
            throw cymcp::Error(data.at("error").value("code", "GenerationFailed"),
                               data.at("error").value("message", "Generation failed"));
        if (data.at("state") != "Completed" || data.value("artifactsDeleted", false))
            throw cymcp::Error("InvalidState", "Only completed retained jobs can be exported");
        auto directory = path(p.at("destination"));
        if (!directory.is_absolute())
            throw cymcp::Error("InvalidDestination", "Export needs an absolute path");
        auto bundle = directory / ("LocalMeshZML-" + data.at("jobId").get<std::string>());
        if (fs::exists(bundle))
            throw cymcp::Error("DestinationExists", utf8(bundle));
        fs::create_directories(bundle);
        auto outputs = data.at("outputs");
        auto workspace = path(data.at("workspace"));
        for (auto &[k, v] : outputs.items())
            if (v.is_string()) {
                auto original = path(v.get<std::string>());
                if (original.is_absolute() && fs::is_regular_file(original) &&
                    original.parent_path() == workspace / "outputs") {
                    auto dest = bundle / original.filename();
                    fs::copy_file(original, dest);
                    v = utf8(dest);
                }
            }
        write_json(bundle / "report.json", outputs);
        return {{"jobId", data.at("jobId")}, {"directory", utf8(bundle)}, {"outputs", outputs}};
    }
    if (method == "ReleaseResources")
        return {{"released", true},
                {"native", true},
                {"note", "ZML subprocesses are released after every stage; running jobs retain ownership "
                         "until termination."}};
    throw cymcp::Error("UnsupportedOperation", method + " is not implemented by the native host");
}
Json Runtime::model_status() {
    std::lock_guard lock(mutex_);
    return model_status_;
}
void Runtime::rescan_models() {
    {
        std::lock_guard lock(mutex_);
        model_scan_requested_ = true;
    }
    cv_.notify_all();
}
void Runtime::set_provider_credential(std::string credential) {
    std::lock_guard lock(mutex_);
    std::fill(provider_credential_.begin(), provider_credential_.end(), '\0');
    provider_credential_ = std::move(credential);
}
void Runtime::model_work() {
    for (;;) {
        {
            std::lock_guard lock(mutex_);
            if (stopping_)
                return;
            model_scan_requested_ = false;
            model_status_ = {{"state", "Running"}};
        }
        Json status;
        try {
            std::unique_lock workload(workload_mutex_);
            model_cancellation_.check();
            status = synchronize_models(root, model_cancellation_);
        } catch (const cymcp::Error &error) {
            status = {{"state", error.code == "ServiceUnavailable" ? "Unavailable" : "CompletedWithErrors"},
                      {"code", error.code},
                      {"message", error.what()}};
        } catch (const std::exception &error) {
            status = {{"state", "CompletedWithErrors"}, {"message", error.what()}};
        }
        std::unique_lock lock(mutex_);
        model_status_ = status;
        if (stopping_)
            return;
        bool retry = status.value("state", "") == "Unavailable";
        if (retry)
            cv_.wait_for(lock, std::chrono::seconds(30), [&] { return stopping_ || model_scan_requested_; });
        else
            cv_.wait(lock, [&] { return stopping_ || model_scan_requested_; });
        if (stopping_)
            return;
    }
}
Json Runtime::host(const Json &envelope) {
    try {
        auto method = envelope.at("method").get<std::string>();
        Json result;
        if (method == "$bootstrap")
            result = {{"principal", "native-host"}, {"accessProfile", "free"}};
        else if (method == "$local_access")
            result = {{"principal", "native-loopback"}};
        else if (method == "$http_access")
            result = {{"accessProfile", "free"}};
        else if (method == "$set_access_profile") {
            if (envelope.at("accessProfile") != "free")
                throw cymcp::Error("UnsupportedProfile",
                                   "This native host currently implements Free loopback only");
            result = Json::object();
        } else if (method == "$authenticate")
            throw cymcp::Error("AccessDenied", "Protected profiles are not implemented");
        else if (method == "$authorize")
            result = true;
        else if (method == "$check_schema") {
            cymcp::check_schema(envelope.at("schema"));
            result = true;
        } else if (method == "$validate") {
            cymcp::validate(envelope.at("value"), envelope.at("schema"));
            result = true;
        } else if (method == "$schemas") {
            auto req = read_json(root / "app/schemas/request.schema.json");
            Json requests = Json::object();
            for (auto &branch : req.at("allOf")) {
                auto id = branch.at("if").at("properties").at("method").at("const").get<std::string>();
                requests[id] = inline_schema(branch.at("then").at("properties").at("params"), req);
            }
            auto job_schema = read_json(root / "app/schemas/job.schema.json");
            result = {{"requests", requests}, {"job", inline_schema(job_schema, job_schema)}};
        } else if (method == "$request") {
            auto &req = envelope.at("request");
            Json response = {{"protocolVersion", "1.0"}, {"id", req.value("id", Json(0))}};
            try {
                response["result"] =
                    request(envelope.at("principal"), req.at("method"), req.value("params", Json::object()));
            } catch (const cymcp::Error &e) {
                response["error"] = {{"code", e.code}, {"message", e.what()}, {"recoverable", true}};
            }
            result = response;
        } else
            throw cymcp::Error("UnsupportedOperation", method);
        return {{"result", result}};
    } catch (const cymcp::Error &e) {
        return {{"error", {{"code", e.code}, {"message", e.what()}, {"recoverable", true}}}};
    } catch (const std::exception &e) {
        return {{"error", {{"code", "InvalidRequest"}, {"message", e.what()}, {"recoverable", true}}}};
    }
}
} // namespace lm
