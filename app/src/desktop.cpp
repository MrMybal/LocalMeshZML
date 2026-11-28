// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cytools/modelhub.hpp>
#include <cyui/Core.h>
#include <future>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <imgui_stdlib.h>
#include <localmesh/form.hpp>
#include <localmesh/native.hpp>
#include <localmesh/viewer.hpp>
#include <sstream>

namespace lm {
namespace {
const char *label(const char *s) {
    static thread_local std::string text;
    text = cyui::trLabel(s);
    return text.c_str();
}
void paragraph(const char *s) {
    ImGui::PushTextWrapPos(0);
    cyui::textDim("%s", cyui::tr(s).c_str());
    ImGui::PopTextWrapPos();
}
struct Dialog {
    struct Reply {
        std::mutex mutex;
        bool ready = false;
        std::string selected, error;
    };
    // SDL may finish a platform dialog after the application window has closed.
    std::shared_ptr<Reply> reply;
    bool pending = false;
    std::function<void(fs::path)> callback;
    static void SDLCALL receive(void *userdata, const char *const *files, int) {
        std::unique_ptr<std::shared_ptr<Reply>> owner(static_cast<std::shared_ptr<Reply> *>(userdata));
        auto &self = **owner;
        std::lock_guard lock(self.mutex);
        if (!files)
            self.error = SDL_GetError();
        else if (files[0])
            self.selected = files[0];
        self.ready = true;
    }
    void choose(SDL_Window *window, bool save, bool folder, std::function<void(fs::path)> done) {
        if (pending)
            return;
        pending = true;
        reply = std::make_shared<Reply>();
        auto userdata = new std::shared_ptr<Reply>(reply);
        callback = std::move(done);
        if (folder)
            SDL_ShowOpenFolderDialog(receive, userdata, window, nullptr, false);
        else if (save)
            SDL_ShowSaveFileDialog(receive, userdata, window, nullptr, 0, nullptr);
        else
            SDL_ShowOpenFileDialog(receive, userdata, window, nullptr, 0, nullptr, false);
    }
    void poll() {
        std::function<void(fs::path)> done;
        std::string s, e;
        if (!reply)
            return;
        {
            std::lock_guard lock(reply->mutex);
            if (!reply->ready)
                return;
            pending = reply->ready = false;
            s = std::move(reply->selected);
            e = std::move(reply->error);
            done = std::move(callback);
        }
        reply.reset();
        if (!e.empty())
            throw cymcp::Error("DialogFailed", e);
        if (!s.empty())
            done(path(s));
    }
};

struct Host {
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    bool backend = false;
    ~Host() {
        if (backend) {
            ImGui_ImplSDLRenderer3_Shutdown();
            ImGui_ImplSDL3_Shutdown();
        }
        if (ImGui::GetCurrentContext())
            ImGui::DestroyContext();
        if (renderer)
            SDL_DestroyRenderer(renderer);
        if (window)
            SDL_DestroyWindow(window);
        SDL_Quit();
    }
    void init(bool hidden) {
        if (!SDL_Init(SDL_INIT_VIDEO))
            throw cymcp::Error("WindowFailed", SDL_GetError());
        window = SDL_CreateWindow("LocalMeshZML", 1440, 960,
                                  SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                      (hidden ? SDL_WINDOW_HIDDEN : 0));
        if (!window)
            throw cymcp::Error("WindowFailed", SDL_GetError());
        SDL_SetWindowMinimumSize(window, 960, 680);
        // Keep the native UI renderer and 3D preview in one GPU context.
        // An explicit driver choice (e.g. software/dummy captures) is respected.
        renderer = SDL_CreateRenderer(window, SDL_GetHint(SDL_HINT_RENDER_DRIVER) ? nullptr : "opengl");
        if (!renderer)
            renderer = SDL_CreateRenderer(window, nullptr);
        if (!renderer)
            throw cymcp::Error("RendererFailed", SDL_GetError());
        SDL_SetRenderVSync(renderer, hidden ? 0 : 1);
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer) || !ImGui_ImplSDLRenderer3_Init(renderer))
            throw cymcp::Error("RendererFailed", "ImGui SDL3 initialization failed");
        backend = true;
    }
};
} // namespace
int desktop(Runtime &runtime, const std::vector<std::string> &arguments) {
    std::string capture, test_language, open_mesh, test_theme, viewer_profile;
    int test_tab = -1;
    int max_frames = 0;
    for (std::size_t i = 0; i < arguments.size(); i++) {
        if (arguments[i] == "--capture" && i + 1 < arguments.size()) {
            capture = arguments[++i];
            max_frames = 16;
        } else if (arguments[i] == "--language" && i + 1 < arguments.size())
            test_language = arguments[++i];
        else if (arguments[i] == "--viewer-profile" && i + 1 < arguments.size()) {
            viewer_profile = arguments[++i];
            max_frames = 24;
        } else if (arguments[i] == "--open" && i + 1 < arguments.size())
            open_mesh = arguments[++i];
        else if (arguments[i] == "--theme" && i + 1 < arguments.size())
            test_theme = arguments[++i];
        else if (arguments[i] == "--tab" && i + 1 < arguments.size())
            test_tab = std::stoi(arguments[++i]);
        else if (arguments[i] == "--smoke-test")
            max_frames = 16;
        else
            throw cymcp::Error("InvalidArguments", "Unknown desktop argument: " + arguments[i]);
    }
    auto prefs_path = runtime.root / "data/settings/ui-preferences.json";
    Json prefs = {{"language", "en"},
                  {"theme", "mid-grey"},
                  {"font_scale", 1.f},
                  {"autosave_generation", false},
                  {"serve_local_api", false}};
    try {
        if (fs::is_regular_file(prefs_path))
            prefs.update(read_json(prefs_path));
    } catch (...) {
    }
    auto locale = read_json(runtime.root / "app/locales/native-fr.json");
    cyui::TranslationCatalog french = locale.get<cyui::TranslationCatalog>();
    cyui::registerTranslations("fr", french);
    if (!test_language.empty())
        prefs["language"] = test_language;
    if (!test_theme.empty())
        prefs["theme"] = test_theme;
    cyui::setLocale(prefs.value("language", "en").c_str());
    Host host;
    host.init(!capture.empty() || !viewer_profile.empty());
    cyui::Config appearance;
    auto theme = test_theme.empty() ? prefs.value("theme", "mid-grey") : test_theme;
    appearance.themeKey = theme.c_str();
    appearance.density = cyui::Density::comfortable;
    appearance.dpiScale = std::max(1.f, SDL_GetWindowDisplayScale(host.window));
    cyui::apply(appearance);
    cyui::loadFonts();
    ImGui::GetStyle().FontScaleMain = prefs.value("font_scale", 1.f);
    Form form;
    auto form_path = runtime.root / "data/settings/desktop.json";
    try {
        if (fs::is_regular_file(form_path))
            form.restore(read_json(form_path).at("parameters"));
    } catch (...) {
    }
    auto config_path = runtime.root / "data/settings/zml-runtime.json";
    Config config;
    try {
        auto source =
            fs::is_regular_file(config_path) ? config_path : runtime.root / "app/runtime-default.json";
        config = Config::from_json(read_json(source), source.parent_path());
    } catch (...) {
    }
    config.scratch = runtime.root / "data/scratch";
    std::string descriptor_field = utf8(config.descriptor);
    auto environment_fields = config.environment;
    std::string hub_executable;
    auto hub_settings = runtime.root / "data/settings/model-hub.json";
    try {
        if (fs::is_regular_file(hub_settings))
            hub_executable = read_json(hub_settings).value("serviceExecutable", "");
    } catch (...) {
    }
    std::map<std::string, std::pair<std::string, std::string>> stage_fields;
    for (auto name : {"birefnet_hr", "dinov3", "structure", "structure_flow", "shape_512", "shape_1024",
                      "texture_512", "texture_1024", "shape_decode", "texture_decode"}) {
        auto it = config.stages.find(name);
        stage_fields[name] = it == config.stages.end()
                                 ? std::pair<std::string, std::string>{"", ""}
                                 : std::pair{utf8(it->second.probe), utf8(it->second.weights)};
    }
    auto save_config = [&] {
        config.environment = environment_fields;
        for (auto it = config.environment.begin(); it != config.environment.end();)
            if (it->second.empty())
                it = config.environment.erase(it);
            else
                ++it;
        config.descriptor = path(descriptor_field);
        config.stages.clear();
        for (auto &[k, s] : stage_fields)
            if (!s.first.empty())
                config.stages[k] = {
                    fs::absolute(path(s.first)),
                    s.second.empty()
                        ? runtime.root / "data/models/prepared" /
                              (k + ((k == "shape_decode" || k == "texture_decode") ? "" : ".safetensors"))
                        : fs::absolute(path(s.second))};
        write_json(config_path, config.json());
    };
    auto actor = identifier();
    auto session = runtime.session(actor, false);
    Json current_job = nullptr;
    std::string error, diagnostics, log_text, seen_job, failed_seen, provider_token;
    bool model_licenses = false, pause_logs = false;
    std::future<std::string> clipboard_copy;
    auto last_poll = std::chrono::steady_clock::now();
    auto last_inspect = std::chrono::steady_clock::time_point{};
    bool configured_ready = false;
    Dialog dialog;
    Viewer viewer(host.renderer);
    if (!open_mesh.empty())
        viewer.open(path(open_mesh));
    else {
        try {
            auto last = runtime.root / "data/settings/last-result.json";
            if (fs::is_regular_file(last)) {
                auto mesh = path(read_json(last).at("mesh_file"));
                if (fs::is_regular_file(mesh))
                    viewer.open(mesh);
            }
        } catch (...) {
        }
    }
    bool open = true;
    int frames = 0, selected_tab = test_tab >= 0 ? test_tab : open_mesh.empty() ? 0 : 1;
    bool api = false;
    int port = 0;
    cytools::Communication communication([&](const Json &j) { return runtime.host(j); });
    if (prefs.value("serve_local_api", false)) {
        try {
            port = communication.start_http(0, "free");
            api = true;
        } catch (const std::exception &e) {
            error = e.what();
        }
    }
    auto recipe = [&] {
        Json value{{"format", "cytools-generation-config"},
                   {"schemaVersion", 1},
                   {"toolId", "cy.tool.localmeshzml"},
                   {"toolVersion", "0.1.0"},
                   {"operationId", "generate"},
                   {"parameters", form.parameters()},
                   {"backendId", ""},
                   {"modelId", ""},
                   {"validParameters", false},
                   {"uiState", Json::object()},
                   {"jobId", nullptr}};
        auto descriptor = manifest();
        try {
            cymcp::validate(value.at("parameters"), descriptor.at("operations").at(0).at("inputSchema"));
            value["validParameters"] = true;
        } catch (const std::exception &e) {
            value["validationMessage"] = e.what();
        }
        return value;
    };
    auto field_path = [&](const char *title, std::string &value, bool folder = false) {
        cyui::property(cyui::tr(title).c_str());
        ImGui::PushID(title);
        float available = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(std::max(cyui::dp(80), available - cyui::dp(48)));
        ImGui::InputText("##path", &value);
        ImGui::SameLine();
        if (cyui::iconButton(cyui::icon::folder, cyui::tr("Browse").c_str()))
            dialog.choose(host.window, false, folder, [&value](fs::path p) { value = utf8(p); });
        ImGui::PopID();
    };
    auto hub_check = std::async(std::launch::async, [] {
        try {
            cytools::ModelHub hub(
                {{"startService", false}, {"startTimeoutMs", 1000}, {"requestTimeoutMs", 2000}});
            return hub.call({{"command", "hub_status"}, {"arguments", Json::object()}}).dump(2);
        } catch (const std::exception &e) {
            return std::string(e.what());
        }
    });
    std::string hub_status;
    while (open) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                open = false;
            if (event.type == SDL_EVENT_DROP_FILE && event.drop.data) {
                auto p = path(event.drop.data);
                if (p.extension() == ".glb") {
                    viewer.open(p);
                    selected_tab = 1;
                } else
                    form.image = utf8(p);
            }
        }
        try {
            dialog.poll();
            if (std::chrono::steady_clock::now() - last_inspect > std::chrono::seconds(1)) {
                try {
                    config.validate(form.tier);
                    configured_ready = true;
                } catch (...) {
                    configured_ready = false;
                }
                last_inspect = std::chrono::steady_clock::now();
            }
            if (clipboard_copy.valid() &&
                clipboard_copy.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
                auto text = clipboard_copy.get();
                SDL_SetClipboardText(text.c_str());
            }
            if (hub_check.valid() &&
                hub_check.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready)
                hub_status = hub_check.get();
            if (current_job.is_object() &&
                std::chrono::steady_clock::now() - last_poll > std::chrono::milliseconds(100)) {
                current_job = runtime.job(actor, current_job.at("jobId"));
                last_poll = std::chrono::steady_clock::now();
                auto state = current_job.value("state", "");
                if (state == "Completed" && seen_job != current_job.at("jobId").get<std::string>()) {
                    seen_job = current_job.at("jobId");
                    if (current_job.at("outputs").contains("weights") &&
                        current_job.at("outputs").contains("stage")) {
                        auto stage = current_job["outputs"]["stage"].get<std::string>();
                        stage_fields.at(stage).second = current_job["outputs"]["weights"].get<std::string>();
                    }
                    if (current_job.at("outputs").contains("installed")) {
                        config = Config::from_json(read_json(config_path), config_path.parent_path());
                        descriptor_field = utf8(config.descriptor);
                        environment_fields = config.environment;
                        for (auto &[name, fields] : stage_fields) {
                            auto it = config.stages.find(name);
                            if (it != config.stages.end())
                                fields = {utf8(it->second.probe), utf8(it->second.weights)};
                        }
                    }
                    if (current_job.at("outputs").contains("mesh_file")) {
                        viewer.open(path(current_job["outputs"]["mesh_file"]));
                        write_json(runtime.root / "data/settings/last-result.json",
                                   current_job.at("outputs"));
                        selected_tab = 1;
                    }
                }
                if (state == "Failed" && failed_seen != current_job.at("jobId").get<std::string>()) {
                    failed_seen = current_job.at("jobId");
                    error = current_job.at("error").value("message", "Generation failed");
                }
                auto log_path = path(current_job.at("workspace")) / "logs/worker.log";
                if (!pause_logs && fs::is_regular_file(log_path)) {
                    std::ifstream f(log_path, std::ios::binary);
                    auto size = fs::file_size(log_path);
                    if (size > 2 * 1024 * 1024)
                        f.seekg(std::streamoff(size - 2 * 1024 * 1024));
                    std::ostringstream text;
                    text << f.rdbuf();
                    log_text = text.str();
                }
            }
        } catch (const std::exception &e) {
            error = e.what();
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        auto *viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::Begin("LocalMeshZML###main", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings);
        cyui::heading("LocalMeshZML", 1);
        ImGui::SameLine();
        cyui::badge(cyui::tr("Native ZML").c_str(), cyui::Tone::accent);
        paragraph("From a photograph to a textured 3D asset, entirely on your computer.");
        cyui::divider();
        bool active = current_job.is_object() && current_job.at("state") != "Completed" &&
                      current_job.at("state") != "Failed" && current_job.at("state") != "Cancelled";
        if (active) {
            auto status = current_job.value("progress", Json::object());
            cyui::progressBar(status.value("percent", 0.f) / 100, cyui::dp(-1, 18),
                              status.value("currentStep", "").c_str());
            if (cyui::dangerButton(label("Cancel current operation")))
                runtime.cancel(actor, current_job.at("jobId"));
        }
        if (!error.empty()) {
            auto preview = error.substr(0, 900);
            if (preview.size() < error.size())
                preview += "\n" + cyui::tr("See the application log for the complete diagnostic.");
            cyui::callout(cyui::Tone::error, preview.c_str());
            if (cyui::ghostButton(label("Dismiss")))
                error.clear();
        }
        if (ImGui::BeginTabBar("##navigation")) {
            auto tab = [&](const char *title, int index) {
                auto flags = selected_tab == index ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
                bool shown = ImGui::BeginTabItem(label(title), nullptr, flags);
                if (shown && selected_tab == index)
                    selected_tab = -1;
                return shown;
            };
            if (tab("Generate", 0)) {
                if (ImGui::BeginTable("##layout", 2, ImGuiTableFlags_Resizable)) {
                    ImGui::TableSetupColumn("##parameters", ImGuiTableColumnFlags_WidthStretch, .65f);
                    ImGui::TableSetupColumn("##information", ImGuiTableColumnFlags_WidthStretch, .35f);
                    ImGui::TableNextColumn();
                    cyui::beginCard("##reference", cyui::tr("Reference photograph").c_str());
                    if (cyui::beginProperties("##source")) {
                        field_path("Front image", form.image);
                        cyui::property(cyui::tr("Quality").c_str());
                        int tier = form.tier == "draft" ? 0 : form.tier == "standard" ? 1 : 2;
                        std::string names[] = {cyui::tr("Draft"), cyui::tr("Standard"), cyui::tr("Detailed")};
                        const char *choices[] = {names[0].c_str(), names[1].c_str(), names[2].c_str()};
                        if (ImGui::Combo("##tier", &tier, choices, 3))
                            form.tier = tier == 0 ? "draft" : tier == 1 ? "standard" : "high";
                        cyui::property(cyui::tr("Seed (-1: random)").c_str());
                        ImGui::InputInt("##seed", &form.seed);
                        cyui::property(cyui::tr("Fill structure holes").c_str());
                        cyui::toggleSwitch("##holes", &form.holes);
                        cyui::property(cyui::tr("Export dual-grid quads (OBJ)").c_str());
                        cyui::toggleSwitch("##quads", &form.quads);
                        cyui::endProperties();
                    }
                    cyui::endCard();
                    if (cyui::beginSection(cyui::trLabel("Advanced generation settings").c_str())) {
                        cyui::textFaint("%s",
                                        cyui::tr("Steps and atlas: zero uses the tier default.").c_str());
                        if (cyui::beginProperties("##advanced")) {
                            cyui::property(cyui::tr("Target triangles (0: keep all)").c_str());
                            if (ImGui::InputInt("##target-faces", &form.target_faces)) {
                                form.target_faces = std::clamp(form.target_faces, 0, 2000000);
                                if (form.target_faces > 0 && form.target_faces < 4)
                                    form.target_faces = 4;
                            }
                            for (auto item : {std::pair{"Structure steps", &form.ss},
                                              std::pair{"Shape steps", &form.shape},
                                              std::pair{"Texture steps", &form.tex},
                                              std::pair{"Texture atlas (pixels)", &form.texture}}) {
                                cyui::property(cyui::tr(item.first).c_str());
                                ImGui::PushID(item.first);
                                ImGui::InputInt("##value", item.second);
                                ImGui::PopID();
                            }
                            cyui::property(cyui::tr("Shape guidance").c_str());
                            ImGui::Checkbox(label("Override shape guidance"), &form.override_shape_guidance);
                            ImGui::SameLine();
                            ImGui::BeginDisabled(!form.override_shape_guidance);
                            ImGui::InputFloat("##shape-guidance", &form.shape_guidance);
                            ImGui::EndDisabled();
                            cyui::property(cyui::tr("Texture guidance").c_str());
                            ImGui::Checkbox(label("Override texture guidance"),
                                            &form.override_texture_guidance);
                            ImGui::SameLine();
                            ImGui::BeginDisabled(!form.override_texture_guidance);
                            ImGui::InputFloat("##tex-guidance", &form.texture_guidance);
                            ImGui::EndDisabled();
                            cyui::property(cyui::tr("Real size (mm)").c_str());
                            ImGui::InputFloat("##scale", &form.real_size);
                            cyui::endProperties();
                        }
                        cyui::endSection();
                    }
                    ImGui::BeginDisabled(active || dialog.pending || form.image.empty());
                    if (cyui::primaryButton(label("Generate 3D model"), cyui::dp(0, 42))) {
                        try {
                            save_config();
                            current_job = runtime.submit(actor, session, "generate", form.parameters());
                            error.clear();
                            write_json(form_path, {{"parameters", form.parameters()}});
                            if (prefs.value("autosave_generation", false)) {
                                auto r = recipe();
                                r["jobId"] = current_job.at("jobId");
                                write_json(runtime.root / "data/configurations/autosave" /
                                               (current_job.at("jobId").get<std::string>() + ".json"),
                                           r);
                            }
                        } catch (const std::exception &e) {
                            error = e.what();
                        }
                    }
                    ImGui::EndDisabled();
                    if (active) {
                        ImGui::SameLine();
                        if (cyui::dangerButton(label("Cancel")))
                            runtime.cancel(actor, current_job.at("jobId"));
                    }
                    if (current_job.is_object()) {
                        auto progress = current_job.value("progress", Json::object());
                        cyui::progressBar(progress.value("percent", 0.f) / 100, cyui::dp(-1, 20),
                                          progress.value("currentStep", "").c_str());
                        cyui::textDim("%s", cyui::tr(current_job.value("state", "").c_str()).c_str());
                        if (current_job.at("state") == "Completed" &&
                            current_job.at("outputs").contains("mesh_file")) {
                            if (cyui::button(label("Export result")))
                                dialog.choose(host.window, false, true, [&](fs::path directory) {
                                    try {
                                        runtime.request(actor, "ExportJob",
                                                        {{"jobId", current_job.at("jobId")},
                                                         {"destination", utf8(directory)}});
                                        cyui::notify(cyui::tr("Result exported").c_str(),
                                                     cyui::Tone::success);
                                    } catch (const std::exception &e) {
                                        error = e.what();
                                    }
                                });
                            cyui::textDim(
                                "%s", current_job.at("outputs").at("mesh_file").get<std::string>().c_str());
                        }
                    }
                    ImGui::TableNextColumn();
                    cyui::beginCard("##requirements", cyui::tr("Before generating").c_str());
                    cyui::callout(configured_ready ? cyui::Tone::success : cyui::Tone::info,
                                  cyui::tr(configured_ready
                                               ? "Model files are ready. Choose a reference image."
                                               : "Install the models from Models, then check ZML runtime.")
                                      .c_str());
                    paragraph("Use a clear view of one isolated object. A simple background helps.");
                    cyui::divider();
                    paragraph("Outputs: textured GLB, with optional quad OBJ.");
                    paragraph("This version generates from one image. Multi-view and max/extreme modes are "
                              "unavailable.");
                    cyui::endCard();
                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }
            if (tab("3D Viewer", 1)) {
                if (cyui::button(label("Open GLB")))
                    dialog.choose(host.window, false, false, [&](fs::path p) { viewer.open(p); });
                ImGui::SameLine();
                cyui::textFaint(
                    "%s", cyui::tr("Preview of LocalMeshZML exports; simplified material lighting.").c_str());
                if (!viewer_profile.empty())
                    viewer.profile_step();
                viewer.draw();
                ImGui::EndTabItem();
            }
            if (tab("ZML runtime", 2)) {
                cyui::heading(cyui::tr("Native runtime configuration").c_str(), 2);
                ImGui::BeginDisabled(active);
                if (cyui::button(label("Import engine ZML configuration")))
                    dialog.choose(host.window, false, false, [&](fs::path p) {
                        try {
                            config = Config::from_json(read_json(p), p.parent_path());
                            descriptor_field = utf8(config.descriptor);
                            for (auto &[name, fields] : stage_fields) {
                                auto it = config.stages.find(name);
                                fields = it == config.stages.end()
                                             ? std::pair<std::string, std::string>{"", ""}
                                             : std::pair{utf8(it->second.probe), utf8(it->second.weights)};
                            }
                            save_config();
                        } catch (const std::exception &e) {
                            error = e.what();
                        }
                    });
                ImGui::SameLine();
                if (cyui::button(label("Inspect configured files"))) {
                    try {
                        save_config();
                        diagnostics = diagnose(config, form.tier).dump(2);
                    } catch (const std::exception &e) {
                        error = e.what();
                    }
                }
                if (cyui::beginProperties("##compute")) {
                    cyui::property(cyui::tr("Backend").c_str());
                    int backend = config.backend == "cpu"    ? 0
                                  : config.backend == "cuda" ? 1
                                  : config.backend == "rocm" ? 2
                                                             : 3;
                    const char *backends[] = {"CPU", "CUDA", "ROCm / HIP", "Vulkan"};
                    if (ImGui::Combo("##backend", &backend, backends, 4)) {
                        config.backend =
                            std::array<const char *, 4>{"cpu", "cuda", "rocm", "vulkan"}[backend];
                        config.pjrt = backend == 0 ? "cpu" : std::string("iree_") + config.backend;
                        config.device = backend == 0 ? "cpu:0" : "";
                    }
                    cyui::property(cyui::tr("Expected PJRT platform").c_str());
                    ImGui::InputText("##pjrt", &config.pjrt);
                    cyui::property(cyui::tr("Expected device name").c_str());
                    ImGui::InputText("##device", &config.device);
                    field_path("Pipeline descriptor", descriptor_field);
                    cyui::property(cyui::tr("Maximum latent cells").c_str());
                    int latent_limit = int(config.max_sparse_rows);
                    if (ImGui::InputInt("##latent-limit", &latent_limit))
                        config.max_sparse_rows = std::clamp(latent_limit, 1, 65536);
                    cyui::property(cyui::tr("Maximum decoded cells").c_str());
                    int decoded_limit = int(config.max_decoded_rows);
                    if (ImGui::InputInt("##decoded-limit", &decoded_limit))
                        config.max_decoded_rows = std::clamp(decoded_limit, 1, 16777216);
                    cyui::endProperties();
                }
                cyui::textFaint("%s", cyui::tr("Select converted ZML checkpoints. The VAE stages use "
                                               "prepared folders with manifest.json.")
                                          .c_str());
                for (auto &[name, fields] : stage_fields)
                    if (cyui::beginSection(name.c_str(), false)) {
                        if (cyui::beginProperties(("##" + name).c_str())) {
                            field_path("Native probe", fields.first);
                            field_path("Prepared weights", fields.second,
                                       name == "shape_decode" || name == "texture_decode");
                            cyui::endProperties();
                        }
                        if (name != "dinov3" &&
                            cyui::button(
                                (cyui::tr("Prepare original checkpoint") + "###prepare-" + name).c_str())) {
                            auto stage_id = name;
                            dialog.choose(host.window, false, false, [&, stage_id](fs::path source) {
                                auto submit_prepare = [&, stage_id, source](fs::path metadata) {
                                    try {
                                        save_config();
                                        current_job = runtime.submit(actor, session, "prepare_stage",
                                                                     {{"stage", stage_id},
                                                                      {"checkpoint", utf8(source)},
                                                                      {"model_config", utf8(metadata)}});
                                        error.clear();
                                    } catch (const std::exception &e) {
                                        error = e.what();
                                    }
                                };
                                if (stage_id == "structure" || stage_id == "birefnet_hr")
                                    submit_prepare({});
                                else {
                                    auto metadata = source;
                                    metadata.replace_extension(".json");
                                    if (fs::is_regular_file(metadata))
                                        submit_prepare(metadata);
                                    else
                                        dialog.choose(host.window, false, false, submit_prepare);
                                }
                            });
                        }
                        cyui::endSection();
                    }
                if (cyui::beginSection(cyui::trLabel("Windows native PJRT plugins").c_str(), false)) {
                    if (cyui::beginProperties("##plugins")) {
                        for (auto key :
                             {"ZML_CPU_PJRT_DLL", "ZML_CUDA_PJRT_DLL", "ZML_ROCM_PJRT_DLL",
                              "ZML_VULKAN_PJRT_DLL", "IREE_PJRT_COMPILER_LIB_PATH",
                              "IREE_LLVM_EMBEDDED_LINKER_PATH", "IREE_PJRT_ROCM_TARGET", "VK_DRIVER_FILES"})
                            field_path(key, environment_fields[key]);
                        cyui::property(cyui::tr("IREE compiler options").c_str());
                        ImGui::InputText("##compiler-options",
                                         &environment_fields["IREE_PJRT_IREE_COMPILER_OPTIONS"]);
                        cyui::endProperties();
                    }
                    cyui::textFaint(
                        "%s",
                        cyui::tr("Use the native plugins and compiler from your zml_win fork.").c_str());
                    cyui::endSection();
                }
                if (cyui::primaryButton(label("Save runtime configuration"))) {
                    try {
                        for (auto it = config.environment.begin(); it != config.environment.end();)
                            if (it->second.empty())
                                it = config.environment.erase(it);
                            else
                                ++it;
                        save_config();
                        cyui::notify(cyui::tr("Configuration saved").c_str(), cyui::Tone::success);
                    } catch (const std::exception &e) {
                        error = e.what();
                    }
                }
                ImGui::EndDisabled();
                if (!diagnostics.empty())
                    ImGui::InputTextMultiline("##diagnosis", &diagnostics, cyui::dp(-1, 180),
                                              ImGuiInputTextFlags_ReadOnly);
                ImGui::EndTabItem();
            }
            if (tab("Models", 3)) {
                cyui::heading(cyui::tr("Model access and installation").c_str(), 2);
                paragraph(
                    "Models remain in their existing folders. No weights are bundled with the application.");
                for (auto item :
                     {std::pair{"LocalMesh / TRELLIS.2", "https://huggingface.co/Qtn-Cls/LocalMeshEngine"},
                      std::pair{"DINOv3 ViT-L/16 (access approval required)",
                                "https://huggingface.co/facebook/dinov3-vitl16-pretrain-lvd1689m"},
                      std::pair{"BiRefNet-HR", "https://huggingface.co/ZhengPeng7/BiRefNet_HR"}}) {
                    cyui::beginCard(item.first, item.first);
                    cyui::textDim("%s", item.second);
                    if (cyui::button((cyui::tr("Open official model page") + "###" + item.first).c_str()))
                        SDL_OpenURL(item.second);
                    cyui::endCard();
                }
                cyui::callout(
                    cyui::Tone::warning,
                    cyui::tr(
                        "DINOv3 access must be approved on Hugging Face. CyModelHub reuses verified "
                        "installed models and downloads missing files with resume and SHA-256 verification.")
                        .c_str());
                ImGui::BeginDisabled(active);
                ImGui::Checkbox(label("I have reviewed the model licenses"), &model_licenses);
                ImGui::SetNextItemWidth(cyui::dp(360));
                ImGui::InputText(label("Hugging Face read token (memory only)"), &provider_token,
                                 ImGuiInputTextFlags_Password);
                cyui::textFaint("%s", cyui::tr("Provider approval is separate. Tokens are never saved in "
                                               "jobs, configurations or logs.")
                                          .c_str());
                ImGui::BeginDisabled(!model_licenses);
                if (cyui::primaryButton(label("Download and prepare model pack"))) {
                    try {
                        save_config();
                        runtime.set_provider_credential(provider_token);
                        current_job = runtime.submit(
                            actor, session, "install_models",
                            {{"tier", form.tier}, {"license_accepted", true}, {"prepare", true}});
                        error.clear();
                    } catch (const std::exception &e) {
                        error = e.what();
                    }
                }
                ImGui::EndDisabled();
                ImGui::EndDisabled();
                if (current_job.is_object() && current_job.at("state") == "Completed" &&
                    current_job.at("outputs").contains("installed"))
                    cyui::callout(cyui::Tone::success,
                                  cyui::tr("The model pack is installed and configured.").c_str());
                cyui::sectionTitle("CyModelHub");
                if (cyui::beginProperties("##model-hub-service")) {
                    field_path("Model service executable", hub_executable);
                    cyui::endProperties();
                }
                if (cyui::button(label("Save model service"))) {
                    write_json(hub_settings, {{"serviceExecutable", hub_executable}, {"startService", true}});
                    runtime.rescan_models();
                }
                ImGui::SameLine();
                if (cyui::button(label("Install CyModelHub")))
                    SDL_OpenURL("https://github.com/MrMybal/CyModelHub/releases/latest");
                if (cyui::button(label("Rescan local models")))
                    runtime.rescan_models();
                auto status = runtime.model_status();
                cyui::textDim("%s", status.value("state", "Pending").c_str());
                if (status.contains("message"))
                    ImGui::TextWrapped("%s", status.at("message").get<std::string>().c_str());
                cyui::textDim("%s", hub_status.empty() ? cyui::tr("Checking shared model service...").c_str()
                                                       : hub_status.c_str());
                ImGui::EndTabItem();
            }
            if (tab("Application log", 4)) {
                ImGui::BeginDisabled(clipboard_copy.valid() || !current_job.is_object());
                if (cyui::button(label("Copy entire log"))) {
                    auto file = path(current_job.at("workspace")) / "logs/worker.log";
                    clipboard_copy = std::async(std::launch::async, [file] {
                        std::ifstream input(file, std::ios::binary);
                        if (!input)
                            throw cymcp::Error("ReadFailed", utf8(file));
                        return std::string((std::istreambuf_iterator<char>(input)), {});
                    });
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::Checkbox(label("Pause log updates"), &pause_logs);
                paragraph(
                    "The display is limited to the last 2 MiB; Copy entire log reads the complete file.");
                cyui::textFaint(
                    "%s",
                    cyui::tr("Raw ZML worker diagnostics; the field supports text selection and Ctrl+C.")
                        .c_str());
                ImGui::InputTextMultiline("##log", &log_text, ImGui::GetContentRegionAvail(),
                                          ImGuiInputTextFlags_ReadOnly);
                ImGui::EndTabItem();
            }
            if (tab("Options", 5)) {
                paragraph("Background mode: two CPU processors, low priority and one job at a time.");
                if (cyui::beginProperties("##preferences")) {
                    cyui::property(cyui::tr("Language").c_str());
                    int language = prefs.value("language", "en") == "fr" ? 1 : 0;
                    const char *languages[] = {"English", "Français"};
                    if (ImGui::Combo("##language", &language, languages, 2)) {
                        prefs["language"] = language ? "fr" : "en";
                        cyui::setLocale(language ? "fr" : "en");
                        write_json(prefs_path, prefs);
                    }
                    cyui::property(cyui::tr("Theme").c_str());
                    const char *keys[] = {"mid-grey", "light-grey", "amber-night", "violet", "navy"};
                    int chosen = 0;
                    for (int i = 0; i < 5; i++)
                        if (prefs.value("theme", "mid-grey") == keys[i])
                            chosen = i;
                    if (ImGui::Combo("##theme", &chosen, keys, 5)) {
                        prefs["theme"] = keys[chosen];
                        cyui::setTheme(keys[chosen]);
                        write_json(prefs_path, prefs);
                    }
                    cyui::property(cyui::tr("Text size").c_str());
                    float scale = prefs.value("font_scale", 1.f);
                    if (ImGui::SliderFloat("##font", &scale, .8f, 1.6f, "%.2fx")) {
                        prefs["font_scale"] = scale;
                        ImGui::GetStyle().FontScaleMain = scale;
                        write_json(prefs_path, prefs);
                    }
                    cyui::property(cyui::tr("Autosave on generation").c_str());
                    bool autosave = prefs.value("autosave_generation", false);
                    if (cyui::toggleSwitch("##autosave", &autosave)) {
                        prefs["autosave_generation"] = autosave;
                        write_json(prefs_path, prefs);
                    }
                    cyui::endProperties();
                }
                if (cyui::button(label("Save configuration"))) {
                    try {
                        auto file = runtime.root / "data/configurations" / (identifier() + ".json");
                        write_json(file, recipe());
                        cyui::notify(cyui::tr("Configuration saved").c_str(), cyui::Tone::success);
                    } catch (const std::exception &e) {
                        error = e.what();
                    }
                }
                ImGui::SameLine();
                if (cyui::button(label("Load configuration")))
                    dialog.choose(host.window, false, false, [&](fs::path file) {
                        try {
                            auto r = read_json(file);
                            if (r.value("format", "") != "cytools-generation-config" ||
                                r.value("schemaVersion", 0) != 1 ||
                                r.value("toolId", "") != "cy.tool.localmeshzml" ||
                                r.value("operationId", "") != "generate")
                                throw cymcp::Error("InvalidConfiguration",
                                                   "Wrong format, version or Tool ID");
                            auto descriptor = manifest();
                            cymcp::validate(r.at("parameters"),
                                            descriptor.at("operations").at(0).at("inputSchema"));
                            form.restore(r.at("parameters"));
                            cyui::notify(cyui::tr("Configuration loaded").c_str(), cyui::Tone::success);
                        } catch (const std::exception &e) {
                            error = e.what();
                        }
                    });
                cyui::divider();
                cyui::sectionTitle(cyui::tr("AI communication").c_str());
                if (ImGui::Checkbox(label("Enable local MCP / HTTP service"), &api)) {
                    try {
                        if (api)
                            port = communication.start_http(0, "free");
                        else {
                            communication.stop_http();
                            port = 0;
                        }
                    } catch (const std::exception &e) {
                        api = false;
                        error = e.what();
                    }
                    prefs["serve_local_api"] = api;
                    write_json(prefs_path, prefs);
                }
                if (port)
                    cyui::textMono("http://127.0.0.1:%d/mcp", port);
                cyui::divider();
                cyui::sectionTitle(cyui::tr("Licenses").c_str());
                for (auto &record : read_json(runtime.root / "app/licenses.json")) {
                    ImGui::PushID(record.at("name").get<std::string>().c_str());
                    if (cyui::beginSection(record.at("name").get<std::string>().c_str(), false)) {
                        cyui::textDim("%s", record.at("license").get<std::string>().c_str());
                        if (record.contains("notes"))
                            ImGui::TextWrapped("%s", record.at("notes").get<std::string>().c_str());
                        if (record.contains("url") && cyui::button(label("Open official page / license")))
                            SDL_OpenURL(record.at("url").get<std::string>().c_str());
                        cyui::endSection();
                    }
                    ImGui::PopID();
                }
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        cyui::renderNotifications();
        ImGui::End();
        ImGui::Render();
        auto color = cyui::vec(cyui::palette().bg0);
        SDL_SetRenderDrawColorFloat(host.renderer, color.x, color.y, color.z, 1);
        SDL_RenderClear(host.renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), host.renderer);
        if (max_frames && ++frames >= max_frames) {
            if (!viewer_profile.empty())
                write_json(path(viewer_profile), viewer.performance());
            if (!capture.empty()) {
                if (viewer.loaded())
                    viewer.capture_preview(path(capture));
                auto *surface = SDL_RenderReadPixels(host.renderer, nullptr);
                if (!surface || !SDL_SaveBMP(surface, capture.c_str()))
                    throw cymcp::Error("CaptureFailed", SDL_GetError());
                SDL_DestroySurface(surface);
            }
            open = false;
        }
        SDL_RenderPresent(host.renderer);
    }
    // The native process adapter owns its ZML descendants until the cancellation has stopped them.
    communication.stop_http();
    runtime.close();
    return 0;
}
} // namespace lm
