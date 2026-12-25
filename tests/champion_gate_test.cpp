#include "kadoka/best/champion_gate.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using kadoka::best::ArtifactReference;
using kadoka::best::ChampionGateHistory;
using kadoka::best::CriterionKind;
using kadoka::best::EvaluationSummary;
using kadoka::best::GateDecision;
using kadoka::best::GateDecisionKind;
using kadoka::best::GateInput;
using kadoka::best::GateIssueCode;
using kadoka::best::MatchOutcome;
using kadoka::best::MetricDirection;
using kadoka::best::PromotionRule;
using kadoka::best::SafetyMetricRule;
using kadoka::league::GameResult;

// 実行したチェック数と失敗数です。終了コードの判定に使います。
int g_checks = 0;
int g_failures = 0;

/*
{
  "責務": {
    "check": "1つの検証条件を記録し、不成立なら失敗として報告する"
  },
  "引数": {
    "condition": "成立を期待する条件",
    "label": "失敗時に表示する検証名"
  },
  "副作用": [
    "g_checks・g_failuresを更新し、失敗時は標準エラーへ出力する"
  ]
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << label << "\n";
    }
}

/*
{
  "責務": {
    "expect_throw": "関数が指定した例外型を送出することを検証する"
  },
  "引数": {
    "fn": "呼び出す関数",
    "label": "検証名"
  },
  "副作用": [
    "g_checks・g_failuresを更新する"
  ],
  "処理": [
    "1: 関数を呼ぶ",
    "2: 例外型が一致すれば成功、送出されなければ失敗として記録する"
  ]
}
*/
template <typename E, typename F> void expect_throw(F&& fn, const char* label) {
    bool thrown = false;
    try {
        fn();
    } catch (const E&) {
        thrown = true;
    } catch (...) {
        thrown = false;
    }
    check(thrown, label);
}

/*
{
  "責務": {
    "make_summary": "テスト用の評価結果を組み立てる"
  },
  "引数": {
    "id": "モデルID",
    "games・wins・losses・draws": "対局内訳",
    "rating": "rating",
    "metrics": "安全指標"
  },
  "戻り値": [
    "評価結果"
  ]
}
*/
EvaluationSummary make_summary(const std::string& id, std::uint64_t games, std::uint64_t wins, std::uint64_t losses,
                               std::uint64_t draws, double rating, std::map<std::string, double> metrics = {}) {
    EvaluationSummary summary;
    summary.model = ArtifactReference{id, "1.0.0"};
    summary.games = games;
    summary.wins = wins;
    summary.losses = losses;
    summary.draws = draws;
    summary.rating = rating;
    summary.metrics = std::move(metrics);
    return summary;
}

/*
{
  "責務": {
    "make_base_input": "昇格するのが標準となるテスト用の入力を組み立てる"
  },
  "戻り値": [
    "公式の得点率0.5・候補の得点率0.625、rating差30の入力"
  ],
  "処理": [
    "1: 公式と候補の評価を作る",
    "2: 対局数・得点率・rating差の閾値を設定する"
  ]
}
*/
GateInput make_base_input() {
    GateInput input;
    input.champion = make_summary("kadoka.shogi.champion", 100, 40, 40, 20, 1500.0);
    input.candidate = make_summary("kadoka.shogi.candidate", 100, 55, 30, 15, 1530.0);
    input.thresholds.min_games_champion = 50;
    input.thresholds.min_games_candidate = 50;
    input.thresholds.min_score_rate = 0.55;
    input.thresholds.min_rating_margin = 10.0;
    return input;
}

/*
{
  "責務": {
    "find_criterion": "判定項目を名前で探す"
  },
  "引数": {
    "decision": "探索対象の決定",
    "name": "判定項目名"
  },
  "戻り値": [
    "見つかった判定項目、無ければnullptr"
  ]
}
*/
const kadoka::best::CriterionResult* find_criterion(const GateDecision& decision, const std::string& name) {
    for (const auto& criterion : decision.criteria) {
        if (criterion.name == name)
            return &criterion;
    }
    return nullptr;
}

/*
{
  "責務": {
    "decide": "入力を評価して決定を取り出す（入力が不正なら例外にする）"
  },
  "引数": {
    "input": "評価する入力"
  },
  "戻り値": [
    "決定"
  ],
  "エラー": {
    "std": ":logic_error: 入力検証に失敗した場合"
  }
}
*/
GateDecision decide(const GateInput& input) {
    auto evaluation = kadoka::best::evaluate_champion_gate(input);
    if (!evaluation.decision)
        throw std::logic_error("テスト入力が検証で拒否されました");
    return *evaluation.decision;
}

