#include "kadoka/forget_view/forget_view.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::forget_view;

// 実行した検証の件数。成功した検査だけを数える。
int g_checks = 0;

/*
{
  "責務": { "check": "1件の検証結果を数え、失敗時は理由付きで例外にする" },
  "引数": {
    "condition": "成立を期待する条件",
    "label": "失敗時に表示する検証名"
  },
  "副作用": { "g_checks": "検証件数を1増やす" },
  "エラー": { "runtime_error": "条件が偽のとき" }
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition)
        throw std::runtime_error(std::string("check failed: ") + label);
}

/*
{
  "責務": { "near": "2つの倍精度値が許容誤差内で等しいか判定する" },
  "引数": {
    "a": "比較値",
    "b": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": { "equal": "許容誤差内ならtrue" }
}
*/
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": { "expect_throw": "関数が std::invalid_argument を投げることを確かめる" },
  "引数": {
    "fn": "実行する処理",
    "label": "失敗時に表示する検証名"
  },
  "副作用": { "g_checks": "検証件数を1増やす" },
  "エラー": { "runtime_error": "例外が投げられなかったとき" }
}
*/
template <typename Fn> void expect_throw(Fn fn, const char* label) {
    bool thrown = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, label);
}

/*
{
  "責務": { "check_rule_critical_contract": "rule-critical な区分の判定と、忘却 mask の NeverForget 検査を確かめる" },
  "処理": [
    "rule-critical な7区分はすべて判定が真",
    "BoardRegion は忘却可能（偽）",
    "rule-critical な区分を指す mask は RuleCriticalField で拒否される"
  ]
}
*/
void check_rule_critical_contract() {
    const StateField critical[] = {StateField::CanonicalBoard,  StateField::Hands,
                                   StateField::SideToMove,      StateField::PromotionState,
                                   StateField::RepetitionState, StateField::LegalMoveValidation,
                                   StateField::ClockContract};
    for (const StateField field : critical)
        check(is_rule_critical(field), "rule-critical な区分は真になる");
    check(!is_rule_critical(StateField::BoardRegion), "盤面領域は忘却可能");
    check(!is_rule_critical(StateField::HistoryContext), "履歴は忘却可能");

    InformationMask mask;
    mask.type = ForgetType::Region;
    mask.field = StateField::Hands;
    mask.severity = 0.5;
    check(validate_mask(mask) == MaskCheck::RuleCriticalField, "持ち駒の忘却は拒否される");
    mask.field = StateField::CanonicalBoard;
    check(validate_mask(mask) == MaskCheck::RuleCriticalField, "正本の盤面の忘却は拒否される");
}

/*
{
  "責務": { "check_mask_validation": "忘却の種類と区分の対応、強さの範囲を検査する" },
  "処理": [
    "対応する区分の mask は Ok",
    "対応しない区分は FieldTypeMismatch",
    "severity が 0・1 超・NaN は SeverityOutOfRange、1 は Ok"
  ]
}
*/
void check_mask_validation() {
    InformationMask mask;
    mask.type = ForgetType::History;
    mask.field = StateField::HistoryContext;
    mask.severity = 0.5;
    check(validate_mask(mask) == MaskCheck::Ok, "対応する mask は Ok");
    check(field_for(ForgetType::History) == StateField::HistoryContext, "History の区分");
    check(field_for(ForgetType::Region) == StateField::BoardRegion, "Region の区分");

    mask.field = StateField::MaterialFeature;
    check(validate_mask(mask) == MaskCheck::FieldTypeMismatch, "種類と区分の不一致は拒否される");

    mask.field = StateField::HistoryContext;
    mask.severity = 0.0;
    check(validate_mask(mask) == MaskCheck::SeverityOutOfRange, "severity 0 は拒否される");
    mask.severity = 1.5;
    check(validate_mask(mask) == MaskCheck::SeverityOutOfRange, "severity 1 超は拒否される");
    mask.severity = std::numeric_limits<double>::quiet_NaN();
    check(validate_mask(mask) == MaskCheck::SeverityOutOfRange, "severity NaN は拒否される");
    mask.severity = 1.0;
    check(validate_mask(mask) == MaskCheck::Ok, "severity 1 は Ok");
    check(std::string(mask_check_name(MaskCheck::Ok)) == "ok", "検査名");
}

