#include "common/compilation_outputs.h"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <system_error>
#include <utility>
#include <variant>

#include "codegen/riscv.h"
#include "ir/tac_printer.h"

namespace driver {
namespace {

namespace fs = std::filesystem;

class StagingDirectory {
public:
    explicit StagingDirectory(const fs::path& parent)
        : path_{(parent / ".int3402e-XXXXXX").string()} {
        if (::mkdtemp(path_.data()) == nullptr) {
            error_ = {errno, std::generic_category()};
            path_.clear();
        }
    }

    ~StagingDirectory() {
        if (path_.empty()) return;
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }

    StagingDirectory(const StagingDirectory&)            = delete;
    StagingDirectory& operator=(const StagingDirectory&) = delete;

    [[nodiscard]] std::string Publish(const fs::path& destination, const auto& emit) const {
        const auto name = destination.string();
        if (error_) return "cannot stage output '" + name + "': " + error_.message();

        // A private sibling directory keeps the rename on the same filesystem.
        const auto    staged = fs::path{path_} / destination.filename();
        std::ofstream out{staged, std::ios::binary};
        if (!out) return "cannot open temporary output for '" + name + "'";
        emit(out);
        out.close();
        if (!out) return "cannot write output '" + name + "'";

        std::error_code error;
        fs::rename(staged, destination, error);
        if (error) return "cannot publish output '" + name + "': " + error.message();
        return {};
    }

private:
    std::string     path_;
    std::error_code error_;
};

std::size_t Utf8Length(std::string_view remaining) {
    const auto  first = static_cast<unsigned char>(remaining.front());
    std::size_t length;
    if (first >= 0xc2 && first <= 0xdf) {
        length = 2;
    } else if (first >= 0xe0 && first <= 0xef) {
        length = 3;
    } else if (first >= 0xf0 && first <= 0xf4) {
        length = 4;
    } else {
        return 0;
    }
    if (remaining.size() < length) return 0;

    const auto second = static_cast<unsigned char>(remaining[1]);
    if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
        (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) {
        return 0;
    }
    for (const char character : remaining.substr(1, length - 1)) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte < 0x80 || byte > 0xbf) return 0;
    }
    return length;
}

void WriteJsonString(std::ostream& out, std::string_view value) {
    constexpr std::string_view hex = "0123456789abcdef";
    out.put('"');
    while (!value.empty()) {
        const auto  byte   = static_cast<unsigned char>(value.front());
        std::size_t length = 1;
        if (byte == '"' || byte == '\\') {
            out.put('\\').put(value.front());
        } else if (byte < 0x20) {
            out << "\\u00" << hex[byte >> 4] << hex[byte & 0xf];
        } else if (byte < 0x80) {
            out.put(value.front());
        } else if (const auto utf8 = Utf8Length(value); utf8 != 0) {
            length = utf8;
            out << value.substr(0, length);
        } else {
            // Diagnostics can quote malformed bytes from the source file.
            out << "\\ufffd";
        }
        value.remove_prefix(length);
    }
    out.put('"');
}

template <typename Range, typename Emit>
void WriteJsonArray(std::ostream& out, const Range& records, const Emit& emit) {
    out.put('[');
    std::string_view separator = "\n    ";
    for (const auto& record : records) {
        out << std::exchange(separator, ",\n    ");
        emit(record);
    }
    if (!records.empty()) out << "\n  ";
    out.put(']');
}

std::string VariableName(const std::string& name, std::size_t id) {
    return name + '.' + std::to_string(id);
}

std::string_view QuadrupleOp(ir::BinOp op) {
    switch (op) {
        case ir::BinOp::Add: return "ADD";
        case ir::BinOp::Mul: return "MUL";
        case ir::BinOp::Eq: return "EQ";
        case ir::BinOp::Gt: return "GT";
        case ir::BinOp::Ge: return "GE";
    }
    std::abort();
}

class QuadrupleWriter {
public:
    explicit QuadrupleWriter(std::ostream& out) : out_{out} {}

    void operator()(const ir::CopyInst& inst) const {
        Write("ASSIGN", inst.src, nullptr, inst.dst);
    }

    void operator()(const ir::BinOpInst& inst) const {
        Write(QuadrupleOp(inst.op), inst.lhs, inst.rhs, inst.dst);
    }

    void operator()(const ir::LabelInst& inst) const {
        Write("LABEL", nullptr, nullptr, inst.label);
    }

    void operator()(const ir::GotoInst& inst) const {
        Write("GOTO", nullptr, nullptr, inst.target);
    }

    void operator()(const ir::CondGotoInst& inst) const {
        Write(inst.cond == ir::BranchCond::IfFalse ? "IF_FALSE" : "IF_TRUE", inst.value, nullptr,
              inst.target);
    }

