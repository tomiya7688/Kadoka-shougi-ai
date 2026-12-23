#include "kadoka/algorithm_discovery/discovery.hpp"

#include <cmath>
#include <cstddef>
#include <exception>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::algorithm_discovery::CandidateEvaluator;
using kadoka::algorithm_discovery::enumerate_candidates;
using kadoka::algorithm_discovery::HeldoutScore;
using kadoka::algorithm_discovery::JudgedCandidate;
using kadoka::algorithm_discovery::judge_candidate;
using kadoka::algorithm_discovery::mean_score;
using kadoka::algorithm_discovery::PromotionPolicy;
using kadoka::algorithm_discovery::RuleCandidate;
using kadoka::algorithm_discovery::RuleFamily;
using kadoka::algorithm_discovery::RuleParameter;
using kadoka::algorithm_discovery::RuleSearchSpace;
using kadoka::algorithm_discovery::SearchAxis;
using kadoka::algorithm_discovery::select_promoted;
using kadoka::algorithm_discovery::render_manifest;
using kadoka::algorithm_discovery::run_discovery;
using kadoka::algorithm_discovery::validate_candidate;
using kadoka::algorithm_discovery::validate_space;

/* {
  "責務": "require: 条件が偽なら回帰条件の失敗として報告する",
  "処理": ["1: 条件が偽なら runtime_error を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "expect_invalid: 処理が invalid_argument で拒否されることを確認する",
  "処理": ["1: 処理を実行する", "2: invalid_argument が送出されることを確認する"],
  "引数": {"action": "検査する処理", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
template <typename Action>
void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "expect_length_error: 処理が length_error で拒否されることを確認する",
  "処理": ["1: 処理を実行する", "2: length_error が送出されることを確認する"],
  "引数": {"action": "検査する処理", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
template <typename Action>
void expect_length_error(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::length_error&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "make_space: 2軸（2値と3値）の探索空間を作る",
  "処理": ["1: 規則の種類を regret 更新にする", "2: 軸 alpha と beta を置く"],
  "引数": {},
  "戻り値": "探索空間",
  "エラー": "なし"
} */
RuleSearchSpace make_space() {
    RuleSearchSpace space;
    space.id_prefix = "regret";
    space.family = RuleFamily::RegretUpdate;
    space.axes = {SearchAxis{"alpha", {0.2, 0.8}}, SearchAxis{"beta", {1.0, 2.0, 3.0}}};
    return space;
}

/* {
  "責務": "ConstantEvaluator: 候補のalphaの値をそのまま全対局の得点にする試験用の評価器",
  "処理": ["1: 候補のalphaを読む", "2: 3局ぶんの得点として返す"],
  "引数": {},
  "戻り値": "held-out 評価",
  "補足": "学習や対局は行わない試験用の実装"
} */
class ConstantEvaluator final : public CandidateEvaluator {
  public:
    HeldoutScore evaluate_heldout(const RuleCandidate& candidate) const override {
        double alpha = -1.0;
        for (const RuleParameter& parameter : candidate.parameters)
            if (parameter.name == "alpha")
                alpha = parameter.value;
        return HeldoutScore{candidate.id, {alpha, alpha, alpha}};
    }
};

/* {
  "責務": "MismatchedEvaluator: rule_id を候補と違えて返す試験用の評価器",
  "処理": ["1: 固定の別の識別子を返す"],
  "引数": {},
  "戻り値": "held-out 評価",
  "補足": "評価器の取り違えを検出できるかを試すための実装"
} */
class MismatchedEvaluator final : public CandidateEvaluator {
  public:
    HeldoutScore evaluate_heldout(const RuleCandidate&) const override {
        return HeldoutScore{"other", {0.5}};
    }
};