/*
{
  "責務": { "check_config_validation": "予算と値の範囲の違反を例外にすることを確かめる" }
}
*/
void check_config_validation() {
    ForgetConfig config;
    validate_config(config);
    check(config.max_views == 8, "v0 の view 上限は 8");

    ForgetConfig zero_views = config;
    zero_views.max_views = 0;
    expect_throw([&] { validate_config(zero_views); }, "max_views 0 は拒否");

    ForgetConfig zero_severity = config;
    zero_severity.severity_cap = 0.0;
    expect_throw([&] { validate_config(zero_severity); }, "severity_cap 0 は拒否");

    ForgetConfig empty_types = config;
    empty_types.enabled_types.clear();
    expect_throw([&] { validate_config(empty_types); }, "空の enabled_types は拒否");

    ForgetConfig no_region = config;
    no_region.region_count = 0;
    expect_throw([&] { validate_config(no_region); }, "region_count 0 は拒否");
}

/*
{
  "責務": { "check_mask_set_generation": "MaskSet の決定性・view 数・mask の検査結果を確かめる" },
  "処理": [
    "view 数は max_views、views[0] は full view",
    "各忘却 view は 1 つの mask を持ち、Ok で rule-critical を含まない",
    "同じ入力から同じ MaskSet、seed を変えると mask が変わる",
    "Region の対象は region_count 未満、History の対象は history_cut_plies"
  ]
}
*/
void check_mask_set_generation() {
    ForgetConfig config;
    const MaskSet first = generate_mask_set(0x1234ULL, config, 7);
    const MaskSet second = generate_mask_set(0x1234ULL, config, 7);
    check(first.views.size() == config.max_views, "view 数は max_views");
    check(!first.views[0].mask.has_value(), "views[0] は full view");
    check(first.version == kMaskSetVersion, "MaskSet の版");
    check(first.config_hash == hash_forget_config(config), "config_hash は設定から求まる");

    std::size_t masked = 0;
    for (std::size_t v = 1; v < first.views.size(); ++v) {
        const auto& mask = first.views[v].mask;
        check(mask.has_value(), "忘却 view は mask を 1 つ持つ");
        check(validate_mask(*mask) == MaskCheck::Ok, "生成した mask は検査に通る");
        check(!is_rule_critical(mask->field), "生成した mask は rule-critical を含まない");
        if (mask->type == ForgetType::Region)
            check(mask->target < config.region_count, "Region の対象は領域数未満");
        if (mask->type == ForgetType::History)
            check(mask->target == config.history_cut_plies, "History の対象は切る手数");
        ++masked;
    }
    check(masked == static_cast<std::size_t>(config.max_views - 1), "忘却 view は max_views - 1 個");

    check(first.views.size() == second.views.size(), "同じ入力の view 数は一致");
    for (std::size_t v = 0; v < first.views.size(); ++v) {
        check(first.views[v].mask.has_value() == second.views[v].mask.has_value(), "同じ入力の有無は一致");
        if (!first.views[v].mask)
            continue;
        const InformationMask& a = *first.views[v].mask;
        const InformationMask& b = *second.views[v].mask;
        check(a.type == b.type && a.field == b.field && a.target == b.target && a.seed == b.seed,
              "同じ入力から同じ mask");
    }

    const MaskSet other_seed = generate_mask_set(0x1234ULL, config, 8);
    bool differs = false;
    for (std::size_t v = 1; v < first.views.size(); ++v) {
        const InformationMask& a = *first.views[v].mask;
        const InformationMask& b = *other_seed.views[v].mask;
        differs = differs || a.seed != b.seed;
    }
    check(differs, "seed を変えると mask の seed が変わる");

    ForgetConfig single = config;
    single.max_views = 1;
    check(generate_mask_set(1, single, 1).views.size() == 1, "max_views 1 は full view のみ");
    check(hash_forget_config(config) != hash_forget_config([&] {
              ForgetConfig changed = config;
              changed.severity_cap = 0.25;
              return changed;
          }()),
          "設定が違えば識別値が違う");
}

