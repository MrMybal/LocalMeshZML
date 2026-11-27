// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <localmesh/native.hpp>
namespace lm {
struct Form {
    std::string image, tier = "draft";
    int seed = -1, texture = 0, ss = 0, shape = 0, tex = 0, target_faces = 50000;
    float shape_guidance = 0, texture_guidance = 0, real_size = 0;
    bool holes = true, quads = false, override_shape_guidance = false, override_texture_guidance = false;
    Json parameters() const {
        Json p = {
            {"image", image}, {"tier", tier}, {"seed", seed}, {"fill_holes", holes}, {"export_quads", quads}};
        if (texture)
            p["texture_size"] = texture;
        if (target_faces != 50000)
            p["target_faces"] = target_faces;
        if (ss)
            p["steps_structure"] = ss;
        if (shape)
            p["steps_shape"] = shape;
        if (tex)
            p["steps_texture"] = tex;
        if (override_shape_guidance)
            p["shape_guidance"] = shape_guidance;
        if (override_texture_guidance)
            p["texture_guidance"] = texture_guidance;
        if (real_size != 0)
            p["real_size_mm"] = real_size;
        return p;
    }
    void restore(const Json &p) {
        image = p.value("image", "");
        tier = p.value("tier", "draft");
        seed = p.value("seed", -1);
        holes = p.value("fill_holes", true);
        quads = p.value("export_quads", false);
        texture = p.value("texture_size", 0);
        target_faces = p.value("target_faces", 50000);
        ss = p.value("steps_structure", 0);
        shape = p.value("steps_shape", 0);
        tex = p.value("steps_texture", 0);
        override_shape_guidance = p.contains("shape_guidance");
        shape_guidance = p.value("shape_guidance", 0.f);
        override_texture_guidance = p.contains("texture_guidance");
        texture_guidance = p.value("texture_guidance", 0.f);
        real_size = p.value("real_size_mm", 0.f);
    }
};
} // namespace lm
