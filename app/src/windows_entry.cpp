// SPDX-License-Identifier: Apache-2.0
#include <windows.h>

#include <cstdio>
#include <shellapi.h>
#include <string>
#include <vector>
namespace lm {
int app_main(int, char **);
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args)
        return 1;
    std::vector<std::string> strings;
    bool console = false;
    for (int i = 0; i < count; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, args[i], -1, nullptr, 0, nullptr, nullptr);
        std::string s(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, args[i], -1, s.data(), n, nullptr, nullptr);
        s.pop_back();
        if (s == "--cli" || s == "--mcp" || s == "--manifest")
            console = true;
        strings.push_back(std::move(s));
    }
    LocalFree(args);
    if (console && GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE *ignored;
            freopen_s(&ignored, "CONOUT$", "w", stdout);
            freopen_s(&ignored, "CONOUT$", "w", stderr);
            freopen_s(&ignored, "CONIN$", "r", stdin);
        }
    }
    std::vector<char *> argv;
    for (auto &s : strings)
        argv.push_back(s.data());
    return lm::app_main(count, argv.data());
}
