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

enum class Mode : std::uint8_t { DumpAst, DumpIr, EmitAssembly, Execute };

int Usage() {
    std::cerr << "Usage: int3402e [--dump-ast|--dump-ir|-S] [--] [source-file]\n"
                 "       int3402e (-x|--execute) [--] file.tac\n";
    return 1;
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
        } else if (!positional && arg == "--dump-ast") {
            if (mode) return Usage();
            mode = Mode::DumpAst;
        } else if (!positional && arg == "--dump-ir") {
            if (mode) return Usage();
            mode = Mode::DumpIr;
        } else if (!positional && arg == "-S") {
            if (mode) return Usage();
            mode = Mode::EmitAssembly;
        } else if (!positional && (arg == "-x" || arg == "--execute")) {
            if (mode) return Usage();
            mode = Mode::Execute;
        } else if (source_file == nullptr) {
            source_file = argv[i];
        } else {
            return Usage();
        }
    }
    if (mode == Mode::Execute && source_file == nullptr) return Usage();

    common::DiagnosisEngine diag;

    std::string source;
    if (source_file != nullptr) {
        auto loaded = common::LoadSource(source_file, diag);
        if (!loaded) {
            diag.Print();
            diag.Summarize();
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

    if (mode == Mode::Execute) {
        const auto program = ir::ReadTac(source, diag);
        if (!program) {
            diag.Print();
            diag.Summarize();
            return 1;
        }
        return codegen::ExecuteRiscv(*program, std::cerr);
    }

    lexer::Lexer lex{diag};
    const auto   tokens = lex.Tokenize(source);

    if (mode == Mode::DumpAst || mode == Mode::DumpIr || mode == Mode::EmitAssembly) {
        parser::Parser parser{source, tokens, diag};
        auto           result = parser.ParseTranslationUnit();
        if (mode == Mode::DumpAst) {
            diag.Print();
            diag.Summarize();
            if (diag.HasErrors()) return 1;
            ast::DumpAst(*result, std::cout);
            return 0;
        }

        // Parser recovery drops malformed statements; halt before sema to avoid
        // phantom undeclared-identifier cascades.
        if (diag.HasErrors()) {
            diag.Print();
            diag.Summarize();
            return 1;
        }

        sema::SemanticAnalyzer analyzer{diag};
        analyzer.Analyze(*result);
        diag.Print();
        diag.Summarize();
        // Lowering assumes populated AST annotations as preconditions.
        if (diag.HasErrors()) return 1;

        const auto program = ir::Lower(*result);
        if (mode == Mode::EmitAssembly) {
            codegen::GenerateRiscv(program, std::cout);
            if (!std::cout.flush()) {
                std::cerr << "Failed to write RISC-V assembly\n";
                return 1;
            }
        } else {
            ir::PrintTac(program, std::cout);
        }
        return 0;
    }

    diag.Print();
    diag.Summarize();
    if (diag.HasErrors()) return 1;

    for (const auto& token : tokens) {
        std::cout << "token = " << static_cast<int>(token.kind) << ", lexeme = \"" << token.lexeme
                  << "\"\n";
    }

    return 0;
}