/*
{
  "責務": {
    "test_scoring_and_tally": "得点率と対局結果の集計を検証する"
  },
  "副作用": [
    "g_checks・g_failuresを更新する"
  ]
}
*/
void test_scoring_and_tally() {
    check(kadoka::best::score_rate(make_summary("a", 10, 6, 2, 2, 1500.0)) == 0.7,
          "得点率は勝ち+引き分けの半分を対局数で割る");
    check(kadoka::best::score_rate(make_summary("a", 0, 0, 0, 0, 1500.0)) == 0.0, "対局数0の得点率は0");

    // 先手・後手の視点変換を含む集計
    const std::vector<MatchOutcome> outcomes = {
        {true, GameResult::black_win},
        {false, GameResult::black_win},
        {true, GameResult::draw},
        {false, GameResult::white_win},
    };
    const auto tallied = kadoka::best::tally_match_results(ArtifactReference{"m", "1"}, outcomes, 1510.0, {{"x", 0.1}});
    check(tallied.games == 4 && tallied.wins == 2 && tallied.losses == 1 && tallied.draws == 1,
          "先後の視点を変換して勝敗・引き分けを数える");
    check(tallied.rating == 1510.0 && tallied.metrics.at("x") == 0.1, "集計はratingと安全指標を保持する");
}

/*
{
  "責務": {
    "test_input_validation": "入力検証が非有限値・不整合・識別子の不正を構造化して拒否することを検証する"
  },
  "副作用": [
    "g_checks・g_failuresを更新する"
  ]
}
*/
void test_input_validation() {
    check(kadoka::best::validate_gate_input(make_base_input()).empty(), "正常な入力は問題なし");

    auto nan_input = make_base_input();
    nan_input.candidate.rating = std::numeric_limits<double>::quiet_NaN();
    auto nan_issues = kadoka::best::validate_gate_input(nan_input);
    check(nan_issues.size() == 1 && nan_issues[0].code == GateIssueCode::non_finite_value,
          "NaNのratingは非有限値として拒否");

    auto inf_input = make_base_input();
    inf_input.thresholds.min_rating_margin = std::numeric_limits<double>::infinity();
    check(!kadoka::best::validate_gate_input(inf_input).empty(), "無限大の閾値は拒否");

    auto count_input = make_base_input();
    count_input.candidate.draws = 16;
    auto count_issues = kadoka::best::validate_gate_input(count_input);
    check(count_issues.size() == 1 && count_issues[0].code == GateIssueCode::inconsistent_counts,
          "勝敗・引き分けの合計が対局数と違えば拒否");

    auto same_input = make_base_input();
    same_input.candidate.model.id = same_input.champion.model.id;
    check(kadoka::best::validate_gate_input(same_input)[0].code == GateIssueCode::same_model, "同一モデルの比較は拒否");

    auto range_input = make_base_input();
    range_input.thresholds.min_score_rate = 1.5;
    check(kadoka::best::validate_gate_input(range_input)[0].code == GateIssueCode::out_of_range,
          "得点率の下限は0から1");

    auto regression_input = make_base_input();
    regression_input.thresholds.safety_rules.push_back({"illegal", MetricDirection::lower_is_better, -0.1});
    check(kadoka::best::validate_gate_input(regression_input)[0].code == GateIssueCode::out_of_range,
          "悪化幅の許容は負にできない");

    auto dup_input = make_base_input();
    dup_input.thresholds.safety_rules.push_back({"illegal", MetricDirection::lower_is_better, 0.1});
    dup_input.thresholds.safety_rules.push_back({"illegal", MetricDirection::higher_is_better, 0.2});
    check(kadoka::best::validate_gate_input(dup_input)[0].code == GateIssueCode::duplicate_metric,
          "同じ安全指標の規則の重複は拒否");

    auto empty_input = make_base_input();
    empty_input.candidate.model.id = "";
    check(kadoka::best::validate_gate_input(empty_input)[0].code == GateIssueCode::empty_identifier,
          "空のモデルIDは拒否");

    auto control_input = make_base_input();
    control_input.candidate.model.id = std::string("bad\x01id");
    check(kadoka::best::validate_gate_input(control_input)[0].code == GateIssueCode::invalid_identifier,
          "制御文字を含むIDは拒否");

    auto utf8_input = make_base_input();
    utf8_input.candidate.model.id = std::string("bad\xC3");
    check(kadoka::best::validate_gate_input(utf8_input)[0].code == GateIssueCode::invalid_identifier,
          "不正なUTF-8のIDは拒否");

    // 対局数の下限0は対局0の候補を昇格しうるため拒否する
    auto zero_candidate = make_base_input();
    zero_candidate.thresholds.min_games_candidate = 0;
    auto zero_issues = kadoka::best::validate_gate_input(zero_candidate);
    check(zero_issues.size() == 1 && zero_issues[0].code == GateIssueCode::out_of_range &&
              zero_issues[0].field == "thresholds.min_games_candidate",
          "候補の対局数の下限0は構造化された問題として拒否");
    auto zero_champion = make_base_input();
    zero_champion.thresholds.min_games_champion = 0;
    auto zero_champion_issues = kadoka::best::validate_gate_input(zero_champion);
    check(zero_champion_issues.size() == 1 && zero_champion_issues[0].field == "thresholds.min_games_champion",
          "公式の対局数の下限0は構造化された問題として拒否");

    auto empty_candidate = make_base_input();
    empty_candidate.candidate = make_summary("kadoka.shogi.candidate", 0, 0, 0, 0, 1530.0);
    empty_candidate.thresholds.min_games_candidate = 0;
    check(!kadoka::best::evaluate_champion_gate(empty_candidate).decision,
          "対局0の候補は下限0の入力でも昇格判定に進まない");

    /* { "既定の閾値": "検証を通り、標準的な候補を昇格判定へ進める。公式 Runner の既定設定が常に拒否されないことを確認する" } */
    GateInput with_defaults = make_base_input();
    with_defaults.thresholds = kadoka::best::GateThresholds{};
    check(kadoka::best::validate_gate_input(with_defaults).empty(), "既定の閾値は検証を通る");
    const auto default_evaluation = kadoka::best::evaluate_champion_gate(with_defaults);
    check(default_evaluation.decision &&
              default_evaluation.decision->decision == kadoka::best::GateDecisionKind::promote,
          "既定の閾値で標準的な候補は昇格する");

    // 検証に失敗した入力では決定を返さない
    auto evaluation = kadoka::best::evaluate_champion_gate(nan_input);
    check(!evaluation.decision && !evaluation.issues.empty(), "不正な入力では決定を作らず問題を返す");
}