/*
{
  "責務": { "check_rank_metrics": "順位・Invariance・CollapseSensitivity・ForgottenConsensus の値を確かめる" },
  "処理": [
    "同点は同順位",
    "全 view が同じなら Invariance は 1、順位が逆なら Sensitivity は 1",
    "忘却 view の 1 位の合意を数える"
  ]
}
*/
void check_rank_metrics() {
    const std::vector<std::size_t> tied = competition_ranks({3.0, 3.0, 1.0});
    check(tied[0] == 1 && tied[1] == 1 && tied[2] == 3, "同点は同順位で、次の順位は飛ぶ");

    ViewScores same;
    same.scores = {{1.0, 2.0, 3.0}, {1.0, 2.0, 3.0}, {1.0, 2.0, 3.0}};
    check(near(invariance(same, 0), 1.0), "同じ順位なら Invariance は 1");
    check(near(collapse_sensitivity(same, 1), 0.0), "順位が同じなら Sensitivity は 0");

    ViewScores reversed;
    reversed.scores = {{3.0, 2.0, 1.0}, {1.0, 2.0, 3.0}};
    check(near(collapse_sensitivity(reversed, 1), 1.0), "全面的に逆転すると Sensitivity は 1");
    check(near(invariance(reversed, 0), 0.0), "全面的に逆転すると Invariance は 0");

    ViewScores consensus;
    consensus.scores = {{5.0, 1.0}, {4.0, 2.0}, {0.0, 3.0}};
    const std::vector<double> agreed = forgotten_consensus(consensus);
    check(near(agreed[0], 0.5) && near(agreed[1], 0.5), "2 view のうち候補 0 が 1 位になる割合は 0.5");
    check(near(forgotten_consensus(ViewScores{{{1.0}}})[0], 0.0), "忘却 view が無ければ合意は 0");
}

/*
{
  "責務": { "check_robust_scores": "平均・分散・合意による頑健性スコアと上限つき補正を確かめる" },
  "処理": [
    "mu 0 では平均から分散の罰則だけを引く",
    "補正は bounded_weight を超えない"
  ]
}
*/
void check_robust_scores() {
    ViewScores scores;
    scores.scores = {{0.0}, {0.2}, {0.4}};
    RobustConfig no_bonus;
    no_bonus.mu = 0.0;
    no_bonus.lambda = 0.5;
    // 平均 0.3、母分散 0.01。0.3 - 0.5 * 0.01 = 0.295
    check(near(robust_forget_scores(scores, no_bonus)[0], 0.295), "RobustForgetScore は平均と分散で決まる");

    ViewScores ranked;
    ranked.scores = {{1.0, 0.0}, {1.0, 0.0}, {1.0, 0.0}};
    const std::vector<double> base = {0.0, 0.0};
    RobustConfig config;
    config.bounded_weight = 0.1;
    const std::vector<double> final = final_scores(base, ranked, config);
    check(final[0] > final[1], "合意の高い候補が最終スコアで上になる");
    check(std::fabs(final[0]) <= 0.1 + 1e-9, "補正は bounded_weight を超えない");

    ViewScores huge;
    huge.scores = {{0.0}, {1000.0}};
    RobustConfig big;
    big.bounded_weight = 0.2;
    check(near(final_scores({0.5}, huge, big)[0], 0.7), "大きな補正も上限で丸められる");
}

