// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <SDL3/SDL.h>
#include <imgui.h>
#include <localmesh/native.hpp>
namespace lm {
class Viewer {
    SDL_Texture *texture_ = nullptr;
    SDL_Renderer *renderer_ = nullptr;
    Mesh mesh_;
    std::vector<uint32_t> pixels_;
    Floats depth_;
    std::vector<Vec3> world_;
    float yaw_ = .5f, pitch_ = .2f, distance_ = 2.f, exposure_ = 1;
    Vec3 target_{};
    int scene_ = 0;
    bool free_ = false, wire_ = false, dirty_ = true, grid_ = true, unlit_ = false;
    int width_ = 640, height_ = 480;
    SDL_FRect viewport_{};
    ImVec4 last_clip_{};
    unsigned present_calls_ = 0;
    bool presentation_ok_ = false;
    std::string filename_, error_;
    void render();
    void present(const ImDrawCmd *);

  public:
    explicit Viewer(SDL_Renderer *renderer) : renderer_(renderer) {}
    ~Viewer() {
        if (texture_)
            SDL_DestroyTexture(texture_);
    }
    void open(const fs::path &);
    void draw();
    void capture_preview(const fs::path &);
    bool loaded() const {
        return !mesh_.indices.empty();
    }
};
} // namespace lm
