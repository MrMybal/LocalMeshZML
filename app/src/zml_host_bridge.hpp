// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <exception>
#include <localmesh/native.hpp>
#include <type_traits>
#include <zml_host.h>

namespace lm {
Floats neighbor_indices_shared(const std::vector<Coord> &, RunContext *);
Sparse upsample_shared(const Sparse &, const Floats &, size_t channels, size_t target, const Guide &,
                       size_t limit, RunContext *);
inline size_t host_product(size_t a, size_t b) {
    if (b && a > SIZE_MAX / b)
        throw cymcp::Error("ResourceLimit", "Native host buffer size overflow");
    return a * b;
}
inline size_t host_sum(size_t a, size_t b) {
    if (a > SIZE_MAX - b)
        throw cymcp::Error("ResourceLimit", "Native host buffer size overflow");
    return a + b;
}
// Coord is the C ABI's packed int32 [rows,3] layout; no second coordinate grid.
static_assert(std::is_same_v<Coord::value_type, int32_t> && sizeof(Coord) == 3 * sizeof(int32_t));
inline const int32_t *host_coords(const std::vector<Coord> &coords) {
    return coords.empty() ? nullptr : coords.front().data();
}
inline int32_t *host_coords(std::vector<Coord> &coords) {
    return coords.empty() ? nullptr : coords.front().data();
}

class HostCall {
    RunContext *context_;
    std::exception_ptr failure_;
    static int cancelled(void *user) noexcept {
        auto &self = *static_cast<HostCall *>(user);
        if (self.failure_)
            return 1;
        return self.invoke([&] {
            if (self.context_)
                self.context_->check();
        });
    }
    static void progress(void *user, uint64_t done, uint64_t total) noexcept {
        auto &self = *static_cast<HostCall *>(user);
        if (self.failure_)
            return;
        self.invoke([&] {
            if (self.on_progress)
                self.on_progress(done, total);
        });
    }

  public:
    zml_host_control control;
    std::function<void(uint64_t, uint64_t)> on_progress;
    explicit HostCall(RunContext *context = nullptr)
        : context_(context), control{this, cancelled, progress} {}
    HostCall(const HostCall &) = delete;
    HostCall &operator=(const HostCall &) = delete;
    template <class F> int invoke(F &&f) noexcept {
        if (failure_)
            return 1;
        try {
            f();
            return 0;
        } catch (...) {
            failure_ = std::current_exception();
            return 1;
        }
    }
    void finish(zml_host_status status) const {
        if (failure_)
            std::rethrow_exception(failure_);
        if (status == ZML_HOST_OK)
            return;
        const char *code = status == ZML_HOST_CANCELLED ? "Cancelled"
                           : status == ZML_HOST_RESOURCE_LIMIT || status == ZML_HOST_OUT_OF_MEMORY
                               ? "ResourceLimit"
                           : status == ZML_HOST_INVALID_WEIGHTS ? "InvalidWeights"
                           : status == ZML_HOST_IO_ERROR        ? "WeightsIOFailed"
                                                                : "InvalidTensor";
        throw cymcp::Error(code, zml_host_last_error());
    }
};
} // namespace lm
