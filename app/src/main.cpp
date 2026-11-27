// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <iostream>
#include <localmesh/native.hpp>

namespace lm {
int app_main(int argc, char **argv) {
    try {
        auto executable = path(argv[0]);
        if (!fs::exists(executable))
            executable = cymcp::find_executable(argv[0]);
        fs::path root = fs::absolute(executable).parent_path();
        std::vector<std::string> arguments;
        for (int i = 1; i < argc; i++) {
            std::string a = argv[i];
            if (a == "--root") {
                if (++i == argc)
                    throw cymcp::Error("InvalidArguments", "Missing --root path");
                root = fs::absolute(path(argv[i]));
            } else
                arguments.push_back(a);
        }
        for (int i = 0; i < 6 && !fs::exists(root / "app/CMakeLists.txt"); i++) {
            if (root == root.parent_path())
                break;
            root = root.parent_path();
        }
        if (!fs::exists(root / "app/CMakeLists.txt"))
            throw cymcp::Error("InvalidInstallation", "Cannot locate app/CMakeLists.txt; pass --root PATH");
        if (!arguments.empty() && arguments[0] == "--manifest") {
            std::cout << manifest().dump(2) << '\n';
            return 0;
        }
        if (arguments.size() > 1 && arguments[0] == "--cli" &&
            std::find(arguments.begin(), arguments.end(), "--connect") != arguments.end()) {
            arguments.erase(arguments.begin());
            cytools::Communication remote([](const Json &) {
                throw cymcp::Error("InvalidState", "Remote CLI must not construct a local runtime");
                return Json::object();
            });
            return remote.run_cli(arguments);
        }
        Runtime runtime(root);
        if (!arguments.empty() && arguments[0] == "--cli") {
            arguments.erase(arguments.begin());
            cytools::Communication comm([&](const Json &j) { return runtime.host(j); });
            return comm.run_cli(arguments);
        }
        if (!arguments.empty() && arguments[0] == "--mcp") {
            cytools::Communication comm([&](const Json &j) { return runtime.host(j); });
            comm.serve_mcp();
            return 0;
        }
#ifdef LOCALMESH_HEADLESS
        cytools::Communication communication([&](const Json &j) { return runtime.host(j); });
        return communication.run_cli(arguments.empty() ? std::vector<std::string>{"--help"} : arguments);
#else
        return desktop(runtime, arguments);
#endif
    } catch (const std::exception &e) {
        std::cerr << "LocalMeshZML: " << e.what() << '\n';
        return 1;
    }
}
} // namespace lm
int main(int argc, char **argv) {
    return lm::app_main(argc, argv);
}
