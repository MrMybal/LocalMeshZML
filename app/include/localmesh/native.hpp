// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <array>
#include <cymcp/process.hpp>
#include <cytools/communication.hpp>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <random>
#include <span>
#include <thread>
#include <unordered_map>

namespace lm {
namespace fs = std::filesystem;
using Json = cymcp::Json;
using Floats = std::vector<float>;
using Coord = std::array<int, 3>;
struct CoordHash {
    std::size_t operator()(const Coord &coordinate) const noexcept {
        uint64_t hash = 1469598103934665603ull;
        for (auto axis : coordinate)
            hash = (hash ^ uint32_t(axis)) * 1099511628211ull;
        return std::size_t(hash ^ (hash >> 32));
    }
};
using Progress = std::function<void(float, const std::string &)>;
using Log = std::function<void(const std::string &)>;
std::string utf8(const fs::path &);
fs::path path(const std::string &);
Json read_json(const fs::path &);
void write_json(const fs::path &, const Json &);
Floats read_floats(const fs::path &, std::size_t count);
void write_floats(const fs::path &, std::span<const float>);
std::string identifier();
std::string timestamp();
Json background_policy();
uint64_t available_memory();
uint64_t reserved_memory();
// Trusted host estimate, not a runtime setting or job parameter. Small protocol
// fixtures can supply their actual footprint; production hosts use the default.
struct GenerationMemory {
    uint64_t working_bytes = uint64_t(6) * 1024 * 1024 * 1024;
    void admit(uint64_t available, uint64_t reserve) const;
};
class MemoryWatch {
    std::shared_ptr<std::atomic_bool> pressure_ = std::make_shared<std::atomic_bool>(false);
    std::jthread thread_;

  public:
    explicit MemoryWatch(const cymcp::Cancellation &);
    void stop() {
        thread_.request_stop();
        if (thread_.joinable())
            thread_.join();
    }
    bool pressured() const {
        return pressure_->load();
    }
};
struct Image {
    int width = 0, height = 0;
    std::vector<unsigned char> rgba;
};
Image load_image(const fs::path &);
Image resize_image(const Image &, int width, int height);
std::vector<unsigned char> png(const Image &);
struct Stage {
    fs::path probe, weights;
};
struct Config {
    std::string backend = "cpu", pjrt = "cpu", device = "cpu:0";
    fs::path scratch, descriptor;
    std::map<std::string, Stage> stages;
    std::map<std::string, std::string> environment;
    std::size_t max_sparse_rows = 49152, max_decoded_rows = 8000000;
    bool retain_decoded_checkpoint = false;
    static Config from_json(const Json &, const fs::path &base);
    Json json() const;
    void validate(const std::string &tier) const;
};
struct Sparse {
    std::vector<Coord> coords;
    Floats values;
    std::size_t width = 0;
};
struct Guide {
    std::vector<Coord> coords;
    std::vector<std::array<bool, 8>> active;
};
struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3 operator+(Vec3 b) const {
        return {x + b.x, y + b.y, z + b.z};
    }
    Vec3 operator-(Vec3 b) const {
        return {x - b.x, y - b.y, z - b.z};
    }
    Vec3 operator*(float s) const {
        return {x * s, y * s, z * s};
    }
};
float dot(Vec3, Vec3);
Vec3 cross(Vec3, Vec3);
Vec3 normalized(Vec3);
struct Vertex {
    Vec3 position, normal;
    std::array<float, 2> uv{};
};
struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<std::array<uint32_t, 4>> quads;
    Image base_color, metallic_roughness;
    Json processing = Json::object();
};
struct RunContext {
    Config config;
    fs::path workspace;
    cymcp::Cancellation cancel;
    Progress progress;
    Log log;
    Json placements = Json::array();
    GenerationMemory generation_memory;
    void check() const {
        cancel.check();
    }
    fs::path file(const std::string &) const;
    void verify_placement(const std::string &stage, const std::string &message);
    Floats execute(const std::string &stage, std::vector<Floats> inputs,
                   const std::function<std::vector<std::string>(const Stage &, const std::vector<fs::path> &,
                                                                const fs::path &)> &,
                   std::size_t outputs);
};
class Flow {
    RunContext &context_;
    std::string stage_;
    std::unique_ptr<cymcp::Process> process_;
    std::string buffered_;
    std::size_t rows_, width_;
    std::string take(std::size_t);
    std::string line();

