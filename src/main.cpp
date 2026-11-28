#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

#include "ast/translation_unit.h"
#include "codegen/execute.h"
#include "common/diagnostic.h"
#include "common/source.h"
#include "ir/tac_reader.h"
#include "lexer/lexer.h"
#include "parser/parser.h"

namespace {
int Usage() {
    std::cerr << "Usage: int3402e [--dump-ast] [source-file]\n"
                 "       int3402e (-x|--execute) [--] file.tac\n";
    return 1;
}
}  // namespace

int main(int argc, char* argv[]) {
    bool        dump_ast    = false;
    bool        execute     = false;
    bool        positional  = false;
    const char* source_file = nullptr;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (!positional && arg == "--") {
            positional = true;
        } else if (!positional && arg == "--dump-ast") {
            dump_ast = true;
        } else if (!positional && (arg == "-x" || arg == "--execute")) {
            if (execute) return Usage();
            execute = true;
        } else if (source_file == nullptr) {
            source_file = argv[i];
        } else {
            return Usage();
        }
    }
    if (execute && (dump_ast || source_file == nullptr)) return Usage();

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

    if (execute) {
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

    if (dump_ast) {
        parser::Parser parser{source, tokens, diag};
        auto           result = parser.ParseTranslationUnit();
        diag.Print();
        diag.Summarize();
        if (diag.HasErrors()) return 1;
        ast::DumpAst(*result, std::cout);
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