/* {
  "責務": "test_enumeration: 混合基数の順番・総数・打ち切りを検証する",
  "処理": ["1: 2x3 の格子の総数が6であることを確認する", "2: 先頭の軸が遅く変わることを確認する", "3: 上限で打ち切ると truncated になることを確認する", "4: 上限0では候補を作らないことを確認する"],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_enumeration() {
    const auto full = enumerate_candidates(make_space(), 100);
    require(full.total == 6, "格子の総数が6ではありません");
    require(!full.truncated, "上限内なのに打ち切られました");
    require(full.candidates.size() == 6, "候補数が総数と一致しません");
    require(full.candidates[0].id == "regret-000000", "先頭の識別子が違います");
    // 最後の軸(beta)が最も速く変わるので、3件目までは alpha=0.2 のまま。
    require(full.candidates[1].parameters[1].value == 2.0, "最後の軸が最も速く変わっていません");
    require(full.candidates[2].parameters[0].value == 0.2, "先頭の軸が遅く変わっていません");
    require(full.candidates[3].parameters[0].value == 0.8, "4件目で先頭の軸が変わっていません");
    require(full.candidates[3].parameters[1].value == 1.0, "4件目で最後の軸が初期化されていません");
    require(full.candidates[5].id == "regret-000005", "末尾の識別子が違います");

    const auto cut = enumerate_candidates(make_space(), 4);
    require(cut.truncated, "上限で打ち切られていません");
    require(cut.total == 6, "打ち切り時も総数は格子全体にする必要があります");
    require(cut.candidates.size() == 4, "打ち切り後の件数が上限と一致しません");

    const auto none = enumerate_candidates(make_space(), 0);
    require(none.candidates.empty() && none.truncated, "上限0で候補が作られています");
}

/* {
  "責務": "test_space_rejections: 不正な探索空間と候補を拒否することを検証する",
  "処理": ["1: 軸の無い空間・空の値・重複する軸名・非有限値・空の接頭辞を拒否する", "2: 候補の空の識別子・重複したパラメータ名・非有限値を拒否する", "3: 総数が size_t を超える空間を length_error で拒否する"],
  "引数": {},
  "戻り値": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
void test_space_rejections() {
    RuleSearchSpace no_axes = make_space();
    no_axes.axes.clear();
    expect_invalid([&] { validate_space(no_axes); }, "軸の無い空間を拒否していません");

    RuleSearchSpace empty_choices = make_space();
    empty_choices.axes[0].choices.clear();
    expect_invalid([&] { enumerate_candidates(empty_choices, 1); }, "空の値の軸を拒否していません");

    RuleSearchSpace duplicate = make_space();
    duplicate.axes[1].name = "alpha";
    expect_invalid([&] { validate_space(duplicate); }, "重複する軸名を拒否していません");

    RuleSearchSpace nan_choice = make_space();
    nan_choice.axes[0].choices[0] = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { validate_space(nan_choice); }, "非有限の値を拒否していません");

    RuleSearchSpace no_prefix = make_space();
    no_prefix.id_prefix.clear();
    expect_invalid([&] { validate_space(no_prefix); }, "空の接頭辞を拒否していません");

    RuleCandidate no_id;
    no_id.parameters = {RuleParameter{"alpha", 0.5}};
    expect_invalid([&] { validate_candidate(no_id); }, "空の識別子を拒否していません");

    RuleCandidate duplicate_name;
    duplicate_name.id = "c";
    duplicate_name.parameters = {RuleParameter{"alpha", 0.5}, RuleParameter{"alpha", 0.6}};
    expect_invalid([&] { validate_candidate(duplicate_name); }, "重複するパラメータ名を拒否していません");

    RuleCandidate infinite_value;
    infinite_value.id = "c";
    infinite_value.parameters = {RuleParameter{"alpha", std::numeric_limits<double>::infinity()}};
    expect_invalid([&] { validate_candidate(infinite_value); }, "非有限のパラメータを拒否していません");

    // 4軸 x 65536 値 = 2^64 は size_t を超えるので、列挙前に拒否する。
    RuleSearchSpace huge;
    huge.id_prefix = "huge";
    for (int index = 0; index < 4; ++index) {
        std::vector<double> choices(65536, 0.5);
        huge.axes.push_back(SearchAxis{"axis" + std::to_string(index), choices});
    }
    expect_length_error([&] { enumerate_candidates(huge, 1); }, "size_t を超える総数を拒否していません");
}

/* {
  "責務": "test_judgement: 平均・採用条件（最少対局数・差の下限）・不正な規則を検証する",
  "処理": ["1: 平均が得点の算術平均になることを確認する", "2: 対局数不足と差不足は採用しないことを確認する", "3: 差がちょうど下限の候補は採用することを確認する", "4: held-out 集合の識別子が空の規則を拒否する"],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_judgement() {
    const HeldoutScore half{"c", {1.0, 0.5, 0.0}};
    require(mean_score(half) == 0.5, "平均が算術平均と一致しません");

    expect_invalid([&] { mean_score(HeldoutScore{"c", {}}); }, "対局の無い評価を拒否していません");
    expect_invalid([&] { mean_score(HeldoutScore{"c", {1.5}}); }, "範囲外の得点を拒否していません");

    const PromotionPolicy policy{"heldout-a", 3, 0.1};
    const JudgedCandidate few_games = judge_candidate(HeldoutScore{"c", {0.9, 0.9}}, 0.5, policy);
    require(!few_games.promoted, "最少対局数に届かない候補を採用しました");

    const JudgedCandidate small_margin = judge_candidate(HeldoutScore{"c", {0.55, 0.55, 0.55}}, 0.5, policy);
    require(!small_margin.promoted, "差の下限に届かない候補を採用しました");

    // 基準0.5に対して候補0.75は差がちょうど0.25。下限0.25と等しいので採用する。
    const PromotionPolicy exact{"heldout-a", 3, 0.25};
    const JudgedCandidate on_border = judge_candidate(HeldoutScore{"c", {0.75, 0.75, 0.75}}, 0.5, exact);
    require(on_border.promoted, "差が下限と等しい候補を採用していません");
    require(on_border.games == 3, "対局数が正しく記録されていません");

    expect_invalid([&] { judge_candidate(HeldoutScore{"c", {0.5}}, 0.5, PromotionPolicy{"", 1, 0.0}); },
                   "held-out 集合の識別子が空の規則を拒否していません");
}

/* {
  "責務": "test_selection: 採用候補の選択（採用なし・差の最大・同点の先頭）を検証する",
  "処理": ["1: 採用が無ければ nullopt を返すことを確認する", "2: 採用の中で差が最大の位置を選ぶことを確認する", "3: 同じ差なら先頭を選ぶことを確認する"],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_selection() {
    const std::vector<JudgedCandidate> none{{"a", 3, 0.4, -0.1, false}};
    require(!select_promoted(none).has_value(), "採用が無いのに選ばれました");

    const std::vector<JudgedCandidate> best{
        {"a", 3, 0.7, 0.2, true}, {"b", 3, 0.9, 0.4, false}, {"c", 3, 0.8, 0.3, true}};
    require(select_promoted(best) == std::optional<std::size_t>(2), "差が最大の採用候補を選んでいません");

    const std::vector<JudgedCandidate> tie{{"a", 3, 0.7, 0.2, true}, {"b", 3, 0.7, 0.2, true}};
    require(select_promoted(tie) == std::optional<std::size_t>(0), "同点で先頭を選んでいません");
}

/* {
  "責務": "test_discovery_loop: 列挙・評価・判定・選択を一連で行い、評価器の取り違えを拒否することを検証する",
  "処理": ["1: 基準0.5に対し、alpha=0.8 だけが採用されることを確認する", "2: 採用候補の位置と総数・打ち切りを確認する", "3: rule_id の取り違えを拒否することを確認する"],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_discovery_loop() {
    const HeldoutScore baseline{"baseline", {0.5, 0.5, 0.5}};
    const PromotionPolicy policy{"heldout-a", 3, 0.1};
    const ConstantEvaluator evaluator;

    const auto report = run_discovery(make_space(), 100, baseline, policy, evaluator);
    require(report.total == 6 && !report.truncated, "列挙の総数や打ち切りが違います");
    require(report.judged.size() == 6, "判定件数が候補数と一致しません");
    require(report.best_index.has_value(), "採用候補が選ばれていません");
    const JudgedCandidate& chosen = report.judged[*report.best_index];
    require(chosen.promoted && chosen.margin > 0.25, "採用候補の差が期待と違います");
    // alpha=0.8 の候補は beta の値に関係なく同じ得点なので、最初に出る 0.8 の候補（4件目）が選ばれる。
    require(*report.best_index == 3, "同点の採用候補で先頭を選んでいません");

    const auto cut = run_discovery(make_space(), 2, baseline, policy, evaluator);
    require(cut.truncated && cut.judged.size() == 2 && cut.total == 6, "上限での打ち切り結果が違います");
    require(!cut.best_index.has_value(), "alpha=0.2 だけでは採用されないはずです");

    expect_invalid([&] { run_discovery(make_space(), 2, baseline, policy, MismatchedEvaluator{}); },
                   "rule_id の取り違えを拒否していません");
}

/* {
  "責務": "test_manifest: manifest の内容と文字列の escape を検証する",
  "処理": ["1: 種類・パラメータ・採用結果が含まれることを確認する", "2: 引用符を含む識別子が escape されることを確認する", "3: 識別子が一致しない入力を拒否する"],
  "引数": {},
  "戻り値": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_manifest() {
    RuleCandidate candidate;
    candidate.id = "quote\"id";
    candidate.family = RuleFamily::TimeAllocation;
    candidate.parameters = {RuleParameter{"ratio", 0.5}};
    const JudgedCandidate judged{"quote\"id", 3, 0.75, 0.25, true};

    const std::string text = render_manifest(candidate, judged, "heldout-a");
    require(text.find("\"family\":\"time_allocation\"") != std::string::npos, "種類が manifest にありません");
    require(text.find("\"ratio\":0.5") != std::string::npos, "パラメータが manifest にありません");
    require(text.find("\"promoted\":true") != std::string::npos, "採用結果が manifest にありません");
    require(text.find("\"rule_id\":\"quote\\\"id\"") != std::string::npos, "引用符が escape されていません");

    expect_invalid([&] { render_manifest(candidate, JudgedCandidate{"other", 3, 0.5, 0.0, false}, "heldout-a"); },
                   "識別子の違う判定を拒否していません");
}

} // namespace

int main() {
    try {
        test_enumeration();
        test_space_rejections();
        test_judgement();
        test_selection();
        test_discovery_loop();
        test_manifest();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_algorithm_discovery_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_algorithm_discovery_test passed\n";
    return 0;
}
