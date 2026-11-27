// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <localmesh/native.hpp>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace lm {
std::string utf8(const fs::path &p) {
    auto s = p.u8string();
    return {reinterpret_cast<const char *>(s.data()), s.size()};
}
fs::path path(const std::string &s) {
    return fs::u8path(s);
}
Json read_json(const fs::path &p) {
    std::ifstream f(p, std::ios::binary);
    if (!f)
        throw cymcp::Error("MissingFile", utf8(p));
    return Json::parse(f);
}
void write_json(const fs::path &p, const Json &j) {
    fs::create_directories(p.parent_path());
    auto t = p;
    t += "." + identifier() + ".tmp";
    {
        std::ofstream f(t, std::ios::binary);
        f << j.dump(2) << '\n';
        if (!f)
            throw cymcp::Error("WriteFailed", utf8(p));
    }
#ifdef _WIN32
    if (!MoveFileExW(t.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        fs::remove(t, ignored);
        throw cymcp::Error("WriteFailed", utf8(p));
    }
#else
    fs::rename(t, p);
#endif
}
Floats read_floats(const fs::path &p, std::size_t count) {
    if (count > SIZE_MAX / 4 || fs::file_size(p) != count * 4)
        throw cymcp::Error("InvalidTensor", "Incorrect tensor byte count: " + utf8(p));
    Floats v(count);
    std::ifstream f(p, std::ios::binary);
    f.read(reinterpret_cast<char *>(v.data()), std::streamsize(count * 4));
    if (!f)
        throw cymcp::Error("ReadFailed", utf8(p));
    for (float x : v)
        if (!std::isfinite(x))
            throw cymcp::Error("InvalidTensor", "Nonfinite tensor");
    return v;
}
void write_floats(const fs::path &p, std::span<const float> v) {
    static_assert(std::endian::native == std::endian::little);
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char *>(v.data()), std::streamsize(v.size() * 4));
    if (!f)
        throw cymcp::Error("WriteFailed", utf8(p));
}
std::string identifier() {
    static std::mutex mutex;
    static std::mt19937_64 random(std::random_device{}());
    std::lock_guard l(mutex);
    std::ostringstream s;
    s << std::hex << random() << random();
    return s.str();
}
std::string timestamp() {
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm t{};
#ifdef _WIN32
    gmtime_s(&t, &now);
#else
    gmtime_r(&now, &t);
#endif
    std::ostringstream s;
    s << std::put_time(&t, "%Y-%m-%dT%H:%M:%SZ");
    return s.str();
}
Image load_image(const fs::path &p) {
    auto size = fs::file_size(p);
    if (!size || size > 128 * 1024 * 1024)
        throw cymcp::Error("InvalidImage", "Image must be between 1 byte and 128 MiB");
    std::vector<unsigned char> b(static_cast<std::size_t>(size));
    std::ifstream f(p, std::ios::binary);
    f.read(reinterpret_cast<char *>(b.data()), std::streamsize(b.size()));
    Image image;
    int channels;
    auto *bytes = stbi_load_from_memory(b.data(), int(b.size()), &image.width, &image.height, &channels, 4);
    if (!bytes)
        throw cymcp::Error("InvalidImage", stbi_failure_reason());
    if (int64_t(image.width) * image.height > 64000000) {
        stbi_image_free(bytes);
        throw cymcp::Error("InvalidImage", "Image exceeds 64 megapixels");
    }
    image.rgba.assign(bytes, bytes + std::size_t(image.width) * image.height * 4);
    stbi_image_free(bytes);
    return image;
}
Image resize_image(const Image &in, int w, int h) {
    Image out{w, h, std::vector<unsigned char>(std::size_t(w) * h * 4)};
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float sx = (x + .5f) * in.width / w - .5f, sy = (y + .5f) * in.height / h - .5f;
            int ix = int(std::floor(sx)), iy = int(std::floor(sy));
            float fx = sx - ix, fy = sy - iy;
            for (int c = 0; c < 4; c++) {
                float value = 0;
                for (int dy = 0; dy < 2; dy++)
                    for (int dx = 0; dx < 2; dx++)
                        value += in.rgba[(std::size_t(std::clamp(iy + dy, 0, in.height - 1)) * in.width +
                                          std::clamp(ix + dx, 0, in.width - 1)) *
                                             4 +
                                         c] *
                                 (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy);
                out.rgba[(std::size_t(y) * w + x) * 4 + c] =
                    static_cast<unsigned char>(std::clamp(value, 0.f, 255.f));
            }
        }
    return out;
}
std::vector<unsigned char> png(const Image &image) {
    std::vector<unsigned char> out;
    auto callback = [](void *p, void *b, int n) {
        auto &v = *static_cast<std::vector<unsigned char> *>(p);
        auto *bytes = static_cast<unsigned char *>(b);
        v.insert(v.end(), bytes, bytes + n);
    };
    if (!stbi_write_png_to_func(callback, &out, image.width, image.height, 4, image.rgba.data(),
                                image.width * 4))
        throw cymcp::Error("WriteFailed", "PNG encoding failed");
    return out;
}
float dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 normalized(Vec3 a) {
    float l = std::sqrt(dot(a, a));
    return l > 1e-12f ? a * (1 / l) : Vec3{0, 1, 0};
}
} // namespace lm
