// Replays files through LLVMFuzzerTestOneInput without libFuzzer, so every normal build re-runs
// each fuzz target's corpus and regressions (FUZZ-001). Usage: fuzz_<target> <file-or-directory>...
// A law violation aborts, which fails the ctest test; the last line printed names the input.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

// NOLINTNEXTLINE(readability-identifier-naming): name fixed by the libFuzzer ABI
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

int main(int argc, char** argv) {
    std::vector<std::filesystem::path> inputs;
    for (int i = 1; i < argc; ++i) {
        const std::filesystem::path root(argv[i]);
        if (std::filesystem::is_directory(root)) {
            for (const auto& e : std::filesystem::recursive_directory_iterator(root)) {
                if (e.is_regular_file() && e.path().filename() != ".gitkeep") {
                    inputs.push_back(e.path());
                }
            }
        } else if (std::filesystem::exists(root)) {
            inputs.push_back(root);
        }
    }
    std::sort(inputs.begin(), inputs.end());
    for (const auto& path : inputs) {
        std::cout << "replay " << path.string() << "\n" << std::flush; // names the culprit on abort
        std::ifstream in(path, std::ios::binary);
        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in),
                                              std::istreambuf_iterator<char>()};
        LLVMFuzzerTestOneInput(bytes.data(), bytes.size());
    }
    std::cout << "replayed " << inputs.size() << " input(s)\n";
    return inputs.empty() ? 1 : 0; // an empty corpus means the test checks nothing
}
