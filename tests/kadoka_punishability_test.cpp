#include "kadoka/punishability/punishability.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

/*
{
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "処理": ["失敗理由を例外で通知する"],
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": { "void": "条件が真なら何も返さない" }
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの実数が許容誤差内で一致するかを判定する" },
  "処理": ["差の絶対値を許容誤差と比較する"],
  "引数": { "a": "比較する値", "b": "比較する値", "tolerance": "許容誤差" },
  "戻り値": { "result": "許容誤差内なら真" }
}
*/
bool near(const double a, const double b, const double tolerance = 1e-12) {
    return std::abs(a - b) <= tolerance;
}

/*
{
  "責務": { "expect_invalid_degree": "度合い計算が不正入力を拒否することを検証する" },
  "処理": ["不正入力で呼び出し、invalid_argument が出ることを確認する"],
  "引数": { "move_value": "候補手の評価", "replies": "応手の評価一覧" },
  "戻り値": { "void": "拒否されれば何も返さない" },
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
}
*/
void expect_invalid_degree(const double move_value, const std::vector<double>& replies) {
    try {
        (void)kadoka::punishability::punishability_degree(move_value, replies);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid input should be rejected");
}

/*
{
  "責務": { "expect_invalid_target": "教師変換が不正な採用条件・入力を拒否することを検証する" },
  "処理": ["不正入力で呼び出し、invalid_argument が出ることを確認する"],
  "引数": {
    "action": "候補手の表記",
    "move_value": "候補手の評価",
    "replies": "応手の評価一覧",
    "config": "採用条件"
  },
  "戻り値": { "void": "拒否されれば何も返さない" },
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
}
*/
void expect_invalid_target(const std::string& action, const double move_value, const std::vector<double>& replies,
                           const kadoka::punishability::PunishabilityConfig& config) {
    try {
        (void)kadoka::punishability::to_punishability_target(action, move_value, replies, config);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid target input should be rejected");
}

/*
{
  "責務": { "main": "罰せる度合いの正規化・教師変換・入力検査をCTestで検証する" },
  "処理": [
    "差の正規化（差を幅2で割る）の既知の値を確認する",
    "報復できない場合（差が0以下）は度合い0になることを確認する",
    "差が値域を超える場合も1に切り詰められることを確認する",
    "閾値未満の手は教師にならず、閾値以上の手は重みを度合いとして教師になることを確認する",
    "非有限値・範囲外・応手が空の入力を拒否することを確認する"
  ],
  "戻り値": { "exit_code": "成功時は0" }
}
*/
int main() {
    try {
        using kadoka::punishability::punishability_degree;
        using kadoka::punishability::PunishabilityConfig;
        using kadoka::punishability::to_punishability_target;

        const double inf = std::numeric_limits<double>::infinity();
        const double nan = std::numeric_limits<double>::quiet_NaN();

        // 正規化の既知値: 手 0.5、最善応手 -0.5 なら差 1.0 を幅 2 で割り 0.5
        check(near(punishability_degree(0.5, std::vector<double>{-0.5}), 0.5), "degree golden value");
        // 応手が複数なら最小（相手に最も有利な応手）で比較する
        check(near(punishability_degree(0.6, std::vector<double>{0.2, -0.4, 0.5}), 0.5),
              "worst reply must be the minimum");
        // 相手が報復できない（最善応手が手より良い）なら度合い0
        check(near(punishability_degree(0.1, std::vector<double>{0.3}), 0.0), "no punishment gives 0");
        // 差が0の場合も度合い0
        check(near(punishability_degree(0.2, std::vector<double>{0.2}), 0.0), "zero gap gives 0");
        // 値域の両端では差が最大2になり、度合いは1
        check(near(punishability_degree(1.0, std::vector<double>{-1.0}), 1.0), "full range gives 1");
        // 度合いは常に0以上1以下
        check(punishability_degree(-1.0, std::vector<double>{1.0}) == 0.0, "lower clamp");

        // 閾値以上の手は教師になり、重みは度合いと同じ値になる
        const PunishabilityConfig config{0.5};
        const auto adopted = to_punishability_target("7g7f", 0.5, std::vector<double>{-0.5}, config);
        check(adopted.has_value(), "degree above threshold must be adopted");
        check(adopted->candidate_action == "7g7f", "action kept");
        check(near(adopted->degree, 0.5), "degree kept");
        check(near(adopted->weight, adopted->degree), "weight equals degree");
        check(adopted->source == "counterfactual", "source is counterfactual");

        // 閾値未満の手は教師にしない
        const auto rejected = to_punishability_target("2g2f", 0.2, std::vector<double>{-0.2}, config);
        check(!rejected.has_value(), "degree below threshold must be rejected");

        // 度合いが0の手は、閾値0でも教師にしない（重み0の教師を作らない）
        const auto zero = to_punishability_target("1g1f", 0.2, std::vector<double>{0.4}, PunishabilityConfig{0.0});
        check(!zero.has_value(), "zero degree must not become a target even with threshold 0");

        // 入力の検査: 非有限値・範囲外・応手が空を拒否する
        expect_invalid_degree(nan, std::vector<double>{0.0});
        expect_invalid_degree(inf, std::vector<double>{0.0});
        expect_invalid_degree(1.5, std::vector<double>{0.0});
        expect_invalid_degree(0.0, std::vector<double>{nan});
        expect_invalid_degree(0.0, std::vector<double>{-1.5});
        expect_invalid_degree(0.0, std::vector<double>{});

        // 採用条件と候補手の検査
        expect_invalid_target("", 0.5, std::vector<double>{-0.5}, config);
        expect_invalid_target("7g7f", 0.5, std::vector<double>{-0.5}, PunishabilityConfig{nan});
        expect_invalid_target("7g7f", 0.5, std::vector<double>{-0.5}, PunishabilityConfig{-0.1});
        expect_invalid_target("7g7f", 0.5, std::vector<double>{-0.5}, PunishabilityConfig{1.1});
    } catch (const std::exception& error) {
        std::cerr << "kadoka_punishability_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_punishability_test passed\n";
    return 0;
}