/*
{
  "責務": { "check_invalid_inputs": "不正な評価値・番号・係数を例外にすることを確かめる" }
}
*/
void check_invalid_inputs() {
    ViewScores ragged;
    ragged.scores = {{1.0, 2.0}, {1.0}};
    expect_throw([&] { validate_view_scores(ragged); }, "候補数が違う view は拒否");

    ViewScores nonfinite;
    nonfinite.scores = {{1.0, std::numeric_limits<double>::infinity()}};
    expect_throw([&] { validate_view_scores(nonfinite); }, "無限大の評価値は拒否");

    ViewScores ok;
    ok.scores = {{1.0, 2.0}, {2.0, 1.0}};
    expect_throw([&] { (void)collapse_sensitivity(ok, 0); }, "full view を忘却 view として扱うのは拒否");
    expect_throw([&] { (void)invariance(ok, 2); }, "候補番号の範囲外は拒否");

    RobustConfig negative;
    negative.lambda = -1.0;
    expect_throw([&] { (void)robust_forget_scores(ok, negative); }, "負の lambda は拒否");
    expect_throw([&] { (void)final_scores({0.0}, ok, RobustConfig{}); }, "候補数の不一致は拒否");
}

/*
{
  "責務": { "check_visibility_and_reference_names": "観測区分の可視性・参照名・ForgetBudget の判定を検査する" },
  "副作用": { "g_checks": "検証件数を増やす" },
  "エラー": { "runtime_error": "検査に失敗したとき" }
}
*/
void check_visibility_and_reference_names() {
    const ForgetConfig config{};
    const MaskSet set = generate_mask_set(7, config, 3);
    check(within_budget(set, config), "生成した MaskSet は予算内");

    MaskSet over = set;
    over.views.push_back(MaskedView{});
    check(!within_budget(over, config), "view 数の超過は予算外");

    MaskSet full_masked = set;
    full_masked.views.front().mask = set.views[1].mask;
    check(!within_budget(full_masked, config), "full view に mask があれば予算外");

    MaskSet strong = set;
    strong.views[1].mask->severity = config.severity_cap + 0.1;
    check(!within_budget(strong, config), "severity_cap 超過は予算外");

    MaskSet other_config = set;
    other_config.config_hash += 1;
    check(!within_budget(other_config, config), "設定識別値の不一致は予算外");

    MaskedView none{};
    check(field_visible(none, StateField::BoardRegion), "mask が無ければ区分は見える");
    check(field_visible(none, StateField::CanonicalBoard), "rule-critical は見える");

    MaskedView region{};
    region.mask = InformationMask{ForgetType::Region, StateField::BoardRegion, 0, 0.5, 1};
    check(!field_visible(region, StateField::BoardRegion), "mask の区分は見えない");
    check(field_visible(region, StateField::HistoryContext), "別の区分は見える");

    MaskedView critical{};
    critical.mask = InformationMask{ForgetType::Region, StateField::CanonicalBoard, 0, 0.5, 1};
    check(field_visible(critical, StateField::CanonicalBoard), "rule-critical の mask は無効で見える");

    const auto seen = observe_value(none, StateField::BoardRegion, 0.0);
    check(seen.has_value() && *seen == 0.0, "見える区分は値をそのまま返す");
    const auto hidden = observe_value(region, StateField::BoardRegion, 0.0);
    check(!hidden.has_value(), "隠した区分は 0 ではなく欠損（nullopt）を返す");
    expect_throw([&] { static_cast<void>(observe_value(region, StateField::HistoryContext, std::nan(""))); },
                 "観測値 NaN は拒否");

    check(std::string(pure_reference_name(PureReference::RegionForgetting)) == "pure_region_forgetting_v1",
          "Region の参照名");
    check(std::string(pure_reference_name(PureReference::FeatureForgetting)) == "pure_feature_forgetting_v1",
          "Feature の参照名");
    check(std::string(pure_reference_name(PureReference::HistoryForgetting)) == "pure_history_forgetting_v1",
          "History の参照名");
    check(std::string(pure_reference_name(PureReference::SearchDetailForgetting)) == "pure_search_detail_forgetting_v1",
          "Search Detail の参照名");
    check(std::string(pure_reference_name(PureReference::ForgottenConsensus)) == "pure_forgotten_consensus_v1",
          "Consensus の参照名");
    check(std::string(pure_reference_name(PureReference::ForgetInvariance)) == "pure_forget_invariance_v1",
          "Invariance の参照名");
}