/*
{
  "責務": {
    "criterion_passed": "決定の判定項目を名前で引き、合格かどうかを返す（項目が無ければ不合格）"
  },
  "引数": {
    "decision": "探索対象の決定",
    "name": "判定項目名"
  },
  "戻り値": [
    "項目が存在し合格なら真"
  ]
}
*/
bool criterion_passed(const GateDecision& decision, const std::string& name) {
    const auto* item = find_criterion(decision, name);
    return item != nullptr && item->passed;
}

/*
{
  "責務": {
    "test_boundary_conditions": "各判定の等号はちょうどの値で合格し、わずかに下回ると不合格になることを検証する"
  },
  "副作用": [
    "g_checks・g_failuresを更新する"
  ]
}
*/
void test_boundary_conditions() {
    // 対局数: 下限ちょうどは充足し、1局少ないと不足になる
    auto candidate_at_min = make_base_input();
    candidate_at_min.candidate = make_summary("kadoka.shogi.candidate", 50, 30, 15, 5, 1530.0);
    check(criterion_passed(decide(candidate_at_min), "candidate_min_games"), "候補の対局数が下限ちょうどなら合格");

    auto candidate_one_short = make_base_input();
    candidate_one_short.candidate = make_summary("kadoka.shogi.candidate", 49, 30, 14, 5, 1530.0);
    check(!criterion_passed(decide(candidate_one_short), "candidate_min_games"),
          "候補の対局数が下限より1局少なければ不合格");

    auto champion_at_min = make_base_input();
    champion_at_min.champion = make_summary("kadoka.shogi.champion", 50, 20, 20, 10, 1500.0);
    check(criterion_passed(decide(champion_at_min), "champion_min_games"), "公式の対局数が下限ちょうどなら合格");

    auto champion_one_short = make_base_input();
    champion_one_short.champion = make_summary("kadoka.shogi.champion", 49, 20, 20, 9, 1500.0);
    check(!criterion_passed(decide(champion_one_short), "champion_min_games"),
          "公式の対局数が下限より1局少なければ不合格");

    // 得点率: 下限ちょうど（55勝45敗、得点率0.55）は合格し、わずかに上の下限では不合格
    auto score_exact = make_base_input();
    score_exact.candidate = make_summary("kadoka.shogi.candidate", 100, 55, 45, 0, 1530.0);
    score_exact.thresholds.min_score_rate = 0.55;
    check(criterion_passed(decide(score_exact), "score_rate"), "得点率が下限ちょうどなら合格");

    auto score_just_below = score_exact;
    score_just_below.thresholds.min_score_rate = std::nextafter(0.55, 1.0);
    check(!criterion_passed(decide(score_just_below), "score_rate"), "得点率が下限をわずかに下回ると不合格");

    auto score_one_win_short = make_base_input();
    score_one_win_short.candidate = make_summary("kadoka.shogi.candidate", 100, 54, 46, 0, 1530.0);
    score_one_win_short.thresholds.min_score_rate = 0.55;
    check(!criterion_passed(decide(score_one_win_short), "score_rate"), "1勝少ない得点率0.54は下限0.55で不合格");

    // rating差: 下限ちょうど（差10）は合格し、わずかに下回ると不合格
    auto rating_exact = make_base_input();
    rating_exact.candidate = make_summary("kadoka.shogi.candidate", 100, 55, 30, 15, 1510.0);
    rating_exact.thresholds.min_rating_margin = 10.0;
    check(criterion_passed(decide(rating_exact), "rating_margin"), "rating差が下限ちょうどなら合格");

    auto rating_just_below = rating_exact;
    rating_just_below.candidate.rating = 1509.9;
    check(!criterion_passed(decide(rating_just_below), "rating_margin"), "rating差が下限をわずかに下回ると不合格");

    // 安全指標: 悪化幅がちょうど許容値なら合格し、わずかに超えると不合格
    auto safety_exact = make_base_input();
    safety_exact.champion = make_summary("kadoka.shogi.champion", 100, 40, 40, 20, 1500.0, {{"loss", 0.25}});
    safety_exact.candidate = make_summary("kadoka.shogi.candidate", 100, 55, 30, 15, 1530.0, {{"loss", 0.5}});
    safety_exact.thresholds.safety_rules.push_back({"loss", MetricDirection::lower_is_better, 0.25});
    check(criterion_passed(decide(safety_exact), "safety:loss"), "悪化幅が許容値ちょうどなら合格");

    auto safety_just_over = safety_exact;
    safety_just_over.thresholds.safety_rules[0].max_regression = std::nextafter(0.25, 0.0);
    check(!criterion_passed(decide(safety_just_over), "safety:loss"), "悪化幅が許容値をわずかに超えると不合格");
}

