#include "kadoka/ai_package/self_consistency_deliberation.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

int g_failures = 0;

/*
{
  "責務": {
    "expect": "条件が偽なら行番号を出して失敗に数える"
  },
  "引数": {
    "condition": "検証する条件",
    "line": "呼び出し行"
  }
}
*/
void expect(bool condition, int line) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL line " << line << "\n";
    }
}

#define EXPECT(condition) expect((condition), __LINE__)

/*
{
  "責務": {
    "expect_error": "deliberateが期待する種別の例外を投げることを検証する"
  },
  "引数": {
    "config": "設定",
    "sampler": "生成口",
    "reevaluator": "再評価口",
    "expected": "期待する失敗の種別",
    "line": "呼び出し行"
  }
}
*/
void expect_error(const DeliberationConfig& config, const CandidateSampler& sampler, const MoveReevaluator& reevaluator,
                  SelfConsistencyVoteErrorCode expected, int line) {
    try {
        static_cast<void>(deliberate(config, sampler, reevaluator));
    } catch (const SelfConsistencyVoteError& error) {
        expect(error.code() == expected, line);
        return;
    }
    expect(false, line);
}

/*
{
  "責務": {
    "check_deliberation": "再評価が順位を決め、得票・分散・稀な手・seedが正しいことを検証する"
  }
}
*/
void check_deliberation() {
    const std::vector<TrajectorySample> samples{{"7g7f", 1.0}, {"7g7f", 3.0}, {"7g7f", 2.0}, {"2g2f", 6.0}};
    std::set<std::uint64_t> seeds;
    const CandidateSampler sampler = [&](std::size_t index, std::uint64_t seed) {
        seeds.insert(seed);
        return samples.at(index);
    };
    std::size_t calls = 0;
    const MoveReevaluator reevaluator = [&](const std::string& move) {
        ++calls;
        return move == "2g2f" ? 0.9 : 0.1;
    };
    const DeliberationResult result = deliberate({4, 42, 0.25}, sampler, reevaluator);

    EXPECT(seeds.size() == 4);
    EXPECT(calls == 2);
    EXPECT(result.total == 4);
    EXPECT(result.agreement == 0.75);
    EXPECT(std::fabs(result.vote_dispersion - 0.375) < 1e-12);
    EXPECT(std::fabs(result.value_variance - 3.5) < 1e-12);
    EXPECT(result.candidates.size() == 2);
    if (result.candidates.size() == 2) {
        // 1票の手でも、再評価値が高ければ多数派より上になる。
        const DeliberatedCandidate& first = result.candidates[0];
        const DeliberatedCandidate& second = result.candidates[1];
        EXPECT(first.move == "2g2f" && first.votes == 1 && first.rare);
        EXPECT(first.vote_ratio == 0.25 && first.value_variance == 0.0 && first.reevaluated_value == 0.9);
        EXPECT(second.move == "7g7f" && !second.rare && second.value_mean == 2.0);
        EXPECT(std::fabs(second.value_variance - 2.0 / 3.0) < 1e-12);
    }
    EXPECT(search_seeds(result, 1) == std::vector<std::string>{"2g2f"});
    EXPECT((search_seeds(result, 9) == std::vector<std::string>{"2g2f", "7g7f"}));
    EXPECT(search_seeds(result, 0).empty());

    // 再評価値が同じなら、得票の多い順になる。
    const DeliberationResult tie = deliberate({4, 42, 0.0}, sampler, [](const std::string&) { return 0.0; });
    EXPECT(tie.candidates.front().move == "7g7f");
    EXPECT(!tie.candidates.back().rare);

    EXPECT(derive_sample_seed(1, 0) == derive_sample_seed(1, 0));
    EXPECT(derive_sample_seed(1, 0) != derive_sample_seed(2, 0));

    // 全員一致ならばらつきは0になる。
    const DeliberationResult same = deliberate(
        {3, 0, 0.5}, [](std::size_t, std::uint64_t) { return TrajectorySample{"7g7f", 0.5}; },
        [](const std::string&) { return 0.0; });
    EXPECT(same.agreement == 1.0 && same.vote_dispersion == 0.0 && same.value_variance == 0.0);
}

/*
{
  "責務": {
    "check_rejections": "接続口の欠落と不正な入力が拒否されることを検証する"
  }
}
*/
void check_rejections() {
    using Code = SelfConsistencyVoteErrorCode;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const CandidateSampler ok = [](std::size_t, std::uint64_t) { return TrajectorySample{"7g7f", 0.0}; };
    const MoveReevaluator zero = [](const std::string&) { return 0.0; };

    expect_error({1, 0, 0.0}, {}, zero, Code::MissingSampler, __LINE__);
    expect_error({1, 0, 0.0}, ok, {}, Code::MissingReevaluator, __LINE__);
    expect_error({0, 0, 0.0}, ok, zero, Code::InvalidSampleCount, __LINE__);
    expect_error({1, 0, -0.1}, ok, zero, Code::InvalidRareRatio, __LINE__);
    expect_error({1, 0, 1.1}, ok, zero, Code::InvalidRareRatio, __LINE__);
    expect_error({1, 0, nan}, ok, zero, Code::InvalidRareRatio, __LINE__);
    expect_error(
        {1, 0, 0.0}, [](std::size_t, std::uint64_t) { return TrajectorySample{"", 0.0}; }, zero, Code::EmptyMove,
        __LINE__);
    expect_error(
        {1, 0, 0.0}, [nan](std::size_t, std::uint64_t) { return TrajectorySample{"7g7f", nan}; }, zero,
        Code::NonFiniteValue, __LINE__);
    expect_error({1, 0, 0.0}, ok, [nan](const std::string&) { return nan; }, Code::NonFiniteValue, __LINE__);
    // 有限の値でも分散が桁あふれする場合は拒否する。
    expect_error(
        {2, 0, 0.0},
        [](std::size_t index, std::uint64_t) { return TrajectorySample{"7g7f", index == 0 ? 1e308 : -1e308}; }, zero,
        Code::NonFiniteValue, __LINE__);

    EXPECT(to_string(Code::InvalidSampleCount) == "InvalidSampleCount");
    EXPECT(to_string(Code::MissingSampler) == "MissingSampler");
    EXPECT(to_string(Code::MissingReevaluator) == "MissingReevaluator");
    EXPECT(to_string(Code::NonFiniteValue) == "NonFiniteValue");
    EXPECT(to_string(Code::InvalidRareRatio) == "InvalidRareRatio");
}

} // namespace

/*
{
  "責務": {
    "main": "検査群を実行し、結果を終了コードで返す"
  },
  "戻り値": {
    "exit_code": "成功なら0、失敗なら1"
  }
}
*/
int main() {
    check_deliberation();
    check_rejections();
    std::cout << (g_failures == 0 ? "PASS\n" : "FAILED\n");
    return g_failures == 0 ? 0 : 1;
}