/*
{
  "責務": { "check_masked_evaluator_and_telemetry": "評価器へ渡す駒価値の隠し方と、記録項目（三つに限る）を確かめる（Issue #392）" },
  "副作用": { "g_checks": "検証件数を増やす" },
  "エラー": { "runtime_error": "検査に失敗したとき" }
}
*/
void check_masked_evaluator_and_telemetry() {
    const MaskedView none{};
    const MaskedEvaluatorView plain = masked_evaluator_view(none, 1.5);
    check(plain.material.has_value() && *plain.material == 1.5 && plain.hidden_field_count == 0,
          "mask が無ければ駒価値は見える");

    MaskedView zero{};
    zero.mask = InformationMask{ForgetType::PieceValue, StateField::PieceValueFeature, 0, 0.0, 1};
    const MaskedEvaluatorView zero_view = masked_evaluator_view(zero, 2.0);
    check(zero_view.material.has_value() && *zero_view.material == 2.0 && zero_view.hidden_field_count == 0,
          "severity 0 は完全可視");

    MaskedView full{};
    full.mask = InformationMask{ForgetType::PieceValue, StateField::PieceValueFeature, 0, 1.0, 1};
    const MaskedEvaluatorView full_view = masked_evaluator_view(full, 2.0);
    check(!full_view.material.has_value() && full_view.hidden_field_count == 1,
          "severity 1 の駒価値は欠損（nullopt）で隠れる");

    MaskedView half{};
    half.mask = InformationMask{ForgetType::PieceValue, StateField::PieceValueFeature, 0, 0.5, 1};
    const MaskedEvaluatorView half_view = masked_evaluator_view(half, 2.0);
    check(!half_view.material.has_value() && half_view.hidden_field_count == 1,
          "0 より大きい severity は既定で欠損として隠す（仮の値 #392）");

    MaskedView region{};
    region.mask = InformationMask{ForgetType::Region, StateField::BoardRegion, 0, 1.0, 1};
    const MaskedEvaluatorView region_view = masked_evaluator_view(region, 2.0);
    check(region_view.material.has_value() && region_view.hidden_field_count == 0,
          "評価器の入力区分以外の mask では駒価値は見える");

    expect_throw([&] { static_cast<void>(masked_evaluator_view(none, std::numeric_limits<double>::infinity())); },
                 "駒価値の無限大は拒否");
    MaskedView over = full;
    over.mask->severity = 1.5;
    expect_throw([&] { static_cast<void>(masked_evaluator_view(over, 2.0)); }, "severity 1.5 は拒否");
    MaskedView negative = full;
    negative.mask->severity = -0.1;
    expect_throw([&] { static_cast<void>(masked_evaluator_view(negative, 2.0)); }, "severity 負は拒否");
    MaskedView nan_severity = full;
    nan_severity.mask->severity = std::nan("");
    expect_throw([&] { static_cast<void>(masked_evaluator_view(nan_severity, 2.0)); }, "severity NaN は拒否");

    const ForgetConfig config{};
    const MaskSet set = generate_mask_set(7, config, 3);
    const ForgetTelemetry telemetry = forget_telemetry(set, config, plain);
    check(telemetry.mask_set_id == mask_set_id(set), "記録の識別値は MaskSet の識別値と一致する");
    check(telemetry.within_budget, "生成した MaskSet は予算内と記録される");
    check(telemetry.hidden_field_count == 0, "隠していない view は隠した数 0 と記録される");
    check(mask_set_id(set) == mask_set_id(generate_mask_set(7, config, 3)), "識別値は同じ入力で同じ");
    check(mask_set_id(set) != mask_set_id(generate_mask_set(7, config, 4)), "seed が違えば識別値も違う");

    MaskSet pieces = set;
    pieces.views[1].mask = InformationMask{ForgetType::PieceValue, StateField::PieceValueFeature, 0, 0.5, 1};
    const ForgetTelemetry hidden_telemetry =
        forget_telemetry(pieces, config, masked_evaluator_view(pieces.views[1], 2.0));
    check(hidden_telemetry.hidden_field_count == 1, "駒価値を隠した view は隠した数 1 と記録される");
    check(!hidden_telemetry.within_budget, "既定の enabled_types に無い駒価値の mask は予算外と記録される");
}