/*
{
  "責務": {
    "test_history_append_validation": "履歴への追記が改ざんされた決定と不正な入力を拒否することを検証する"
  },
  "副作用": [
    "g_checks・g_failuresを更新する"
  ]
}
*/
void test_history_append_validation() {
    ChampionGateHistory history;

    // decisionだけ書き換えた決定は入力からの再計算と一致しないので拒否する
    auto tampered = decide(make_base_input());
    tampered.decision = GateDecisionKind::keep_champion;
    expect_throw<std::invalid_argument>([&] { history.append(tampered); }, "再計算と一致しない決定の追記は拒否する");
    check(history.entries().empty(), "拒否した決定は履歴に残さない");

    // 入力が不正な決定（対局数の下限0）も拒否する
    auto invalid = decide(make_base_input());
    invalid.thresholds.min_games_candidate = 0;
    expect_throw<std::invalid_argument>([&] { history.append(invalid); }, "入力が不正な決定の追記は拒否する");
    check(history.entries().empty(), "入力が不正な決定も履歴に残さない");

    check(history.append(decide(make_base_input())) == 1, "正しい決定は追記できる");
}

/*
{
  "責務": {
    "test_promotion_rules": "対局数・得点率・rating差・方針による昇格判定を検証する"
  },
  "副作用": [
    "g_checks・g_failuresを更新する"
  ]
}
*/
void test_promotion_rules() {
    const auto promoted = decide(make_base_input());
    check(promoted.decision == GateDecisionKind::promote, "両条件を満たせば昇格");
    check(promoted.primary_passed && promoted.safety_passed && promoted.games_sufficient, "昇格時は各フラグが真");
    check(promoted.criteria.size() == 4, "判定項目は対局数2・得点率・rating差の4件");

    const auto* score = find_criterion(promoted, "score_rate");
    check(score != nullptr && score->measured.has_value() && *score->measured == 0.625 && score->threshold == 0.55,
          "得点率の実測値と閾値を理由に残す");

    auto candidate_short = make_base_input();
    candidate_short.candidate.games = 40;
    candidate_short.candidate.wins = 22;
    candidate_short.candidate.losses = 12;
    candidate_short.candidate.draws = 6;
    check(decide(candidate_short).decision == GateDecisionKind::needs_more_games, "候補の対局数不足は追加対局");

    auto champion_short = make_base_input();
    champion_short.champion.games = 10;
    champion_short.champion.wins = 4;
    champion_short.champion.losses = 4;
    champion_short.champion.draws = 2;
    check(decide(champion_short).decision == GateDecisionKind::needs_more_games, "公式の対局数不足も追加対局");

    auto weak = make_base_input();
    weak.candidate.wins = 45;
    weak.candidate.losses = 45;
    weak.candidate.draws = 10;
    const auto weak_decision = decide(weak);
    check(weak_decision.decision == GateDecisionKind::keep_champion, "得点率が下限未満なら据え置き");

    auto low_rating = make_base_input();
    low_rating.candidate.rating = 1505.0;
    check(decide(low_rating).decision == GateDecisionKind::keep_champion,
          "rating差が足りなければ据え置き（既定はand条件）");

    // 方針を変えると同じ入力でも結果が変わる
    auto or_policy = weak;
    or_policy.policy.rule = PromotionRule::score_rate_or_rating_margin;
    check(decide(or_policy).decision == GateDecisionKind::promote, "or条件では得点率の不足をrating差で補える");

    auto rating_only = weak;
    rating_only.policy.rule = PromotionRule::rating_margin;
    check(decide(rating_only).decision == GateDecisionKind::promote, "rating差のみの方針では得点率を見ない");

    auto score_only = low_rating;
    score_only.policy.rule = PromotionRule::score_rate;
    check(decide(score_only).decision == GateDecisionKind::promote, "得点率のみの方針ではrating差を見ない");

    // 対局数不足は他の条件より優先される
    auto short_and_weak = weak;
    short_and_weak.candidate.games = 20;
    short_and_weak.candidate.wins = 5;
    short_and_weak.candidate.losses = 10;
    short_and_weak.candidate.draws = 5;
    check(decide(short_and_weak).decision == GateDecisionKind::needs_more_games,
          "対局数不足は据え置きより優先して追加対局");

    // 同じ入力は何度評価しても同じ結果になる
    const auto first = kadoka::best::serialize_champion_gate_decision(decide(weak));
    const auto second = kadoka::best::serialize_champion_gate_decision(decide(weak));
    check(first == second, "同じ入力は同じ決定文書になる");
}

