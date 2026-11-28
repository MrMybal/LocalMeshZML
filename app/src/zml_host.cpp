// SPDX-License-Identifier: Apache-2.0
// Model/session ownership and RNG remain in LocalMesh; host kernels live in zml_lib.
#include "zml_host_bridge.hpp"
#include <algorithm>

namespace lm {
Floats sample_euler(Flow &flow, const std::vector<Coord> &coords, const std::vector<Floats> &conditioning,
                    const Floats &concat, int width, int steps, float guidance, float rescale,
                    std::array<float, 2> interval, float guidance_rescale, std::mt19937 &random,
                    RunContext &c, const std::string &name, float start, float extent) {
    c.check();
    if (steps < 1 || steps > 200 || conditioning.empty() || width < 1 || coords.empty() ||
        conditioning.size() > UINT32_MAX)
        throw cymcp::Error("InvalidSampler", "Invalid flow sampler settings");
    const auto count = host_product(coords.size(), size_t(width));
    if (!concat.empty() && concat.size() != count)
        throw cymcp::Error("InvalidTensor", "Shape and texture latent grids differ");
    for (const auto &cond : conditioning)
        if (cond.empty() || cond.size() != conditioning.front().size())
            throw cymcp::Error("InvalidTensor", "Flow conditioning grids differ");
    Floats values(count), xyz;
    xyz.reserve(host_product(coords.size(), 3));
    for (const auto &coord : coords)
        for (auto a : coord)
            xyz.push_back(float(a));
    std::normal_distribution<float> normal;
    for (auto &value : values)
        value = normal(random);
    Floats negative(conditioning.front().size()), projection(coords.size()), packed;
    if (!concat.empty())
        packed.resize(host_product(count, 2));
    HostCall call(&c);
    struct Predict {
        HostCall &call;
        Flow &flow;
        const std::vector<Floats> &conditioning;
        const Floats &concat, &values, &xyz, &negative, &projection;
        Floats &packed;
        size_t rows, width;
        static int run(void *user, const float *state, size_t count, float time, uint32_t view,
                       int unconditional, float *output) noexcept {
            auto &self = *static_cast<Predict *>(user);
            return self.call.invoke([&] {
                if (state != self.values.data() || count != self.values.size())
                    throw cymcp::Error("InvalidSampler", "Unexpected sampler state buffer");
                if (!self.concat.empty())
                    for (size_t row = 0; row < self.rows; ++row) {
                        std::copy_n(state + row * self.width, self.width,
                                    self.packed.data() + row * self.width * 2);
                        std::copy_n(self.concat.data() + row * self.width, self.width,
                                    self.packed.data() + row * self.width * 2 + self.width);
                    }
                const auto &cond = unconditional ? self.negative : self.conditioning.at(view);
                auto result = self.flow.predict(self.concat.empty() ? self.values : self.packed, self.xyz,
                                                time, cond, self.projection);
                if (result.size() != count)
                    throw cymcp::Error("InvalidTensor", "Wrong flow prediction size");
                std::copy(result.begin(), result.end(), output);
            });
        }
    } predict{call,     flow,       conditioning, concat,        values,       xyz,
              negative, projection, packed,       coords.size(), size_t(width)};
    call.on_progress = [&](uint64_t done, uint64_t total) {
        if (c.progress)
            c.progress(start + extent * float(done) / float(total),
                       name + " " + std::to_string(done) + "/" + std::to_string(total));
    };
    zml_host_euler_options options{uint32_t(steps),
                                   uint32_t(conditioning.size()),
                                   guidance,
                                   rescale,
                                   interval[0],
                                   interval[1],
                                   guidance_rescale,
                                   1000.f,
                                   c.generation_memory.working_bytes};
    call.finish(
        zml_host_sample_euler(values.data(), values.size(), &options, Predict::run, &predict, &call.control));
    return values;
}

Floats neighbor_indices(const std::vector<Coord> &coords) {
    return neighbor_indices_shared(coords, nullptr);
}
Floats neighbor_indices_shared(const std::vector<Coord> &coords, RunContext *context) {
    HostCall call(context);
    if (context)
        context->check();
    Floats result(host_product(coords.size(), 27));
    call.finish(zml_host_sparse_neighbors(host_coords(coords), coords.size(), result.data(), result.size(),
                                          &call.control));
    return result;
}

Sparse upsample(const Sparse &in, const Floats &combined, size_t channels, size_t target, const Guide &guide,
                size_t limit) {
    return upsample_shared(in, combined, channels, target, guide, limit, nullptr);
}
Sparse upsample_shared(const Sparse &in, const Floats &combined, size_t channels, size_t target,
                       const Guide &guide, size_t limit, RunContext *context) {
    HostCall call(context);
    if (context)
        context->check();
    if (in.coords.empty() || guide.coords.size() != in.coords.size() ||
        guide.active.size() != guide.coords.size() || combined.size() % in.coords.size() || channels % 8 ||
        !target)
        throw cymcp::Error("InvalidSubdivision", "Invalid sparse subdivision dimensions");
    std::vector<uint8_t> masks(guide.active.size());
    size_t rows = 0;
    for (size_t i = 0; i < masks.size(); ++i) {
        if (context && i % 4096 == 0)
            context->check();
        for (unsigned k = 0; k < 8; ++k)
            if (guide.active[i][k]) {
                masks[i] |= uint8_t(1u << k);
                rows = host_sum(rows, 1);
                if (rows > limit)
                    throw cymcp::Error("ResourceLimit",
                                       "Decoded sparse grid exceeds its configured row budget");
            }
    }
    if (!rows)
        throw cymcp::Error("EmptySubdivision", "Shape decoder predicted no cells");
    Sparse result;
    result.width = host_sum(target, channels / 8);
    result.coords.resize(rows);
    result.values.resize(host_product(rows, result.width));
    zml_host_subdivide_options options{in.coords.size(), channels, target, guide.coords.size(), limit};
    size_t required = 0;
    call.finish(zml_host_sparse_subdivide_strided(
        host_coords(in.coords), combined.data(), combined.size(), combined.size() / in.coords.size(),
        host_coords(guide.coords), masks.data(), &options, host_coords(result.coords), result.values.data(),
        rows, &required, &call.control));
    if (required != rows)
        throw cymcp::Error("InvalidSubdivision", "Unexpected sparse output count");
    return result;
}
} // namespace lm
