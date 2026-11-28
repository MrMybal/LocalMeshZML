// SPDX-License-Identifier: Apache-2.0
#include "viewer_gpu.hpp"
#include <algorithm>
#include <cmath>
#include <cyui/Core.h>
#include <limits>
#include <localmesh/viewer.hpp>

namespace lm {
namespace {
float edge(ImVec2 a, ImVec2 b, ImVec2 c) {
    return (c.x - a.x) * (b.y - a.y) - (c.y - a.y) * (b.x - a.x);
}
} // namespace
Viewer::Viewer(SDL_Renderer *renderer) : renderer_(renderer) {
    try {
        gpu_ = std::make_unique<ViewerGpu>(renderer);
    } catch (const std::exception &e) {
        gpu_error_ = e.what();
    }
}
Viewer::~Viewer() {
    gpu_.reset();
    if (texture_)
        SDL_DestroyTexture(texture_);
}
void Viewer::frame() {
    target_ = center_;
    distance_ = std::max(.001f, radius_ * 2.6f);
    dirty_ = true;
}
void Viewer::open(const fs::path &p) {
    try {
        auto mesh = read_glb(p);
        if (mesh.vertices.empty() || mesh.indices.empty())
            throw cymcp::Error("InvalidMesh", "The mesh is empty");
        mesh_ = std::move(mesh);
        filename_ = utf8(p);
        error_.clear();
        Vec3 lo = mesh_.vertices[0].position, hi = lo;
        for (auto &v : mesh_.vertices)
            for (int a = 0; a < 3; a++) {
                (&lo.x)[a] = std::min((&lo.x)[a], (&v.position.x)[a]);
                (&hi.x)[a] = std::max((&hi.x)[a], (&v.position.x)[a]);
            }
        center_ = (lo + hi) * .5f;
        radius_ = std::sqrt(dot(hi - lo, hi - lo)) * .5f;
        upload_ = true;
        frame();
    } catch (const std::exception &e) {
        error_ = e.what();
    }
}
void Viewer::render() {
    auto started = SDL_GetPerformanceCounter();
    auto completed = [&] {
        auto elapsed = 1000. * (SDL_GetPerformanceCounter() - started) / SDL_GetPerformanceFrequency();
        if (!render_calls_)
            first_render_ms_ = elapsed;
        render_ms_[render_calls_++ % render_ms_.size()] = elapsed;
        dirty_ = false;
    };
    auto &palette = cyui::palette();
    uint32_t bg = scene_ == 1 ? palette.bg3 : palette.bg0;
    if (gpu_) {
        try {
            gpu_->render(renderer_, texture_, width_, height_, mesh_, upload_,
                         {target_, yaw_, pitch_, distance_, radius_, exposure_, scene_, grid_, wire_, unlit_,
                          bg, palette.line, palette.accent});
            upload_ = false;
            completed();
            return;
        } catch (const std::exception &e) {
            gpu_error_ = e.what();
            gpu_.reset();
            if (texture_) {
                SDL_DestroyTexture(texture_);
                texture_ = nullptr;
            }
            width_ = 640;
            height_ = 480;
        }
    }
    pixels_.assign(width_ * height_, bg);
    depth_.assign(width_ * height_, std::numeric_limits<float>::infinity());
    Vec3 forward = normalized(
             {-std::sin(yaw_) * std::cos(pitch_), -std::sin(pitch_), -std::cos(yaw_) * std::cos(pitch_)}),
         right = normalized(cross(forward, {0, 1, 0})), up = cross(right, forward),
         eye = target_ - forward * distance_;
    float focal = height_ * 1.05f;
    struct Screen {
        ImVec2 xy;
        float z;
    };
    std::vector<Screen> screen;
    screen.reserve(mesh_.vertices.size());
    for (auto &v : mesh_.vertices) {
        auto d = v.position - eye;
        float z = dot(d, forward);
        screen.push_back(
            {{width_ * .5f + dot(d, right) * focal / z, height_ * .5f - dot(d, up) * focal / z}, z});
    }
    if (grid_)
        for (int y = height_ / 2; y < height_; y++)
            for (int x = 0; x < width_; x++)
                if ((x % (width_ / 12) == 0) || (y % (height_ / 12) == 0))
                    pixels_[y * width_ + x] = palette.line;
    auto light = normalized(scene_ == 2 ? Vec3{-.3f, 1.f, .2f} : Vec3{.4f, .8f, .6f});
    const auto secondary = normalized(Vec3{-.8f, .2f, -.4f});
    for (std::size_t face = 0; face < mesh_.indices.size(); face += 3) {
        auto ai = mesh_.indices[face], bi = mesh_.indices[face + 1], ci = mesh_.indices[face + 2];
        auto a = screen[ai], b = screen[bi], c = screen[ci];
        if (std::min({a.z, b.z, c.z}) <= distance_ * 1e-5f)
            continue;
        float area = edge(a.xy, b.xy, c.xy);
        if (std::abs(area) < 1e-5f)
            continue;
        int x0 = std::clamp(int(std::floor(std::min({a.xy.x, b.xy.x, c.xy.x}))), 0, width_ - 1),
            x1 = std::clamp(int(std::ceil(std::max({a.xy.x, b.xy.x, c.xy.x}))), 0, width_ - 1),
            y0 = std::clamp(int(std::floor(std::min({a.xy.y, b.xy.y, c.xy.y}))), 0, height_ - 1),
            y1 = std::clamp(int(std::ceil(std::max({a.xy.y, b.xy.y, c.xy.y}))), 0, height_ - 1);
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                ImVec2 p{x + .5f, y + .5f};
                float u = edge(b.xy, c.xy, p) / area, v = edge(c.xy, a.xy, p) / area, w = 1 - u - v;
                if (std::min({u, v, w}) < 0)
                    continue;
                float reciprocal = u / a.z + v / b.z + w / c.z, z = 1 / reciprocal;
                auto pixel = std::size_t(y) * width_ + x;
                if (z >= depth_[pixel])
                    continue;
                u = u / a.z * z;
                v = v / b.z * z;
                w = w / c.z * z;
                auto &va = mesh_.vertices[ai];
                auto &vb = mesh_.vertices[bi];
                auto &vc = mesh_.vertices[ci];
                auto n = normalized(va.normal * u + vb.normal * v + vc.normal * w);
                float intensity = unlit_ ? 1.f
                                         : (scene_ == 2 ? .4f : .22f) + .65f * std::abs(dot(n, light)) +
                                               .13f * std::abs(dot(n, secondary));
                float red = .7f, green = .7f, blue = .7f;
                if (!mesh_.base_color.rgba.empty()) {
                    float tx = va.uv[0] * u + vb.uv[0] * v + vc.uv[0] * w,
                          ty = va.uv[1] * u + vb.uv[1] * v + vc.uv[1] * w;
                    int ix = std::clamp(int(tx * mesh_.base_color.width), 0, mesh_.base_color.width - 1),
                        iy = std::clamp(int(ty * mesh_.base_color.height), 0, mesh_.base_color.height - 1);
                    auto *color =
                        mesh_.base_color.rgba.data() + (std::size_t(iy) * mesh_.base_color.width + ix) * 4;
                    red = color[0] / 255.f;
                    green = color[1] / 255.f;
                    blue = color[2] / 255.f;
                }
                if (wire_ && std::min({u, v, w}) < .02f) {
                    pixels_[pixel] = palette.accent;
                } else {
                    auto channel = [&](float f) {
                        return uint32_t(std::clamp(f * intensity * exposure_ * 255, 0.f, 255.f));
                    };
                    pixels_[pixel] =
                        0xff000000u | channel(red) | (channel(green) << 8) | (channel(blue) << 16);
                }
                depth_[pixel] = z;
            }
    }
    if (!texture_)
        texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, width_,
                                     height_);
    if (!texture_)
        throw cymcp::Error("RendererFailed", SDL_GetError());
    if (!SDL_UpdateTexture(texture_, nullptr, pixels_.data(), width_ * 4))
        throw cymcp::Error("RendererFailed", SDL_GetError());
    SDL_SetTextureBlendMode(texture_, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(texture_, SDL_SCALEMODE_LINEAR);
    completed();
}
void Viewer::profile_step() {
    yaw_ += .025f;
    pitch_ = .2f + .1f * std::sin(yaw_);
    wire_ = render_calls_ >= 8 && render_calls_ < 12;
    unlit_ = render_calls_ >= 12 && render_calls_ < 16;
    scene_ = render_calls_ >= 16 && render_calls_ < 20 ? 2 : 0;
    dirty_ = true;
}
Json Viewer::performance() const {
    const size_t count = size_t(std::min<uint64_t>(render_calls_, render_ms_.size()));
    std::vector<double> samples(render_ms_.begin(), render_ms_.begin() + count);
    if (render_calls_ > 1 && render_calls_ <= render_ms_.size())
        samples.erase(samples.begin());
    std::sort(samples.begin(), samples.end());
    return {{"render_backend", gpu_ ? "opengl" : "cpu"},
            {"device", gpu_ ? gpu_->device : SDL_GetRendererName(renderer_)},
            {"render_calls", render_calls_},
            {"first_render_cpu_ms", first_render_ms_},
            {"render_cpu_ms_median", samples.empty() ? 0. : samples[samples.size() / 2]},
            {"render_cpu_ms_p95", samples.empty() ? 0. : samples[size_t((samples.size() - 1) * .95)]},
            {"width", width_},
            {"height", height_},
            {"gpu_fallback_reason", gpu_error_}};
}
void Viewer::pick(float x, float y) {
    const auto forward = normalized(
        Vec3{-std::sin(yaw_) * std::cos(pitch_), -std::sin(pitch_), -std::cos(yaw_) * std::cos(pitch_)});
    const auto right = normalized(cross(forward, {0, 1, 0})), up = cross(right, forward),
               eye = target_ - forward * distance_;
    const auto ray = normalized(forward + right * ((x - width_ * .5f) / (height_ * 1.05f)) +
                                up * ((height_ * .5f - y) / (height_ * 1.05f)));
    float best = std::numeric_limits<float>::infinity();
    for (size_t face = 0; face < mesh_.indices.size(); face += 3) {
        const auto a = mesh_.vertices[mesh_.indices[face]].position;
        const auto b = mesh_.vertices[mesh_.indices[face + 1]].position;
        const auto c = mesh_.vertices[mesh_.indices[face + 2]].position;
        const auto ab = b - a, ac = c - a, p = cross(ray, ac);
        const double det = dot(ab, p);
        if (std::abs(det) <= 1e-12 * std::sqrt(double(dot(ab, ab)) * dot(ac, ac)))
            continue;
        const auto t = eye - a;
        const double u = dot(t, p) / det;
        if (u < 0 || u > 1)
            continue;
        const auto q = cross(t, ab);
        const double v = dot(ray, q) / det, hit = dot(ac, q) / det;
        if (v >= 0 && u + v <= 1 && hit > 0 && hit < best)
            best = float(hit);
    }
    if (std::isfinite(best)) {
        target_ = eye + ray * best;
        distance_ = std::max(1e-7f, dot(target_ - eye, forward));
        dirty_ = true;
    }
}
void Viewer::present(const ImDrawCmd *command) {
    present_calls_++;
    const auto *data = ImGui::GetDrawData();
    float scale_x = 1, scale_y = 1;
    SDL_GetRenderScale(renderer_, &scale_x, &scale_y);
    scale_x = scale_x == 1 ? data->FramebufferScale.x : 1;
    scale_y = scale_y == 1 ? data->FramebufferScale.y : 1;
    const float left = std::max(viewport_.x, command->ClipRect.x),
                top = std::max(viewport_.y, command->ClipRect.y),
                right = std::min(viewport_.x + viewport_.w, command->ClipRect.z),
                bottom = std::min(viewport_.y + viewport_.h, command->ClipRect.w);
    last_clip_ = {left, top, right, bottom};
    if (right <= left || bottom <= top)
        return;
    SDL_Rect clip{int(std::floor((left - data->DisplayPos.x) * scale_x)),
                  int(std::floor((top - data->DisplayPos.y) * scale_y)),
                  int(std::ceil((right - left) * scale_x)), int(std::ceil((bottom - top) * scale_y))};
    SDL_FRect destination{(viewport_.x - data->DisplayPos.x) * scale_x,
                          (viewport_.y - data->DisplayPos.y) * scale_y, viewport_.w * scale_x,
                          viewport_.h * scale_y};
    SDL_Rect previous_clip;
    const bool clipped = SDL_RenderClipEnabled(renderer_);
    SDL_GetRenderClipRect(renderer_, &previous_clip);
    SDL_SetRenderClipRect(renderer_, &clip);
    // The preview is already rasterized. SDL's texture blit avoids large
    // triangle interpolation limits and differences in ImGui image batching.
    presentation_ok_ = SDL_RenderTexture(renderer_, texture_, nullptr, &destination);
    if (!presentation_ok_)
        error_ = SDL_GetError();
    SDL_SetRenderClipRect(renderer_, clipped ? &previous_clip : nullptr);
}
void Viewer::capture_preview(const fs::path &capture) {
    if (gpu_)
        gpu_->capture(renderer_, pixels_, depth_);
    const auto rendered =
        std::count_if(depth_.begin(), depth_.end(), [](float value) { return std::isfinite(value); });
    auto metadata = capture;
    metadata += ".viewer.json";
    auto record = performance();
    record.update({{"renderer", SDL_GetRendererName(renderer_)},
                   {"present_calls", present_calls_},
                   {"presentation_ok", presentation_ok_},
                   {"rasterized_pixels", rendered},
                   {"viewport", {viewport_.x, viewport_.y, viewport_.w, viewport_.h}},
                   {"clip", {last_clip_.x, last_clip_.y, last_clip_.z, last_clip_.w}},
                   {"error", error_}});
    write_json(metadata, record);
    auto *surface =
        SDL_CreateSurfaceFrom(width_, height_, SDL_PIXELFORMAT_ABGR8888, pixels_.data(), width_ * 4);
    auto preview = capture;
    preview += ".preview.bmp";
    if (!surface || !SDL_SaveBMP(surface, utf8(preview).c_str()))
        throw cymcp::Error("CaptureFailed", SDL_GetError());
    SDL_DestroySurface(surface);
}
void Viewer::draw() {
    if (!error_.empty())
        cyui::callout(cyui::Tone::error, error_.c_str());
    if (!loaded()) {
        cyui::emptyState(cyui::tr("No generated mesh yet").c_str(),
                         cyui::tr("Generate a model or open a LocalMeshZML GLB.").c_str(), cyui::icon::photo);
        return;
    }
    if (cyui::button(cyui::trLabel("Frame mesh").c_str())) {
        frame();
    }
    ImGui::SameLine();
    if (ImGui::Checkbox(cyui::trLabel("Free camera").c_str(), &free_))
        dirty_ = true;
    ImGui::SameLine();
    if (ImGui::Checkbox(cyui::trLabel("Wireframe").c_str(), &wire_))
        dirty_ = true;
    ImGui::SameLine();
    if (ImGui::Checkbox(cyui::trLabel("Ground grid").c_str(), &grid_))
        dirty_ = true;
    ImGui::SetNextItemWidth(cyui::dp(150));
    const auto dark = cyui::tr("Dark studio"), light = cyui::tr("Light studio"),
               outdoor = cyui::tr("Outdoor");
    const char *scenes[] = {dark.c_str(), light.c_str(), outdoor.c_str()};
    if (ImGui::Combo(cyui::trLabel("Scene").c_str(), &scene_, scenes, 3))
        dirty_ = true;
    ImGui::SameLine();
    if (ImGui::Checkbox(cyui::trLabel("Unlit").c_str(), &unlit_))
        dirty_ = true;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(cyui::dp(150));
    if (ImGui::SliderFloat(cyui::trLabel("Exposure").c_str(), &exposure_, .1f, 3.f))
        dirty_ = true;
    auto available = ImGui::GetContentRegionAvail();
    constexpr float aspect = 4.f / 3.f;
    const float display_height = std::max(1.f, std::min(available.y - cyui::dp(40), available.x / aspect));
    ImVec2 display{display_height * aspect, display_height};
    auto origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(display);
    bool hovered = ImGui::IsItemHovered();
    auto &io = ImGui::GetIO();
    const bool moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    viewport_ = {origin.x, origin.y, display.x, display.y};
    ImGui::GetWindowDrawList()->AddCallback(
        [](const ImDrawList *, const ImDrawCmd *command) {
            static_cast<Viewer *>(command->UserCallbackData)->present(command);
        },
        this);
    if (hovered) {
        if (io.MouseWheel) {
            distance_ = std::max(1e-7f, distance_ * std::exp(-io.MouseWheel * .12f));
            dirty_ = true;
        }
        if (moved && !free_ && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !io.KeyShift) {
            yaw_ -= io.MouseDelta.x * .007f;
            pitch_ = std::clamp(pitch_ + io.MouseDelta.y * .007f, -1.56f, 1.56f);
            dirty_ = true;
        }
        if (moved && (ImGui::IsMouseDragging(ImGuiMouseButton_Right) ||
                      (free_ && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !io.KeyShift))) {
            auto offset =
                Vec3{std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_), std::cos(yaw_) * std::cos(pitch_)} *
                distance_;
            yaw_ -= io.MouseDelta.x * .007f;
            pitch_ = std::clamp(pitch_ + io.MouseDelta.y * .007f, -1.56f, 1.56f);
            auto changed =
                Vec3{std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_), std::cos(yaw_) * std::cos(pitch_)} *
                distance_;
            target_ = target_ + offset - changed;
            dirty_ = true;
        }
        auto right = Vec3{std::cos(yaw_), 0, -std::sin(yaw_)}, up = Vec3{0, 1, 0},
             forward = normalized(Vec3{-std::sin(yaw_) * std::cos(pitch_), -std::sin(pitch_),
                                       -std::cos(yaw_) * std::cos(pitch_)});
        if (moved && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) ||
                      (io.KeyShift && ImGui::IsMouseDragging(ImGuiMouseButton_Left)))) {
            target_ = target_ + right * (-io.MouseDelta.x * distance_ * .002f) +
                      up * (io.MouseDelta.y * distance_ * .002f);
            dirty_ = true;
        }
        if (!io.WantTextInput) {
            float speed = distance_ * io.DeltaTime * (io.KeyShift ? 2.f : io.KeyAlt ? .1f : .6f);
            Vec3 move{};
            if (ImGui::IsKeyDown(ImGuiKey_W) || ImGui::IsKeyDown(ImGuiKey_Z) ||
                ImGui::IsKeyDown(ImGuiKey_UpArrow))
                move = move + forward;
            if (ImGui::IsKeyDown(ImGuiKey_S) || ImGui::IsKeyDown(ImGuiKey_DownArrow))
                move = move - forward;
            if (ImGui::IsKeyDown(ImGuiKey_D) || ImGui::IsKeyDown(ImGuiKey_RightArrow))
                move = move + right;
            if (ImGui::IsKeyDown(ImGuiKey_A) || ImGui::IsKeyDown(ImGuiKey_Q) ||
                ImGui::IsKeyDown(ImGuiKey_LeftArrow))
                move = move - right;
            if (ImGui::IsKeyDown(ImGuiKey_Space))
                move = move + up;
            if (io.KeyCtrl)
                move = move - up;
            if (dot(move, move) > 0) {
                target_ = target_ + move * speed;
                dirty_ = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F))
                frame();
        }
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            pick((io.MousePos.x - origin.x) / display.x * width_,
                 (io.MousePos.y - origin.y) / display.y * height_);
        }
    }
    if (gpu_) {
        const int height = std::clamp(int(std::round(display.y * io.DisplayFramebufferScale.y)), 64, 1200);
        const int width = int(std::round(height * aspect));
        if (width != width_ || height != height_) {
            if (texture_)
                SDL_DestroyTexture(texture_);
            texture_ = nullptr;
            width_ = width;
            height_ = height;
            dirty_ = true;
        }
    }
    if (dirty_)
        render(); // Camera input belongs to this frame, not the next one.
    cyui::textFaint("%zu triangles | %zu vertices", mesh_.indices.size() / 3, mesh_.vertices.size());
    cyui::textFaint(
        "%s",
        cyui::tr("Drag to orbit; wheel to zoom; middle drag to pan; WASD/ZQSD to move; F to frame.").c_str());
}
} // namespace lm
