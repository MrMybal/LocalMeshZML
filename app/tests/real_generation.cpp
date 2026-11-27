// Native retained-session generation validator; excluded from production archives.
#include <chrono>
#include <iostream>
#include <localmesh/native.hpp>
using namespace lm;
int main(int argc, char **argv) {
    if (argc < 4 || argc > 6) {
        std::cerr << "Usage: localmesh_real_generation ROOT IMAGE OUTPUT_DIRECTORY [TIER] [SEED]\n";
        return 2;
    }
    try {
        auto root = fs::absolute(path(argv[1]));
        auto destination = fs::absolute(path(argv[3]));
        fs::create_directories(destination);
        Runtime runtime(root);
        auto actor = identifier();
        auto session = runtime.session(actor, false);
        auto job = runtime.submit(actor, session, "generate",
                                  {{"image", utf8(fs::absolute(path(argv[2])))},
                                   {"tier", argc >= 5 ? argv[4] : "draft"},
                                   {"seed", argc == 6 ? std::stoi(argv[5]) : 42},
                                   {"export_quads", true}},
                                  {{"executionTimeout", 86400}});
        std::string step;
        while (job["state"] != "Completed" && job["state"] != "Failed" && job["state"] != "Cancelled") {
            auto progress = job.value("progress", Json::object());
            auto current = progress.value("currentStep", "");
            if (step != current) {
                step = current;
                std::cout << progress.value("percent", 0.f) << "% " << step << '\n' << std::flush;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            job = runtime.job(actor, job.at("jobId"));
        }
        write_json(destination / "validation-job.json", job);
        if (job["state"] != "Completed")
            throw std::runtime_error(job.value("error", Json::object()).dump());
        auto exported = runtime.request(actor, "ExportJob",
                                        {{"jobId", job.at("jobId")}, {"destination", utf8(destination)}});
        write_json(destination / "validation-result.json", exported);
        std::cout << exported.dump(2) << '\n';
        runtime.request(actor, "CloseSession", {{"sessionId", session}});
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
