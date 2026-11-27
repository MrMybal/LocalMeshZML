// Deterministic protocol fixture. Never installed with the application.
#include <cstring>
#include <iostream>
#include <localmesh/native.hpp>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
using namespace lm;
int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--resource-policy") {
            std::cout << background_policy().dump() << '\n';
            return 0;
        }
#ifdef _WIN32
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        if (argc == 3 && std::string(argv[1]) == "schema" && std::string(argv[2]) == "official") {
            std::cout << "weight\t2\n";
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "structure" && std::string(argv[2]) == "schema") {
            std::cout << "linear.weight\t2\t2\nqnorm.gamma\t2\t2\n";
            return 0;
        }
        auto placement = []() { return std::string("backend=cpu pjrt=cpu device=cpu:0 shards=1\n"); };
        if (argc == 7 && std::string(argv[6]) == "stream") {
            std::string profile = argv[1];
            auto rows = std::stoull(argv[4]), tokens = std::stoull(argv[5]);
            std::size_t width = profile == "structure" ? 8
                                : profile == "texture" ? 64
                                                       : 32,
                        outwidth = profile == "structure" ? 8 : 32;
            if (std::string(argv[3]).find("slow") != std::string::npos) {
                std::cerr << "SLOW_FIXTURE_STARTED\n" << std::flush;
                std::this_thread::sleep_for(std::chrono::seconds(30));
            }
            std::cout << "ready\n" << std::flush;
            for (;;) {
                char command;
                if (!std::cin.get(command))
                    return 0;
                if (command)
                    return 4;
                std::vector<char> input((rows * width + rows * 3 + 1 + tokens * 1024 + rows) * 4);
                std::cin.read(input.data(), std::streamsize(input.size()));
                if (!std::cin)
                    return 3;
                Floats output(rows * outwidth, 0.f);
                if (std::string(argv[3]).find("affine") != std::string::npos) {
                    auto value = [&](std::size_t at) {
                        float f;
                        std::memcpy(&f, input.data() + at * 4, 4);
                        return f;
                    };
                    float t = value(rows * width + rows * 3);
                    float conditioning = value(rows * width + rows * 3 + 1);
                    for (std::size_t row = 0; row < rows; row++)
                        for (std::size_t channel = 0; channel < outwidth; channel++)
                            output[row * outwidth + channel] =
                                .1f * value(row * width + channel) +
                                .01f * conditioning *
                                    (std::string(argv[3]).find("variance") != std::string::npos
                                         ? float(channel + 1)
                                         : 1.f) +
                                .000001f * t;
                }
                std::cout << placement();
                std::cout.write(reinterpret_cast<char *>(output.data()), std::streamsize(output.size() * 4));
                std::cout.flush();
            }
        } else if (argc == 10 && std::string(argv[1]) == "infer") {
            std::string profile = argv[2], phase = argv[4];
            int level = std::stoi(argv[3]);
            std::size_t rows = std::stoull(argv[7]);
            bool shape = profile == "shape_decode";
            std::array<std::size_t, 5> widths = {1024, 512, 256, 128, 64};
            std::size_t output_width = phase == "post" ? widths[level + 1]
                                       : level == 4    ? (shape ? 7 : 6)
                                                    : widths[level] + widths[level + 1] * 8 + (shape ? 8 : 0);
            Floats output(rows * output_width);
            if (phase == "pre" && level < 4 && shape)
                for (std::size_t i = 0; i < rows; i++)
                    for (int k = 0; k < 8; k++)
                        output[i * output_width + output_width - 8 + k] = 1;
            if (level == 4 && shape)
                for (std::size_t i = 0; i < rows; i++) {
                    for (int a = 3; a < 6; a++)
                        output[i * 7 + a] = (i % 16 == 0 ? 1.f : -1.f);
                    output[i * 7 + 6] = 1;
                }
            write_floats(path(argv[9]), output);
            std::cerr << placement();
        } else if (argc == 11 && std::string(argv[1]) == "decode") {
            Floats output(64 * 64 * 64, -1.f);
            for (int x = 16; x < 18; x++)
                for (int y = 16; y < 18; y++)
                    for (int z = 16; z < 18; z++)
                        output[(x * 64 + y) * 64 + z] = 1;
            write_floats(path(argv[9]), output);
            std::cerr << placement();
        } else if (argc == 7) {
            int size = std::stoi(argv[3]);
            write_floats(path(argv[6]), Floats((5 + std::size_t(size) * size / 256) * 1024, .1f));
            std::cerr << placement();
        } else if (argc == 8) {
            int size = std::stoi(argv[3]);
            write_floats(path(argv[6]), Floats(std::size_t(size) * size, 1.f));
            std::cerr << placement();
        } else
            return 2;
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what();
        return 1;
    }
}