/*
{
  "責務": {
    "test_safety_metrics": "安全指標の悪化幅・欠落時の扱いを検証する"
  },
  "副作用": [
    "g_checks・g_failuresを更新する"
  ]
}
*/
void test_safety_metrics() {
    auto base = make_base_input();
    base.champion.metrics["illegal_move_rate"] = 0.01;
    base.candidate.metrics["illegal_move_rate"] = 0.015;
    base.thresholds.safety_rules.push_back({"illegal_move_rate", MetricDirection::lower_is_better, 0.01});
    const auto ok = decide(base);
    check(ok.decision == GateDecisionKind::promote && ok.safety_passed, "悪化が許容内なら安全指標は合格");
    const auto* ok_item = find_criterion(ok, "safety:illegal_move_rate");
    check(ok_item != nullptr && ok_item->measured.has_value() && std::fabs(*ok_item->measured - 0.005) < 1e-12,
          "下がるべき指標の悪化幅は候補から公式を引いた値");

    auto worse = base;
    worse.candidate.metrics["illegal_move_rate"] = 0.03;
    const auto worse_decision = decide(worse);
    check(worse_decision.decision == GateDecisionKind::keep_champion && !worse_decision.safety_passed,
          "悪化が許容を超えると据え置き");

    // 高いほど良い指標は、低下を悪化として扱う
    auto higher = make_base_input();
    higher.champion.metrics["win_stability"] = 0.9;
    higher.candidate.metrics["win_stability"] = 0.88;
    higher.thresholds.safety_rules.push_back({"win_stability", MetricDirection::higher_is_better, 0.05});
    check(decide(higher).safety_passed, "高いほど良い指標の小さな低下は許容内");

    auto missing = make_base_input();
    missing.thresholds.safety_rules.push_back({"unknown_metric", MetricDirection::lower_is_better, 0.1});
    const auto missing_decision = decide(missing);
    const auto* missing_item = find_criterion(missing_decision, "safety:unknown_metric");
    check(missing_decision.decision == GateDecisionKind::keep_champion && missing_item != nullptr &&
              !missing_item->passed,
          "欠落した安全指標は方針どおり不合格");
    check(missing_item != nullptr && !missing_item->measured.has_value() &&
              missing_item->kind == CriterionKind::safety_metric,
          "欠落の判定項目は実測値を持たない");

    auto lenient = missing;
    lenient.policy.require_safety_metrics = false;
    check(decide(lenient).decision == GateDecisionKind::promote, "欠落を許容する方針なら昇格できる");
}