  public:
    Flow(RunContext &, std::string stage, std::string profile, std::size_t rows, std::size_t context_rows,
         std::size_t width);
    Floats predict(const Floats &, const Floats &coordinates, float timestep, const Floats &conditioning,
                   const Floats &projection);
    ~Flow();
};
std::vector<float> neighbor_indices(const std::vector<Coord> &);
Sparse upsample(const Sparse &, const Floats &combined, std::size_t channels, std::size_t target,
                const Guide &, std::size_t limit);
std::pair<Sparse, std::vector<Guide>> decode_vae(RunContext &, const Sparse &, const std::string &,
                                                 const std::vector<Guide> *guided = nullptr);
Mesh extract_mesh(const Sparse &, int resolution);
void simplify_mesh(Mesh &, int target_faces, const cymcp::Cancellation &, const Progress & = {});
void bake_material(Mesh &, const Sparse &, int resolution, int texture_size, const cymcp::Cancellation &,
                   const Progress &progress = {});
void write_glb(const fs::path &, const Mesh &);
Mesh read_glb(const fs::path &);
void write_obj(const fs::path &, const Mesh &);
Floats sample_euler(Flow &, const std::vector<Coord> &, const std::vector<Floats> &conditioning,
                    const Floats &concat, int width, int steps, float guidance, float rescale,
                    std::array<float, 2> interval, float guidance_rescale, std::mt19937 &, RunContext &,
                    const std::string &, float start, float extent);
Json generate(RunContext &, const Json &parameters);
Json diagnose(const Config &, const std::string &tier);
Json prepare_checkpoint(RunContext &, const std::string &stage, const fs::path &checkpoint,
                        const fs::path &model_config, const fs::path &destination);
Json synchronize_models(const fs::path &, const cymcp::Cancellation &);
Json install_models(RunContext &, const fs::path &, const Json &, const std::string &credential);
Json manifest();
class Runtime {
  public:
    explicit Runtime(fs::path root, GenerationMemory memory = {});
    ~Runtime();
    fs::path root;
    Json host(const Json &request);
    Json request(const std::string &principal, const std::string &method, const Json &parameters);
    Json job(const std::string &principal, const std::string &id);
    std::string session(const std::string &principal, bool temporary);
    Json submit(const std::string &principal, const std::string &session, const std::string &operation,
                Json parameters, Json options = Json::object());
    void cancel(const std::string &principal, const std::string &id);
    void close();
    Json model_status();
    void rescan_models();
    void set_provider_credential(std::string);

  private:
    struct Job;
    struct Lifetime;
    GenerationMemory generation_memory_;
    std::unique_ptr<Lifetime> lifetime_;
    Json controls_;
    Json model_status_ = {{"state", "Pending"}};
    std::thread model_thread_;
    cymcp::Cancellation model_cancellation_;
    bool model_scan_requested_ = true;
    std::string provider_credential_;
    struct Session {
        std::string owner;
        bool temporary = true;
        bool closing = false;
    };
    std::mutex mutex_, workload_mutex_;
    std::condition_variable cv_;
    bool stopping_ = false;
    std::thread thread_;
    std::map<std::string, std::shared_ptr<Job>> jobs_;
    std::deque<std::shared_ptr<Job>> queue_;
    std::map<std::string, Session> sessions_;
    Json events_ = Json::array();
    void work();
    void model_work();
};
int desktop(Runtime &, const std::vector<std::string> &);
int app_main(int, char **);
} // namespace lm