/*
{
  "責務": { "check_forgetting_application": "Region・Feature・History・Search Detail の忘却の適用を確かめる（Issue #392）" },
  "副作用": { "g_checks": "検証件数を増やす" },
  "エラー": { "runtime_error": "検査に失敗したとき" }
}
*/
void check_forgetting_application() {
    /*
    {
      "責務": { "view_of": "指定した種類・対象・強さの mask を持つ view を作る" },
      "引数": { "type": "忘却の種類", "target": "対象番号", "severity": "強さ" },
      "戻り値": { "view": "作った view" }
    }
    */
    const auto view_of = [](ForgetType type, std::uint32_t target, double severity) {
        return MaskedView{InformationMask{type, field_for(type), target, severity, 1}};
    };

    BoardCells cells{};
    cells.fill(3);
    const MaskedBoard board = apply_region_forgetting(view_of(ForgetType::Region, 4, 0.5), cells);
    std::size_t missing = 0;
    for (const auto& cell : board)
        missing += cell.has_value() ? 0 : 1;
    check(missing == 9 && !board[40].has_value() && board[0].has_value(), "中央の 3x3 領域だけが欠損になる");
    check(cells[40] == 3, "入力の盤面は変わらない");
    check(board_region_of(0) == 0 && board_region_of(80) == 8 && board_region_of(3) == 1, "領域番号");
    check(apply_region_forgetting(MaskedView{}, cells)[40].has_value(), "full view は全マスが見える");
    check(apply_region_forgetting(view_of(ForgetType::Region, 4, 0.0), cells)[40].has_value(), "severity 0 は見える");
    expect_throw([&] { static_cast<void>(apply_region_forgetting(view_of(ForgetType::Region, 9, 0.5), cells)); },
                 "領域番号 9 は拒否");
    expect_throw([] { static_cast<void>(board_region_of(81)); }, "マス 81 は拒否");

    const EvaluatorFeatures features{1.0, 2.0, 3.0, 4.0};
    const MaskedFeatures masked = apply_feature_forgetting(view_of(ForgetType::Mobility, 0, 0.5), features);
    check(!masked.mobility.has_value() && masked.material == 1.0 && masked.control == 2.0 && masked.king_safety == 4.0,
          "指定した feature 群だけが欠損になる");
    check(!apply_feature_forgetting(view_of(ForgetType::KingSafetyFeature, 0, 1.0), features).king_safety.has_value(),
          "king-safety を隠せる");
    expect_throw([&] { static_cast<void>(apply_feature_forgetting(MaskedView{}, {std::nan(""), 0, 0, 0})); },
                 "非有限の feature は拒否");

    const std::vector<std::uint64_t> history{1, 2, 3, 4};
    check(apply_history_forgetting(view_of(ForgetType::History, 2, 0.5), history) == std::vector<std::uint64_t>{3, 4},
          "直近の 2 手だけが残る");
    check(apply_history_forgetting(view_of(ForgetType::History, 8, 0.5), history) == history, "短い履歴は全て残る");
    check(apply_history_forgetting(MaskedView{}, history) == history, "full view は履歴を切らない");

    const SearchEvidence evidence{0.25, 0.75, {7, 8}};
    const SearchEvidence shallow =
        apply_search_detail_forgetting(view_of(ForgetType::SearchEvidenceDetail, 0, 0.5), evidence);
    check(shallow.shallow_score == 0.25 && !shallow.deep_score.has_value() && shallow.deep_line.empty(),
          "深い根拠だけを捨てる");
    check(apply_search_detail_forgetting(MaskedView{}, evidence).deep_line.size() == 2, "full view は根拠を保つ");
    expect_throw([&] { static_cast<void>(apply_search_detail_forgetting(view_of(ForgetType::History, 1, 2.0), {})); },
                 "severity 2 は拒否");
}

