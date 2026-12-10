#include "codegen/execute.h"

#include <spawn.h>
#include <sys/wait.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <string>
#include <system_error>
#include <vector>

#include "codegen/riscv.h"

namespace codegen {

namespace {

class TemporaryDirectory {
public:
    explicit TemporaryDirectory(std::error_code& error) {
        const auto base = std::filesystem::temp_directory_path(error);
        if (error) return;
        const auto absolute_base = std::filesystem::absolute(base, error);
        if (error) return;
        auto name = (absolute_base / "int3402e-XXXXXX").string();
        if (::mkdtemp(name.data()) == nullptr) {
            error = {errno, std::generic_category()};
            return;
        }
        path = name;
    }

    ~TemporaryDirectory() {
        if (path.empty()) return;
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }

    TemporaryDirectory(const TemporaryDirectory&)            = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    std::filesystem::path path;
};

int RunTool(std::vector<std::string> args, std::ostream& errors, const char* fallback = nullptr) {
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);

    pid_t child{};
    int   error = ::posix_spawnp(&child, argv[0], nullptr, nullptr, argv.data(), environ);
    if (error == ENOENT && fallback != nullptr) {
        args[0] = fallback;
        argv[0] = args[0].data();
        error   = ::posix_spawnp(&child, argv[0], nullptr, nullptr, argv.data(), environ);
    }
    if (error != 0) {
        errors << "Unable to start " << args[0] << ": " << std::strerror(error) << '\n';
        return 1;
    }

    int status{};
    while (::waitpid(child, &status, 0) == -1) {
        if (errno == EINTR) continue;
        errors << "Unable to wait for " << args[0] << ": " << std::strerror(errno) << '\n';
        return 1;
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 1;
}

}  // namespace

int ExecuteRiscv(const ir::Program& program, std::ostream& errors) {
    std::error_code          error;
    const TemporaryDirectory temporary{error};
    if (error) {
        errors << "Unable to create a temporary directory: " << error.message() << '\n';
        return 1;
    }

    const auto    assembly   = (temporary.path / "program.s").string();
    const auto    object     = (temporary.path / "program.o").string();
    const auto    executable = (temporary.path / "program").string();
    std::ofstream out{assembly};
    if (out) GenerateRiscv(program, out);
    out.close();
    if (!out) {
        errors << "Unable to write temporary RISC-V assembly\n";
        return 1;
    }

    if (RunTool({"llvm-mc", "-triple=riscv32-unknown-linux-gnu", "-mattr=+m", "-filetype=obj",
                 assembly, "-o", object},
                errors) != 0) {
        errors << "RV32IM assembly failed\n";
        return 1;
    }
    if (RunTool({"ld.lld", "-m", "elf32lriscv", object, "-o", executable}, errors) != 0) {
        errors << "RV32IM link failed\n";
        return 1;
    }
    return RunTool({"qemu-riscv32", executable}, errors, "qemu-riscv32-static");
}

}  // namespace codegen
