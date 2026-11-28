// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_opengl_glext.h>
#include <cstddef>
#include <limits>
#include <localmesh/native.hpp>

namespace lm {
using ClientActiveTextureProc = void(APIENTRY *)(GLenum);
struct ViewerScene {
    Vec3 target;
    float yaw, pitch, distance, radius, exposure;
    int scene;
    bool grid, wire, unlit;
    uint32_t background, line, accent;
};

// Uses the SDL OpenGL renderer's context. Geometry/materials stay on the device;
// only an explicit capture reads pixels back. SDL remains responsible for the UI.
class ViewerGpu {
#define LM_GL_BASE(X)                                                                                        \
    X(GetIntegerv)                                                                                           \
    X(GetString)                                                                                             \
    X(GetError) X(PushAttrib) X(PopAttrib) X(PushClientAttrib) X(PopClientAttrib) X(MatrixMode)              \
        X(PushMatrix) X(PopMatrix) X(LoadIdentity) X(LoadMatrixf) X(Ortho) X(Enable) X(Disable) X(Viewport)  \
            X(ClearColor) X(ClearDepth) X(Clear) X(DepthFunc) X(DepthMask) X(Begin) X(End) X(Color4f)        \
                X(Vertex2i) X(EnableClientState) X(DisableClientState) X(VertexPointer) X(NormalPointer)     \
                    X(TexCoordPointer) X(DrawElements) X(PolygonMode) X(PolygonOffset) X(GenTextures)        \
                        X(DeleteTextures) X(BindTexture) X(TexImage2D) X(TexParameteri) X(PixelStorei)       \
                            X(ReadPixels) X(DrawBuffer) X(ReadBuffer)
#define LM_GL_FIELD(name) decltype(&::gl##name) name = nullptr;
    LM_GL_BASE(LM_GL_FIELD)
#undef LM_GL_FIELD
#define LM_GL_EXT(X)                                                                                         \
    X(PFNGLGENBUFFERSPROC, GenBuffers)                                                                       \
    X(PFNGLDELETEBUFFERSPROC, DeleteBuffers)                                                                 \
    X(PFNGLBINDBUFFERPROC, BindBuffer) X(PFNGLBUFFERDATAPROC, BufferData)                                    \
        X(PFNGLCREATESHADERPROC, CreateShader) X(PFNGLSHADERSOURCEPROC, ShaderSource) X(                     \
            PFNGLCOMPILESHADERPROC, CompileShader) X(PFNGLGETSHADERIVPROC, GetShaderiv)                      \
            X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog) X(PFNGLDELETESHADERPROC, DeleteShader) X(         \
                PFNGLCREATEPROGRAMPROC, CreateProgram) X(PFNGLATTACHSHADERPROC, AttachShader)                \
                X(PFNGLLINKPROGRAMPROC, LinkProgram) X(PFNGLGETPROGRAMIVPROC, GetProgramiv) X(               \
                    PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog) X(PFNGLDELETEPROGRAMPROC, DeleteProgram)  \
                    X(PFNGLUSEPROGRAMPROC, UseProgram) X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation)    \
                        X(PFNGLUNIFORM1IPROC, Uniform1i) X(PFNGLUNIFORM1FPROC, Uniform1f)                    \
                            X(PFNGLUNIFORM3FPROC, Uniform3f) X(PFNGLACTIVETEXTUREPROC, ActiveTexture)        \
                                X(ClientActiveTextureProc, ClientActiveTexture) X(PFNGLGENFRAMEBUFFERSPROC,  \
                                                                                  GenFramebuffers)           \
                                    X(PFNGLDELETEFRAMEBUFFERSPROC, DeleteFramebuffers)                       \
                                        X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer)                         \
                                            X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D)           \
                                                X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus)   \
                                                    X(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers)           \
                                                        X(PFNGLDELETERENDERBUFFERSPROC, DeleteRenderbuffers) \
                                                            X(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer)   \
                                                                X(PFNGLRENDERBUFFERSTORAGEPROC,              \
                                                                  RenderbufferStorage)                       \
                                                                    X(PFNGLFRAMEBUFFERRENDERBUFFERPROC,      \
                                                                      FramebufferRenderbuffer)