    void operator()(const ir::PrintInst& inst) const {
        Write("PRINT", inst.value, nullptr, nullptr);
    }

private:
    void Write(std::string_view op, const auto& arg1, const auto& arg2, const auto& result) const {
        out_.put('[');
        WriteJsonString(out_, op);
        out_ << ", ";
        Value(arg1);
        out_ << ", ";
        Value(arg2);
        out_ << ", ";
        Value(result);
        out_.put(']');
    }

    void Value(std::nullptr_t) const { out_ << "null"; }
    void Value(ir::Int literal) const { out_ << literal.value; }
    void Value(const ir::Var& var) const { WriteJsonString(out_, VariableName(var.name, var.id)); }
    void Value(ir::Temp temp) const { WriteJsonString(out_, 't' + std::to_string(temp.id)); }
    void Value(ir::Label label) const { WriteJsonString(out_, 'L' + std::to_string(label.id)); }

    template <typename... T>
    void Value(const std::variant<T...>& value) const {
        std::visit([this](const auto& operand) { this->Value(operand); }, value);
    }

    std::ostream& out_;
};

}  // namespace

CompilationOutputs::CompilationOutputs(fs::path source) : source_{std::move(source)} {}

void CompilationOutputs::Collect(std::string_view code, const common::DiagnosisEngine& diag) {
    const auto diagnostics = diag.Collected();
    for (const auto& diagnostic : diagnostics.subspan(collected_)) {
        if (diagnostic.severity == common::Severity::kError) {
            errors_.push_back({code, diagnostic.loc.line, diagnostic.message});
        }
    }
    collected_ = diagnostics.size();
}

int CompilationOutputs::Finish(std::optional<std::span<const sema::Symbol>> symbols,
                               const ir::Program*                           program) {
    const StagingDirectory staging{source_.parent_path()};
    const auto             publish = [&](const char* extension, const auto& emit) {
        auto destination = source_;
        destination.replace_extension(extension);
        return staging.Publish(destination, emit);
    };
    const auto record_output_error = [&](std::string_view code, std::string message) {
        if (message.empty()) return;
        std::cerr << "error: " << message << '\n';
        errors_.push_back({code, 0, std::move(message)});
    };

    if (program != nullptr) {
        record_output_error(
            "TAC", publish(".tac", [&](std::ostream& out) { ir::PrintTac(*program, out); }));
        if (errors_.empty()) {
            record_output_error("CDG", publish(".s", [&](std::ostream& out) {
                                    codegen::GenerateRiscv(*program, out,
                                                           codegen::AssemblyFormat::Standalone);
                                }));
        }
    }

    auto log_error = publish(".log", [&](std::ostream& out) { PrintLog(out, symbols, program); });
    if (!log_error.empty()) {
        std::cerr << "error: " << log_error << '\n';
        return 1;
    }
    return errors_.empty() ? 0 : 1;
}

void CompilationOutputs::PrintLog(std::ostream&                                out,
                                  std::optional<std::span<const sema::Symbol>> symbols,
                                  const ir::Program*                           program) const {
    out << "{\n  \"source\": ";
    WriteJsonString(out, source_.filename().string());
    out << ",\n  \"status\": " << (errors_.empty() ? "\"success\"" : "\"failed\"")
        << ",\n  \"errors\": ";
    WriteJsonArray(out, errors_, [&](const Error& error) {
        out << "{\"code\": ";
        WriteJsonString(out, error.code);
        out << ", \"line\": ";
        if (error.line > 0) {
            out << error.line;
        } else {
            out << "null";
        }
        out << ", \"message\": ";
        WriteJsonString(out, error.message);
        out.put('}');
    });

    out << ",\n  \"symbols\": ";
    if (symbols) {
        WriteJsonArray(out, *symbols, [&](const sema::Symbol& symbol) {
            out << "{\"id\": ";
            WriteJsonString(out, VariableName(symbol.name, symbol.id));
            out << ", \"name\": ";
            WriteJsonString(out, symbol.name);
            out << ", \"type\": ";
            WriteJsonString(out, symbol.type);
            out << ", \"scope\": ";
            WriteJsonString(out, 'S' + std::to_string(symbol.scope));
            out << ", \"line\": " << symbol.line << '}';
        });
    } else {
        out << "null";
    }

    out << ",\n  \"tac\": ";
    if (program != nullptr) {
        const QuadrupleWriter write{out};
        WriteJsonArray(out, program->instructions,
                       [&](const ir::Instruction& inst) { std::visit(write, inst); });
    } else {
        out << "null";
    }
    out << "\n}\n";
}

}  // namespace driver
