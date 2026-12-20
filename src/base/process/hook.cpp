#include "base/process/hook.hpp"

#include <stdexcept>

namespace lightroot {
namespace fs = std::filesystem;

Env buildEnvironment(const fs::path& work, const std::string& architecture) {
    return {{"HOME", work.string()},
            {"TMPDIR", work.string()},
            {"LC_ALL", "C"},
            {"PATH", "/usr/bin:/bin:/usr/sbin:/sbin"},
            {"LIGHTROOT_ARCH", architecture}};
}

void Hook::run(const fs::path& artifact, const fs::path& work,
               const std::string& architecture) const {
    auto env = buildEnvironment(work, architecture);
    for (const auto& [key, value] : inputs) {
        if (!env.emplace(key, value).second) {
            throw std::invalid_argument("Reserved hook variable: " + key);
        }
    }
    auto args = interpreter;
    args.push_back(script.string());
    args.push_back(artifact.string());
    Command(std::move(args), std::move(env), {.directory = work, .clean = true}).run();
}
} // namespace lightroot