#define LM_GL_FIELD(type, name) type name = nullptr;
    LM_GL_EXT(LM_GL_FIELD)
#undef LM_GL_FIELD
    GLuint program_ = 0, vertices_ = 0, indices_ = 0, material_ = 0, framebuffer_ = 0, depth_ = 0;
    GLint sampler_ = -1, textured_ = -1, exposure_ = -1, outdoor_ = -1, mode_ = -1, accent_ = -1;
    int width_ = 0, height_ = 0;
    float near_ = 0, far_ = 0;

    template <class T> void load(T &function, const char *name) {
        function = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
        if (!function) {
            auto extension = std::string(name) + "EXT";
            function = reinterpret_cast<T>(SDL_GL_GetProcAddress(extension.c_str()));
        }
        if (!function)
            throw cymcp::Error("RendererFailed", std::string("Missing OpenGL function: ") + name);
    }
    struct State {
        ViewerGpu &g;
        GLint program, framebuffer, renderbuffer, array, elements, matrix, active, client;
        explicit State(ViewerGpu &gpu) : g(gpu) {
            g.GetIntegerv(GL_CURRENT_PROGRAM, &program);
            g.GetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
            g.GetIntegerv(GL_RENDERBUFFER_BINDING, &renderbuffer);
            g.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &array);
            g.GetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &elements);
            g.GetIntegerv(GL_MATRIX_MODE, &matrix);
            g.GetIntegerv(GL_ACTIVE_TEXTURE, &active);
            g.GetIntegerv(GL_CLIENT_ACTIVE_TEXTURE, &client);
            g.ActiveTexture(GL_TEXTURE0);
            g.ClientActiveTexture(GL_TEXTURE0);
            g.PushAttrib(GL_ALL_ATTRIB_BITS);
            g.PushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
            g.MatrixMode(GL_PROJECTION);
            g.PushMatrix();
            g.MatrixMode(GL_MODELVIEW);
            g.PushMatrix();
        }
        ~State() {
            g.MatrixMode(GL_MODELVIEW);
            g.PopMatrix();
            g.MatrixMode(GL_PROJECTION);
            g.PopMatrix();
            g.MatrixMode(matrix);
            g.BindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            g.PopClientAttrib();
            g.PopAttrib();
            g.UseProgram(program);
            g.BindBuffer(GL_ARRAY_BUFFER, array);
            g.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, elements);
            g.BindRenderbuffer(GL_RENDERBUFFER, renderbuffer);
            g.ActiveTexture(active);
            g.ClientActiveTexture(client);
        }
    };
    GLuint shader(GLenum kind, const char *source) {
        GLuint id = CreateShader(kind);
        ShaderSource(id, 1, &source, nullptr);
        CompileShader(id);
        GLint ok = 0;
        GetShaderiv(id, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char message[2048]{};
            GetShaderInfoLog(id, sizeof(message), nullptr, message);
            DeleteShader(id);
            throw cymcp::Error("RendererFailed", message);
        }
        return id;
    }
    void setup() {
        if (program_)
            return;
        const char *vertex = R"GLSL(#version 120
varying vec3 normal;
varying vec2 uv;
void main() {
    gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
    normal = gl_Normal;
    uv = gl_MultiTexCoord0.xy;
})GLSL";
        const char *fragment = R"GLSL(#version 120
