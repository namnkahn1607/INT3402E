#pragma once

#include <cstddef>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/diagnostic.h"
#include "ir/tac.h"
#include "sema/sema.h"

namespace driver {

class CompilationOutputs {
public:
    explicit CompilationOutputs(std::filesystem::path source);

    void Collect(std::string_view code, const common::DiagnosisEngine& diag);
    int  Finish(std::optional<std::span<const sema::Symbol>> symbols = std::nullopt,
                const ir::Program*                           program = nullptr);

private:
    struct Error {
        std::string_view code;
        int              line;
        std::string      message;
    };

    void PrintLog(std::ostream& out, std::optional<std::span<const sema::Symbol>> symbols,
                  const ir::Program* program) const;

    std::filesystem::path source_;
    std::size_t           collected_ = 0;
    std::vector<Error>    errors_;
};

}  // namespace driver
