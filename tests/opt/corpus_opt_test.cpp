#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <string>
#include <vector>

#include "common/diagnostic.h"
#include "common/source.h"
#include "ir/lowering.h"
#include "ir/tac_reader.h"
#include "lexer/lexer.h"
#include "opt/optimize.h"
#include "opt_test_helper.h"
#include "parser/parser.h"
#include "sema/sema.h"

namespace opt {
namespace {

std::vector<std::filesystem::path> ListFixtures(const auto& entries, const char* extension) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry : entries) {
        if (entry.is_regular_file() && entry.path().extension() == extension) {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    return files;
}

ir::Program LowerSourceFile(const std::filesystem::path& path) {
    common::DiagnosisEngine diag;
    const auto              source = common::LoadSource(path.string(), diag);
    EXPECT_TRUE(diag.Collected().empty());
    if (!source) return {};

    lexer::Lexer lexer{diag};
    const auto   tokens = lexer.Tokenize(source->text);
    EXPECT_FALSE(diag.HasErrors());

    parser::Parser parser{source->text, tokens, diag};
    auto           unit = parser.ParseTranslationUnit();
    EXPECT_FALSE(diag.HasErrors());
    if (!unit) return {};

    sema::SemanticAnalyzer analyzer{diag};
    analyzer.Analyze(*unit);
    EXPECT_FALSE(diag.HasErrors());
    return ir::Lower(*unit);
}

TEST(OptCorpusTest, AllLoweredCorpusFixturesPassGateOptimizeAndAblations) {
    const auto fixtures =
        ListFixtures(std::filesystem::recursive_directory_iterator{INT3402E_CORPUS_DIR}, ".cpp");
    ASSERT_FALSE(fixtures.empty());

    const std::array<OptimizeOptions, 5> configs{{
        {},
        {.enable_const_fold = false},
        {.enable_cfg_cleanup = false},
        {.enable_dce = false},
        {.enable_copy_fusion = false},
    }};

    for (const auto& path : fixtures) {
        SCOPED_TRACE(path.filename().string());
        const ir::Program o0 = LowerSourceFile(path);
        for (std::size_t i = 0; i < configs.size(); ++i) {
            SCOPED_TRACE(i);
            (void)opt::test::AssertGateAndOptimize(o0, configs[i]);
        }
    }
}

TEST(OptCorpusTest, AllStandaloneTacFixturesPassGateAndOptimize) {
    const auto fixtures =
        ListFixtures(std::filesystem::directory_iterator{INT3402E_TAC_FIXTURE_DIR}, ".tac");
    ASSERT_FALSE(fixtures.empty());

    for (const auto& path : fixtures) {
        SCOPED_TRACE(path.filename().string());
        common::DiagnosisEngine diag;
        const auto              source = common::LoadSource(path.string(), diag);
        EXPECT_TRUE(diag.Collected().empty());
        ASSERT_TRUE(source.has_value());

        const auto parsed = ir::ReadTac(source->text, diag);
        EXPECT_TRUE(diag.Collected().empty());
        ASSERT_TRUE(parsed.has_value());

        (void)opt::test::AssertGateAndOptimize(*parsed);
    }
}

}  // namespace
}  // namespace opt
