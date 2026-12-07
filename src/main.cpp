#include <cstdint>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "ast/translation_unit.h"
#include "codegen/execute.h"
#include "codegen/riscv.h"
#include "common/compilation_outputs.h"
#include "common/diagnostic.h"
#include "common/source.h"
#include "ir/lowering.h"
#include "ir/tac_printer.h"
#include "ir/tac_reader.h"
#include "lexer/lexer.h"
#include "opt/optimize.h"
#include "parser/parser.h"
#include "sema/sema.h"

namespace {

enum class OptLevel : std::uint8_t { O0, O1 };

// Values match the pipeline boundary numbers in docs/CLI.md.
enum class Mode : std::uint8_t {
    DumpTokens   = 1,
    DumpAst      = 2,
    DumpTac      = 4,
    EmitAssembly = 5,
    Execute      = 6,
};

std::optional<OptLevel> ParseOptLevel(std::string_view arg) {
    if (arg == "-O0") return OptLevel::O0;
    if (arg == "-O1") return OptLevel::O1;
    return std::nullopt;
}

std::optional<Mode> ParseMode(std::string_view arg) {
    if (arg == "-x" || arg == "-execute" || arg == "--execute") return Mode::Execute;
    if (arg == "-S") return Mode::EmitAssembly;
    if (arg == "--dump-token") return Mode::DumpTokens;
    if (arg == "--dump-ast") return Mode::DumpAst;
    if (arg == "--dump-tac") return Mode::DumpTac;
    return std::nullopt;
}

int Usage() {
    std::cerr << "Usage: int3402e [-O0|-O1] [-S|--dump-token|--dump-ast|--dump-tac] [--] "
                 "[source-file|file.tac]\n"
                 "       int3402e [-O0|-O1] (-x|-execute|--execute) [--] source-file|file.tac\n";
    return 1;
}

void ReportDiagnostics(const common::DiagnosisEngine& diag) {
    diag.Print();
    diag.Summarize();
}

}  // namespace

int main(int argc, char* argv[]) {
    std::optional<OptLevel> opt_level;
    std::optional<Mode>     mode;
    bool                    positional  = false;
    const char*             source_file = nullptr;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (!positional && arg == "--") {
            positional = true;
        } else if (!positional && arg.starts_with('-')) {
            if (const auto parsed_opt = ParseOptLevel(arg)) {
                if (opt_level) return Usage();
                opt_level = parsed_opt;
            } else if (const auto parsed_mode = ParseMode(arg)) {
                if (mode) return Usage();
                mode = parsed_mode;
            } else {
                return Usage();
            }
        } else if (source_file == nullptr) {
            source_file = argv[i];
        } else {
            return Usage();
        }
    }
    const auto selected_mode = mode.value_or(Mode::EmitAssembly);
    if (selected_mode == Mode::Execute && source_file == nullptr) return Usage();

    const bool is_tac_input =
        source_file != nullptr && std::string_view{source_file}.ends_with(".tac");
    const int startpoint = is_tac_input ? 4 : 0;
    const int endpoint   = static_cast<int>(selected_mode);
    if (!(startpoint < endpoint)) return Usage();
    if (opt_level.has_value() && !(startpoint <= 3 && endpoint >= 4)) return Usage();

    std::optional<driver::CompilationOutputs> outputs;
    if (!mode && source_file != nullptr &&
        std::filesystem::path{source_file}.extension() == ".cpp") {
        outputs.emplace(source_file);
    }

    common::DiagnosisEngine diag;

    std::string source;
    if (source_file != nullptr) {
        auto loaded = common::LoadSource(source_file, diag);
        if (!loaded) {
            ReportDiagnostics(diag);
            if (outputs) {
                outputs->Collect("OTH", diag);
                return outputs->Finish();
            }
            return 1;
        }
        source = std::move(loaded->text);
    } else {
        source.assign(std::istreambuf_iterator<char>(std::cin), {});
        if (std::cin.bad()) {
            std::cerr << "Failed to read standard input\n";
            return 1;
        }
    }

    if (is_tac_input) {
        const auto program = ir::ReadTac(source, diag);
        if (!program) {
            ReportDiagnostics(diag);
            return 1;
        }
        if (selected_mode == Mode::Execute) return codegen::ExecuteRiscv(*program, std::cerr);
        codegen::GenerateRiscv(*program, std::cout, codegen::AssemblyFormat::Fragment);
        if (!std::cout.flush()) {
            std::cerr << "Failed to write RISC-V assembly\n";
            return 1;
        }
        return 0;
    }

    lexer::Lexer lex{diag};
    const auto   tokens = lex.Tokenize(source);
    if (outputs) outputs->Collect("LEX", diag);

    if (selected_mode == Mode::DumpTokens) {
        ReportDiagnostics(diag);
        if (diag.HasErrors()) return 1;
        for (const auto& token : tokens) {
            std::cout << "token = " << static_cast<int>(token.kind) << ", lexeme = \""
                      << token.lexeme << "\"\n";
        }
        return 0;
    }

    parser::Parser parser{source, tokens, diag};
    auto           result = parser.ParseTranslationUnit();
    if (outputs) outputs->Collect("SYN", diag);
    // Parser recovery drops malformed statements; halt before sema to avoid
    // phantom undeclared-identifier cascades.
    if (diag.HasErrors() || selected_mode == Mode::DumpAst) {
        ReportDiagnostics(diag);
        if (diag.HasErrors()) return outputs ? outputs->Finish() : 1;
        ast::DumpAst(*result, std::cout);
        return 0;
    }

    sema::SemanticAnalyzer analyzer{diag};
    analyzer.Analyze(*result);
    if (outputs) outputs->Collect("SEM", diag);
    ReportDiagnostics(diag);
    // Lowering assumes populated AST annotations as preconditions.
    if (diag.HasErrors()) return outputs ? outputs->Finish(analyzer.Symbols()) : 1;

    auto program = ir::Lower(*result);
    if (opt_level == OptLevel::O1) opt::Optimize(program);
    if (outputs) return outputs->Finish(analyzer.Symbols(), &program);
    if (selected_mode == Mode::Execute) return codegen::ExecuteRiscv(program, std::cerr);
    if (selected_mode == Mode::DumpTac) {
        ir::PrintTac(program, std::cout);
        return 0;
    }

    codegen::GenerateRiscv(program, std::cout, codegen::AssemblyFormat::Fragment);
    if (!std::cout.flush()) {
        std::cerr << "Failed to write RISC-V assembly\n";
        return 1;
    }

    return 0;
}