/*
{
  "責務": {
    "test_serialization": "決定文書の形式・往復・改ざん・未知の版の扱いを検証する"
  },
  "副作用": [
    "g_checks・g_failuresを更新する"
  ]
}
*/
void test_serialization() {
    const auto decision = decide(make_base_input());
    const std::string json = kadoka::best::serialize_champion_gate_decision(decision);
    check(json.find("\"format\":\"kadoka.champion_gate_decision\"") != std::string::npos, "形式名を出力する");
    check(json.find("\"version\":1") != std::string::npos, "版を1で出力する");

    const auto restored = kadoka::best::deserialize_champion_gate_decision(json);
    check(kadoka::best::serialize_champion_gate_decision(restored) == json, "保存と復元で文書内容が変わらない");
    check(restored.decision == GateDecisionKind::promote && restored.criteria.size() == 4,
          "復元した決定の内容が一致する");

    // 文字列のエスケープと小数の往復を確かめる
    auto tricky = make_base_input();
    tricky.candidate.model.id = "kadoka\"shogi\\candidate";
    tricky.candidate.metrics["latency_ms"] = 0.1;
    tricky.champion.metrics["latency_ms"] = 0.1;
    tricky.thresholds.safety_rules.push_back({"latency_ms", MetricDirection::lower_is_better, 0.0});
    const auto tricky_json = kadoka::best::serialize_champion_gate_decision(decide(tricky));
    const auto tricky_back = kadoka::best::deserialize_champion_gate_decision(tricky_json);
    check(tricky_back.candidate.model.id == tricky.candidate.model.id, "引用符とバックスラッシュを含むIDを往復できる");
    check(tricky_back.candidate.metrics.at("latency_ms") == 0.1, "0.1のような小数を完全に往復できる");

    // 未知の版は拒否する
    std::string v2 = json;
    v2.replace(v2.find("\"version\":1"), 11, "\"version\":2");
    expect_throw<std::runtime_error>([&] { return kadoka::best::deserialize_champion_gate_decision(v2); },
                                     "未知の決定versionは拒否する");

    std::string wrong_format = json;
    wrong_format.replace(wrong_format.find("champion_gate_decision"), 22, "champion_gate_other");
    expect_throw<std::runtime_error>([&] { return kadoka::best::deserialize_champion_gate_decision(wrong_format); },
                                     "形式名が違う文書は拒否する");

    // 決定だけを書き換えても、入力からの再計算と一致しないので拒否する
    std::string tampered = json;
    tampered.replace(tampered.find("\"decision\":\"promote\""), 20, "\"decision\":\"keep_champion\"");
    expect_throw<std::runtime_error>([&] { return kadoka::best::deserialize_champion_gate_decision(tampered); },
                                     "改ざんされた決定は再計算で拒否する");

    expect_throw<std::runtime_error>(
        [&] { return kadoka::best::deserialize_champion_gate_decision(json.substr(0, 40)); },
        "途中で切れたJSONは拒否する");
    expect_throw<std::runtime_error>(
        [&] { return kadoka::best::deserialize_champion_gate_decision("{\"a\":1,\"a\":2}"); },
        "重複したキーは拒否する");
    // RFC 8259 では先頭ゼロの整数を受理しない
    expect_throw<std::runtime_error>([&] { return kadoka::best::deserialize_champion_gate_decision("{\"a\":01}"); },
                                     "先頭に0を付けた数値は拒否する");

    std::string nan_token = json;
    nan_token.replace(nan_token.find("\"rating\":1530"), 13, "\"rating\":NaN");
    expect_throw<std::runtime_error>([&] { return kadoka::best::deserialize_champion_gate_decision(nan_token); },
                                     "NaNのJSON値は拒否する");

    // 対局数0の決定は、読み込みでも runtime_error で拒否する（追記と同じ入力検査）
    std::string zero_games_decision = json;
    const auto zero_key = zero_games_decision.find("\"min_games_champion\":");
    const auto zero_end = zero_games_decision.find_first_of(",}", zero_key);
    zero_games_decision.replace(zero_key + 21, zero_end - (zero_key + 21), "0");
    expect_throw<std::runtime_error>(
        [&] { return kadoka::best::deserialize_champion_gate_decision(zero_games_decision); },
        "対局数0の決定は読み込みで拒否する");

    // 出力側でも非有限値と未知の版を拒否する
    auto nan_decision = decision;
    nan_decision.candidate.rating = std::numeric_limits<double>::quiet_NaN();
    expect_throw<std::invalid_argument>([&] { return kadoka::best::serialize_champion_gate_decision(nan_decision); },
                                        "NaNを含む決定は出力しない");
    auto wrong_version = decision;
    wrong_version.version = 2;
    expect_throw<std::invalid_argument>([&] { return kadoka::best::serialize_champion_gate_decision(wrong_version); },
                                        "未知の版の決定は出力しない");
}

