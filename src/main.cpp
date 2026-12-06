#include <cstdint>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "ast/translation_unit.h"
#include "codegen/execute.h"
#include "codegen/riscv.h"
#include "common/diagnostic.h"
#include "common/source.h"
#include "ir/lowering.h"
#include "ir/tac_printer.h"
#include "ir/tac_reader.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include "sema/sema.h"

namespace {

enum class Mode : std::uint8_t { EmitAssembly, Execute, DumpTokens, DumpAst, DumpIr };

std::optional<Mode> ParseMode(std::string_view arg) {
    if (arg == "-x" || arg == "-execute" || arg == "--execute") return Mode::Execute;
    if (arg == "--dump-token") return Mode::DumpTokens;
    if (arg == "--dump-ast") return Mode::DumpAst;
    if (arg == "--dump-ir") return Mode::DumpIr;
    return std::nullopt;
}

int Usage() {
    std::cerr << "Usage: int3402e [--dump-token|--dump-ast|--dump-ir] [--] [source-file]\n"
                 "       int3402e (-x|-execute|--execute) [--] source-file|file.tac\n";
    return 1;
}

void ReportDiagnostics(const common::DiagnosisEngine& diag) {
    diag.Print();
    diag.Summarize();
}

}  // namespace

int main(int argc, char* argv[]) {
    std::optional<Mode> mode;
    bool                positional  = false;
    const char*         source_file = nullptr;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (!positional && arg == "--") {
            positional = true;
        } else if (!positional && arg.starts_with('-')) {
            if (mode) return Usage();
            mode = ParseMode(arg);
            if (!mode) return Usage();
        } else if (source_file == nullptr) {
            source_file = argv[i];
        } else {
            return Usage();
        }
    }
    const auto selected_mode = mode.value_or(Mode::EmitAssembly);
    if (selected_mode == Mode::Execute && source_file == nullptr) return Usage();

    common::DiagnosisEngine diag;

    std::string source;
    if (source_file != nullptr) {
        auto loaded = common::LoadSource(source_file, diag);
        if (!loaded) {
            ReportDiagnostics(diag);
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

    if (selected_mode == Mode::Execute && std::string_view{source_file}.ends_with(".tac")) {
        const auto program = ir::ReadTac(source, diag);
        if (!program) {
            ReportDiagnostics(diag);
            return 1;
        }
        return codegen::ExecuteRiscv(*program, std::cerr);
    }

    lexer::Lexer lex{diag};
    const auto   tokens = lex.Tokenize(source);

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
    // Parser recovery drops malformed statements; halt before sema to avoid
    // phantom undeclared-identifier cascades.
    if (diag.HasErrors() || selected_mode == Mode::DumpAst) {
        ReportDiagnostics(diag);
        if (diag.HasErrors()) return 1;
        ast::DumpAst(*result, std::cout);
        return 0;
    }

    sema::SemanticAnalyzer analyzer{diag};
    analyzer.Analyze(*result);
    ReportDiagnostics(diag);
    // Lowering assumes populated AST annotations as preconditions.
    if (diag.HasErrors()) return 1;

    const auto program = ir::Lower(*result);
    if (selected_mode == Mode::Execute) return codegen::ExecuteRiscv(program, std::cerr);
    if (selected_mode == Mode::DumpIr) {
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
