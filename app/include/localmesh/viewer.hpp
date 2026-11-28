// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <SDL3/SDL.h>
#include <imgui.h>
#include <localmesh/native.hpp>
namespace lm {
class ViewerGpu;
class Viewer {
    SDL_Texture *texture_ = nullptr;
    SDL_Renderer *renderer_ = nullptr;
    Mesh mesh_;
    std::vector<uint32_t> pixels_;
    Floats depth_;
    std::unique_ptr<ViewerGpu> gpu_;
    bool upload_ = true;
    float yaw_ = .5f, pitch_ = .2f, distance_ = 2.f, exposure_ = 1;
    Vec3 target_{};
    Vec3 center_{};
    float radius_ = 1;
    int scene_ = 0;
    bool free_ = false, wire_ = false, dirty_ = true, grid_ = true, unlit_ = false;
    int width_ = 640, height_ = 480;
    SDL_FRect viewport_{};
    ImVec4 last_clip_{};
    unsigned present_calls_ = 0;
    bool presentation_ok_ = false;
    std::string filename_, error_;
    std::string gpu_error_;
    std::array<double, 120> render_ms_{};
    uint64_t render_calls_ = 0;
    double first_render_ms_ = 0;
    void render();
    void present(const ImDrawCmd *);
    void frame();
    void pick(float x, float y);

  public:
    explicit Viewer(SDL_Renderer *renderer);
    ~Viewer();
    void open(const fs::path &);
    void draw();
    void capture_preview(const fs::path &);
    void profile_step();
    Json performance() const;
    bool loaded() const {
        return !mesh_.indices.empty();
    }
};
} // namespace lm