/*
{
  "責務": {
    "test_history_and_names": "履歴の追記・保存と列挙名の対応を検証する"
  },
  "副作用": [
    "g_checks・g_failuresを更新する"
  ]
}
*/
void test_history_and_names() {
    ChampionGateHistory history;
    check(history.latest() == nullptr && history.entries().empty(), "空の履歴は最新を持たない");
    const auto first_sequence = history.append(decide(make_base_input()));
    const auto second_sequence = history.append(decide([] {
        auto weak = make_base_input();
        weak.candidate.rating = 1400.0;
        return weak;
    }()));
    check(first_sequence == 1 && second_sequence == 2, "追記の連番は1から始まる");
    check(history.latest() != nullptr && history.latest()->decision == GateDecisionKind::keep_champion,
          "最新の決定は末尾の決定");

    const std::string json = kadoka::best::serialize_champion_gate_history(history);
    check(json.find("\"format\":\"kadoka.champion_gate_history\"") != std::string::npos, "履歴の形式名を出力する");
    const auto restored = kadoka::best::deserialize_champion_gate_history(json);
    check(restored.entries().size() == 2 && restored.entries()[0].decision == GateDecisionKind::promote,
          "履歴の件数と順序を保存・復元できる");
    check(kadoka::best::serialize_champion_gate_history(restored) == json, "履歴の保存と復元で文書内容が変わらない");

    std::string v2 = json;
    v2.replace(v2.find("\"version\":1"), 11, "\"version\":3");
    expect_throw<std::runtime_error>([&] { return kadoka::best::deserialize_champion_gate_history(v2); },
                                     "未知の履歴versionは拒否する");

    std::string tampered = json;
    tampered.replace(tampered.find("\"decision\":\"promote\""), 20, "\"decision\":\"keep_champion\"");
    expect_throw<std::runtime_error>([&] { return kadoka::best::deserialize_champion_gate_history(tampered); },
                                     "履歴内の改ざんされた決定は拒否する");

    // 履歴内の対局数0も、追記の型（invalid_argument）ではなく runtime_error で拒否する
    std::string zero_games_history = json;
    const auto history_zero_key = zero_games_history.find("\"min_games_champion\":");
    const auto history_zero_end = zero_games_history.find_first_of(",}", history_zero_key);
    zero_games_history.replace(history_zero_key + 21, history_zero_end - (history_zero_key + 21), "0");
    expect_throw<std::runtime_error>(
        [&] { return kadoka::best::deserialize_champion_gate_history(zero_games_history); },
        "履歴内の対局数0は runtime_error で拒否する");

    check(kadoka::best::decision_kind_name(GateDecisionKind::promote) == "promote" &&
              kadoka::best::decision_kind_name(GateDecisionKind::keep_champion) == "keep_champion" &&
              kadoka::best::decision_kind_name(GateDecisionKind::needs_more_games) == "needs_more_games",
          "決定種別の文字列名は仕様どおり");
    check(kadoka::best::promotion_rule_name(PromotionRule::score_rate_or_rating_margin) ==
                  "score_rate_or_rating_margin" &&
              kadoka::best::criterion_kind_name(CriterionKind::safety_metric) == "safety_metric",
          "方針と判定項目の文字列名は仕様どおり");
}