/*
{
  "責務": { "check_shared_masks_and_diagnostics": "turn 内の mask 共有と dataset・shortcut 診断を確かめる（Issue #392）" },
  "副作用": { "g_checks": "検証件数を増やす" },
  "エラー": { "runtime_error": "検査に失敗したとき" }
}
*/
void check_shared_masks_and_diagnostics() {
    MaskSet set;
    set.views.push_back(MaskedView{});
    set.views.push_back(MaskedView{InformationMask{ForgetType::Control, StateField::ControlFeature, 0, 0.5, 1}});
    set.views.push_back(MaskedView{InformationMask{ForgetType::History, StateField::HistoryContext, 8, 0.5, 2}});
    // control を隠すと 2 候補の順位が入れ替わる評価器。
    const CandidateEvaluator evaluator = [](const MaskedView& view, std::size_t candidate) {
        const bool swapped = !field_visible(view, StateField::ControlFeature);
        return (candidate == 0) != swapped ? 1.0 : 0.0;
    };
    const ViewScores scores = score_with_shared_masks(set, 2, evaluator);
    check(scores.scores.size() == 3 && scores.scores[1][1] == 1.0 && scores.scores[2][0] == 1.0,
          "全候補を同じ MaskSet の view で評価する");

    const DiagnosticReport report = diagnose_forgetting(set, scores, {StateField::ControlFeature});
    check(report.records.size() == 2 && report.fields.size() == 2, "忘却 view と区分ごとの記録");
    const DiagnosticRecord& collapsed = report.records[0];
    check(!collapsed.decision_stable && !collapsed.value_stable && !collapsed.policy_stable &&
              near(collapsed.sensitivity, 1.0),
          "崩れた view は不安定と記録される");
    const DiagnosticRecord& kept = report.records[1];
    check(kept.decision_stable && kept.value_stable && kept.policy_stable && near(kept.sensitivity, 0.0),
          "保たれた view は安定と記録される");
    check(report.fields[0].field == StateField::ControlFeature && report.fields[0].shortcut_risk == 1.0,
          "不要と宣言した区分の ShortcutRisk");
    check(!report.fields[1].shortcut_risk.has_value() && near(report.fields[1].importance, 0.0),
          "宣言していない区分は ShortcutRisk を判定しない");

    expect_throw([&] { static_cast<void>(score_with_shared_masks(set, 0, evaluator)); }, "候補 0 は拒否");
    expect_throw([&] { static_cast<void>(score_with_shared_masks(set, 2, CandidateEvaluator{})); }, "空の評価口は拒否");
    expect_throw([&] { static_cast<void>(diagnose_forgetting(set, ViewScores{{{1.0}}}, {})); }, "行数不一致は拒否");
    expect_throw([&] { static_cast<void>(diagnose_forgetting(set, scores, {StateField::Hands})); },
                 "rule-critical な区分は拒否");
    expect_throw([&] { static_cast<void>(diagnose_forgetting(set, scores, {}, -1.0)); }, "負の許容値は拒否");
}

/*
{
  "責務": { "run_checks": "全検査を順に実行する" }
}
*/
void run_checks() {
    check_rule_critical_contract();
    check_mask_validation();
    check_config_validation();
    check_mask_set_generation();
    check_rank_metrics();
    check_robust_scores();
    check_invalid_inputs();
    check_visibility_and_reference_names();
    check_masked_evaluator_and_telemetry();
    check_forgetting_application();
    check_shared_masks_and_diagnostics();
    if (g_checks < 40)
        throw std::runtime_error("expected at least 40 checks");
}

} // namespace

int main() {
    try {
        run_checks();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "forget_view_test: FAIL: %s\n", error.what());
        return 1;
    }
    std::printf("forget_view_test: OK (%d checks)\n", g_checks);
    return 0;
}