uniform sampler2D baseTexture;
uniform int textured, mode;
uniform float exposure, outdoor;
uniform vec3 accent;
varying vec3 normal;
varying vec2 uv;
void main() {
    if (mode == 2) { gl_FragColor = vec4(accent, 1.0); return; }
    vec3 n = normal / max(length(normal), 1e-12);
    vec3 light = normalize(mix(vec3(.4,.8,.6), vec3(-.3,1.,.2), outdoor));
    float intensity = mode == 1 ? 1.0 : mix(.22,.4,outdoor)
        + .65 * abs(dot(n,light)) + .13 * abs(dot(n,normalize(vec3(-.8,.2,-.4))));
    vec3 base = textured != 0 ? texture2D(baseTexture,uv).rgb : vec3(.7);
    gl_FragColor = vec4(clamp(base * intensity * exposure,0.,1.),1.);
})GLSL";
        auto vs = shader(GL_VERTEX_SHADER, vertex);
        GLuint fs = 0;
        try {
            fs = shader(GL_FRAGMENT_SHADER, fragment);
        } catch (...) {
            DeleteShader(vs);
            throw;
        }
        auto program = CreateProgram();
        AttachShader(program, vs);
        AttachShader(program, fs);
        LinkProgram(program);
        DeleteShader(vs);
        DeleteShader(fs);
        GLint ok = 0;
        GetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) {
            char message[2048]{};
            GetProgramInfoLog(program, sizeof(message), nullptr, message);
            DeleteProgram(program);
            throw cymcp::Error("RendererFailed", message);
        }
        program_ = program;
        sampler_ = GetUniformLocation(program_, "baseTexture");
        textured_ = GetUniformLocation(program_, "textured");
        exposure_ = GetUniformLocation(program_, "exposure");
        outdoor_ = GetUniformLocation(program_, "outdoor");
        mode_ = GetUniformLocation(program_, "mode");
        accent_ = GetUniformLocation(program_, "accent");
        GenBuffers(1, &vertices_);
        GenBuffers(1, &indices_);
        GenTextures(1, &material_);
        GenFramebuffers(1, &framebuffer_);
        GenRenderbuffers(1, &depth_);
    }

  public:
    std::string device;
    explicit ViewerGpu(SDL_Renderer *renderer) {
        const char *name = SDL_GetRendererName(renderer);
        if (!name || std::string(name) != "opengl" || !SDL_GL_GetCurrentContext())
            throw cymcp::Error("RendererUnavailable", "OpenGL renderer unavailable");
#define LM_GL_LOAD(name) load(name, "gl" #name);
        LM_GL_BASE(LM_GL_LOAD)
#undef LM_GL_LOAD
#define LM_GL_LOAD(type, name) load(name, "gl" #name);
        LM_GL_EXT(LM_GL_LOAD)
#undef LM_GL_LOAD
        const auto *name_string = GetString(GL_RENDERER);
        if (name_string)
            device = reinterpret_cast<const char *>(name_string);
    }
    ~ViewerGpu() {
        if (vertices_)
            DeleteBuffers(1, &vertices_);
        if (indices_)
            DeleteBuffers(1, &indices_);
        if (material_)
            DeleteTextures(1, &material_);
        if (framebuffer_)
            DeleteFramebuffers(1, &framebuffer_);
        if (depth_)
            DeleteRenderbuffers(1, &depth_);
        if (program_)
            DeleteProgram(program_);
    }
    void render(SDL_Renderer *renderer, SDL_Texture *&texture, int width, int height, const Mesh &mesh,
                bool upload, const ViewerScene &p) {
        if (!SDL_FlushRenderer(renderer))
            throw cymcp::Error("RendererFailed", SDL_GetError());
        {
            State state(*this);
            setup();
            if (!texture) {
                texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET,
                                            width, height);
                if (!texture)
                    throw cymcp::Error("RendererFailed", SDL_GetError());
                SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
                SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
            }
            auto props = SDL_GetTextureProperties(texture);
            auto color = GLuint(SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_OPENGL_TEXTURE_NUMBER, 0));
            auto target =
                GLenum(SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_OPENGL_TEXTURE_TARGET_NUMBER, 0));
            if (!color || target != GL_TEXTURE_2D)
                throw cymcp::Error("RendererFailed", "Unsupported OpenGL render target");
            BindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
            FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
            BindRenderbuffer(GL_RENDERBUFFER, depth_);
            if (width != width_ || height != height_) {
                RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
                width_ = width;
                height_ = height;
            }
            FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
            if (CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw cymcp::Error("RendererFailed", "Incomplete OpenGL preview framebuffer");
            DrawBuffer(GL_COLOR_ATTACHMENT0);
            ReadBuffer(GL_COLOR_ATTACHMENT0);
            Viewport(0, 0, width, height);
            Disable(GL_SCISSOR_TEST);
            Disable(GL_BLEND);
            Disable(GL_CULL_FACE);
            DepthMask(GL_TRUE);
            ClearDepth(1.0);
            ClearColor((p.background & 255) / 255.f, ((p.background >> 8) & 255) / 255.f,
                       ((p.background >> 16) & 255) / 255.f, 1.f);
            Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            if (upload) {
                if (mesh.indices.size() > size_t(std::numeric_limits<GLsizei>::max()))
                    throw cymcp::Error("ResourceLimit", "Mesh exceeds the preview draw limit");
                BindBuffer(GL_ARRAY_BUFFER, vertices_);
                BufferData(GL_ARRAY_BUFFER, GLsizeiptr(mesh.vertices.size() * sizeof(Vertex)),
                           mesh.vertices.data(), GL_STATIC_DRAW);
                BindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices_);
                BufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(mesh.indices.size() * sizeof(uint32_t)),
                           mesh.indices.data(), GL_STATIC_DRAW);
                BindTexture(GL_TEXTURE_2D, material_);
                PixelStorei(GL_UNPACK_ALIGNMENT, 1);
                PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
                PixelStorei(GL_UNPACK_SKIP_ROWS, 0);
                PixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
                const uint32_t white = 0xffffffff;
                const auto &image = mesh.base_color;
                TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, image.rgba.empty() ? 1 : image.width,
                           image.rgba.empty() ? 1 : image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                           image.rgba.empty() ? static_cast<const void *>(&white) : image.rgba.data());
                TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            }
            if (p.grid) {
                UseProgram(0);
                Disable(GL_DEPTH_TEST);
                Disable(GL_TEXTURE_2D);
                MatrixMode(GL_PROJECTION);
                LoadIdentity();
                Ortho(0, width, 0, height, -1, 1);
                MatrixMode(GL_MODELVIEW);
                LoadIdentity();
                Color4f((p.line & 255) / 255.f, ((p.line >> 8) & 255) / 255.f, ((p.line >> 16) & 255) / 255.f,
                        1.f);
                Begin(GL_LINES);
                for (int x = 0; x < width; x += std::max(1, width / 12)) {
                    Vertex2i(x, height / 2);
                    Vertex2i(x, height);
                }
                for (int y = height / 2; y < height; y += std::max(1, height / 12)) {
                    Vertex2i(0, y);
                    Vertex2i(width, y);
                }
                End();
            }
            const auto forward = normalized(Vec3{-std::sin(p.yaw) * std::cos(p.pitch), -std::sin(p.pitch),
                                                 -std::cos(p.yaw) * std::cos(p.pitch)});
            const auto right = normalized(cross(forward, {0, 1, 0})), up = cross(right, forward),
                       eye = p.target - forward * p.distance;
            near_ = std::max(p.distance * .001f, p.radius * 1e-5f);
            far_ = std::max(p.distance * 100.f, p.radius * 100.f);
            const float focal = height * 1.05f;
            float projection[16]{};
            projection[0] = 2 * focal / width;
            projection[5] = -2 * focal / height; // SDL samples texture row zero as the top of the image.
            projection[10] = -(far_ + near_) / (far_ - near_);
            projection[11] = -1;
            projection[14] = -2 * far_ * near_ / (far_ - near_);
            float view[16]{
                right.x, up.x, -forward.x, 0, right.y,          up.y,          -forward.y,        0,
                right.z, up.z, -forward.z, 0, -dot(right, eye), -dot(up, eye), dot(forward, eye), 1};
            MatrixMode(GL_PROJECTION);
            LoadMatrixf(projection);
            MatrixMode(GL_MODELVIEW);
            LoadMatrixf(view);
            Enable(GL_DEPTH_TEST);
            DepthFunc(GL_LESS);
            Disable(GL_LIGHTING);
            Disable(GL_COLOR_MATERIAL);
            PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            UseProgram(program_);
            Uniform1i(sampler_, 0);
            Uniform1i(textured_, !mesh.base_color.rgba.empty());
            Uniform1f(exposure_, p.exposure);
            Uniform1f(outdoor_, p.scene == 2 ? 1.f : 0.f);
            Uniform1i(mode_, p.unlit ? 1 : 0);
            BindTexture(GL_TEXTURE_2D, material_);
            BindBuffer(GL_ARRAY_BUFFER, vertices_);
            BindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices_);
            EnableClientState(GL_VERTEX_ARRAY);
            EnableClientState(GL_NORMAL_ARRAY);
            EnableClientState(GL_TEXTURE_COORD_ARRAY);
            DisableClientState(GL_COLOR_ARRAY);
            VertexPointer(3, GL_FLOAT, sizeof(Vertex),
                          reinterpret_cast<const void *>(offsetof(Vertex, position)));
            NormalPointer(GL_FLOAT, sizeof(Vertex), reinterpret_cast<const void *>(offsetof(Vertex, normal)));
            TexCoordPointer(2, GL_FLOAT, sizeof(Vertex),
                            reinterpret_cast<const void *>(offsetof(Vertex, uv)));
            DrawElements(GL_TRIANGLES, GLsizei(mesh.indices.size()), GL_UNSIGNED_INT, nullptr);
            if (p.wire) {
                Uniform1i(mode_, 2);
                Uniform3f(accent_, (p.accent & 255) / 255.f, ((p.accent >> 8) & 255) / 255.f,
                          ((p.accent >> 16) & 255) / 255.f);
                PolygonMode(GL_FRONT_AND_BACK, GL_LINE);
                Enable(GL_POLYGON_OFFSET_LINE);
                PolygonOffset(-1, -1);
                DepthFunc(GL_LEQUAL);
                DrawElements(GL_TRIANGLES, GLsizei(mesh.indices.size()), GL_UNSIGNED_INT, nullptr);
            }
        }
        if (const auto error = GetError(); error != GL_NO_ERROR)
            throw cymcp::Error("RendererFailed", "OpenGL preview error: " + std::to_string(error));
        SDL_FlushRenderer(renderer); // Invalidate SDL's cached state after direct OpenGL calls.
    }
    void capture(SDL_Renderer *renderer, std::vector<uint32_t> &pixels, Floats &depth) {
        SDL_FlushRenderer(renderer);
        {
            State state(*this);
            BindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
            ReadBuffer(GL_COLOR_ATTACHMENT0);
            pixels.resize(size_t(width_) * height_);
            depth.resize(pixels.size());
            PixelStorei(GL_PACK_ALIGNMENT, 1);
            PixelStorei(GL_PACK_ROW_LENGTH, 0);
            PixelStorei(GL_PACK_SKIP_ROWS, 0);
            PixelStorei(GL_PACK_SKIP_PIXELS, 0);
            ReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            ReadPixels(0, 0, width_, height_, GL_DEPTH_COMPONENT, GL_FLOAT, depth.data());
            for (auto &z : depth)
                z = z >= 1 ? std::numeric_limits<float>::infinity()
                           : near_ * far_ / (far_ - z * (far_ - near_));
        }
        SDL_FlushRenderer(renderer);
    }
};
#undef LM_GL_BASE
#undef LM_GL_EXT
} // namespace lm