/*
{
  "責務": {
    "test_history_file_persistence": "決定履歴のファイル保存と読み込みを、置き換え・欠損・改ざん・失敗時の不変を含めて検証する（Issue #50）"
  },
  "処理": [
    "1: 保存したファイルを読み込み、文書内容が一致することを確かめる",
    "2: 既存ファイルを新しい履歴で置き換え、一時ファイルが残らないことを確かめる",
    "3: 欠損・改ざん・保存先フォルダの欠如を例外で拒否し、既存ファイルを変えないことを確かめる"
  ]
}
*/
void test_history_file_persistence() {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "kadoka_champion_gate_history_test";
    std::error_code ignored;
    fs::remove_all(directory, ignored);
    fs::create_directories(directory);
    const fs::path file = directory / "history.json";
    const fs::path temporary = directory / "history.json.tmp";

    ChampionGateHistory history;
    history.append(decide(make_base_input()));
    kadoka::best::save_champion_gate_history(history, file);
    check(fs::exists(file) && !fs::exists(temporary), "保存後は保存先だけがあり一時ファイルは残らない");

    const auto loaded = kadoka::best::load_champion_gate_history(file);
    check(kadoka::best::serialize_champion_gate_history(loaded) ==
              kadoka::best::serialize_champion_gate_history(history),
          "保存したファイルを読み込むと文書内容が一致する");

    ChampionGateHistory longer = history;
    auto weak = make_base_input();
    weak.candidate.rating = 1400.0;
    longer.append(decide(weak));
    kadoka::best::save_champion_gate_history(longer, file);
    check(kadoka::best::load_champion_gate_history(file).entries().size() == 2,
          "既存ファイルを新しい履歴で置き換える");
    check(!fs::exists(temporary), "置き換え後も一時ファイルは残らない");

    const std::string good_text = kadoka::best::serialize_champion_gate_history(longer);
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << good_text.substr(0, good_text.size() / 2);
    }
    expect_throw<std::runtime_error>([&] { return kadoka::best::load_champion_gate_history(file); },
                                     "途中で切れたファイルは runtime_error で拒否する");

    std::string tampered = good_text;
    tampered.replace(tampered.find("\"decision\":\"promote\""), 20, "\"decision\":\"keep_champion\"");
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << tampered;
    }
    expect_throw<std::runtime_error>([&] { return kadoka::best::load_champion_gate_history(file); },
                                     "改ざんされたファイルは runtime_error で拒否する");

    const fs::path missing = directory / "missing.json";
    expect_throw<std::runtime_error>([&] { return kadoka::best::load_champion_gate_history(missing); },
                                     "存在しないファイルは runtime_error で拒否する");

    const fs::path absent_folder = directory / "no_such_folder" / "history.json";
    expect_throw<std::runtime_error>([&] { kadoka::best::save_champion_gate_history(history, absent_folder); },
                                     "保存先フォルダが無い時は runtime_error を送出する");
    check(!fs::exists(absent_folder) && !fs::exists(absent_folder.string() + ".tmp"),
          "保存に失敗した時は保存先も一時ファイルも作らない");

    fs::remove_all(directory, ignored);
}

} // namespace

/*
{
  "責務": {
    "main": "昇格ゲートの全検証を実行し、失敗が1つでもあれば非ゼロで終了する"
  },
  "戻り値": [
    "0は全成功、1は失敗あり"
  ],
  "処理": [
    "1: 各検証グループを実行する",
    "2: チェック数と失敗数を表示する"
  ]
}
*/
int main() {
    test_scoring_and_tally();
    test_input_validation();
    test_promotion_rules();
    test_safety_metrics();
    test_serialization();
    test_history_and_names();
    test_boundary_conditions();
    test_history_append_validation();
    test_history_file_persistence();

    if (g_failures != 0) {
        std::cerr << "champion_gate_test: " << g_failures << " 件失敗 / " << g_checks << " チェック\n";
        return 1;
    }
    std::cout << "champion_gate_test: PASS (" << g_checks << " checks)\n";
    return 0;
}
