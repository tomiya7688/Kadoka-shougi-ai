#include "kadoka/best/participant_registry.hpp"
#include "kadoka/trap_mouse/opponent_model.hpp"
#include "kadoka/trap_mouse/trap_league.hpp"
#include "kadoka/trap_mouse/trap_mouse.hpp"
#include "kadoka/trap_mouse/trap_pipeline.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::trap_mouse::generate_trap_candidates;
using kadoka::trap_mouse::orient_candidates;
using kadoka::trap_mouse::ReplyEvaluation;
using kadoka::trap_mouse::select_trap_move;
using kadoka::trap_mouse::TrapCandidateInput;
using kadoka::trap_mouse::TrapGenerationConfig;
using kadoka::trap_mouse::TrapLeagueStats;
using kadoka::trap_mouse::TrapTuningConfig;
using kadoka::trap_mouse::TrapWeights;
using kadoka::trap_mouse::update_trap_weights;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの浮動小数が許容誤差内で等しいかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [lhs: 比較値] [rhs: 比較値],
//   戻り値: [same: 許容誤差内ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-9;
}

// {
//   責務: [expect_invalid: 関数が invalid_argument を送出することを確かめる],
//   処理: [1: 関数を実行する] [2: invalid_argument なら成功とする] [3: それ以外は失敗とする],
//   引数: [action: 実行する処理] [message: 失敗時の理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [送出されなければruntime_error]
// }
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [candidate: 試験用の候補を作る],
//   処理: [1: 手の識別子と基礎評価を入れる] [2: 応手の評価と確率を入れる],
//   引数: [id: 手の識別子] [robust: 基礎評価] [replies: 応手の評価と確率],
//   戻り値: [candidate: 試験用の候補],
//   副作用: [なし],
//   エラー: [なし]
// }
TrapCandidateInput candidate(const std::string& id, const double robust, std::vector<ReplyEvaluation> replies) {
    TrapCandidateInput result;
    result.move_id = id;
    result.robust_value = robust;
    result.replies = std::move(replies);
    return result;
}

// {
//   責務: [fixture_solid_and_trap: 安定手と罠の候補を作る（罠は期待値が高いが最悪が1.0低い）],
//   処理: [1: 安定手（基礎1.0・応手1.0）を作る] [2: 罠（基礎0.9・応手1.5/0.6）を作る],
//   引数: [],
//   戻り値: [candidates: 安定手と罠の順の候補],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<TrapCandidateInput> fixture_solid_and_trap() {
    return {
        candidate("solid", 1.0, {{1.0, 1.0}}),
        candidate("trap", 0.9, {{1.5, 0.8}, {0.6, 0.2}}),
    };
}

// {
//   責務: [weights_fixture: 試験で使う固定の重みを作る],
//   処理: [1: 利得係数と罰則係数を1にする] [2: 許容低下を0.5、信頼度の閾値を0.3と0.7にする],
//   引数: [],
//   戻り値: [weights: 試験用の重み],
//   副作用: [なし],
//   エラー: [なし]
// }
TrapWeights weights_fixture() {
    TrapWeights weights;
    weights.exploit_weight = 1.0;
    weights.downside_weight = 1.0;
    weights.max_robust_drop = 0.5;
    weights.confidence_low = 0.3;
    weights.confidence_high = 0.7;
    return weights;
}

// {
//   責務: [test_generation: 罠の候補生成の窓・上限・同点・除外・空入力を検証する],
//   処理: [1: 窓の外と詰み誘発・否定済みが除かれることを見る] [2: 上限件数と同点の順を見る] [3: 空入力と不正な設定を見る],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れればruntime_error]
// }
void test_generation() {
    const std::vector<TrapCandidateInput> all = {
        candidate("A", 1.0, {{1.0, 1.0}}), candidate("B", 0.8, {{1.0, 1.0}}),
        candidate("C", 0.4, {{1.0, 1.0}}), // 窓（0.5）の外
        candidate("D", 1.0, {{1.0, 1.0}}), // Aと同点で後に出た候補
        candidate("E", 0.9, {{1.0, 1.0}}), candidate("F", 0.95, {{1.0, 1.0}}),
    };
    // E は詰み誘発、F は深い探索で否定された候補として除く。
    auto forced = all;
    forced[4].induces_forced_loss = true;
    forced[5].refuted_by_deep_search = true;

    const auto wide = generate_trap_candidates(forced, TrapGenerationConfig{0.5, 8});
    require(wide.size() == 3, "generation keeps only window candidates that are eligible");
    require(wide[0].move_id == "A" && wide[1].move_id == "D" && wide[2].move_id == "B",
            "generation keeps the order and the input order on ties");

    const auto capped = generate_trap_candidates(forced, TrapGenerationConfig{0.5, 2});
    require(capped.size() == 2 && capped[0].move_id == "A" && capped[1].move_id == "D",
            "generation applies the candidate limit");

    require(generate_trap_candidates(std::vector<TrapCandidateInput>{}, TrapGenerationConfig{}).empty(),
            "empty input gives no candidates");

    expect_invalid([&] { generate_trap_candidates(all, TrapGenerationConfig{-0.1, 8}); },
                   "negative window must be rejected");
    expect_invalid([&] { generate_trap_candidates(all, TrapGenerationConfig{0.5, 0}); },
                   "zero candidate limit must be rejected");
}

// {
//   責務: [test_selection: 罠の採用・信頼度による取消・許容低下・詰み誘発と否定の除外・同点・終局を検証する],
//   処理: [1: 高信頼で罠が採用されることを見る] [2: 低信頼で取り消されることを見る] [3: 許容低下の超過で除外されることを見る] [4: 詰み誘発・否定済みが選ばれないことを見る] [5: 同点と終局と空候補を見る],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れればruntime_error]
// }
void test_selection() {
    const auto candidates = fixture_solid_and_trap();
    const auto weights = weights_fixture();

    // 罠の効用は 0.9 + 0.42 - 0.3 = 1.02 で、安定手の 1.0 より大きい。
    const auto high = select_trap_move(candidates, 1.0, weights);
    require(high.index && *high.index == 1 && high.is_trap, "high confidence adopts the trap");
    require(near(high.scores[1].exploit_gain, 0.42) && near(high.scores[1].failure_downside, 0.3),
            "trap score components are computed");

    // 信頼度 0.2 は低い閾値（0.3）未満なので罠を取り消す。
    const auto low = select_trap_move(candidates, 0.2, weights);
    require(low.index && *low.index == 0 && !low.is_trap, "low confidence cancels the trap and returns the baseline");

    // 信頼度 0.5 は重み 0.5 になり、罠の効用は 0.81 で安定手に負ける。
    const auto middle = select_trap_move(candidates, 0.5, weights);
    require(middle.index && *middle.index == 0 && !middle.is_trap,
            "middle confidence weights the trap below the baseline");

    // 許容低下 0.3 では最悪評価の低下 0.4 の罠が除外される。
    TrapWeights narrow = weights;
    narrow.max_robust_drop = 0.3;
    const auto dropped = select_trap_move(candidates, 1.0, narrow);
    require(dropped.index && *dropped.index == 0 && !dropped.scores[1].allowed,
            "trap beyond the drop limit is excluded");

    // 詰み誘発の候補は効用が最大でも選ばれない。
    auto forced = candidates;
    forced.push_back(candidate("mate_trap", 3.0, {{5.0, 1.0}}));
    forced.back().induces_forced_loss = true;
    const auto forced_result = select_trap_move(forced, 1.0, weights);
    require(forced_result.index && *forced_result.index != 2, "forced-loss candidate is never selected");

    // 深い探索で否定された罠も選ばれない。
    auto refuted = candidates;
    refuted.push_back(candidate("refuted", 2.0, {{4.0, 1.0}}));
    refuted.back().refuted_by_deep_search = true;
    const auto refuted_result = select_trap_move(refuted, 1.0, weights);
    require(refuted_result.index && *refuted_result.index != 2, "refuted candidate is never selected");

    // 同点の候補は入力の順で先に出た候補を選ぶ。
    const std::vector<TrapCandidateInput> tie = {candidate("first", 1.0, {}), candidate("second", 1.0, {})};
    const auto tie_result = select_trap_move(tie, 1.0, weights);
    require(tie_result.index && *tie_result.index == 0, "tie keeps the earlier candidate");

    // 終局（応手なし）は罠ではなく、利得も悪化も0になる。
    const std::vector<TrapCandidateInput> terminal = {candidate("win", 3.0, {})};
    const auto terminal_result = select_trap_move(terminal, 1.0, weights);
    require(terminal_result.index && *terminal_result.index == 0 && !terminal_result.is_trap,
            "terminal candidate is not a trap");
    require(near(terminal_result.scores[0].exploit_gain, 0.0) && near(terminal_result.scores[0].failure_downside, 0.0),
            "terminal candidate has no gain and no downside");

    // 空候補と全候補が除外された時は、選べる手が無い。
    require(!select_trap_move(std::vector<TrapCandidateInput>{}, 1.0, weights).index,
            "empty candidates choose nothing");
    require(!select_trap_move(std::vector<TrapCandidateInput>{refuted.back()}, 1.0, weights).index,
            "all excluded candidates choose nothing");

    expect_invalid([&] { select_trap_move(candidates, 1.5, weights); }, "confidence above one must be rejected");
    expect_invalid([&] { select_trap_move(candidates, std::nan(""), weights); }, "NaN confidence must be rejected");
    TrapWeights bad = weights;
    bad.confidence_low = 0.9;
    expect_invalid([&] { select_trap_move(candidates, 1.0, bad); }, "inverted confidence thresholds must be rejected");
    expect_invalid(
        [&] { select_trap_move(std::vector<TrapCandidateInput>{candidate("x", 0.0, {{1.0, 0.5}})}, 1.0, weights); },
        "probabilities not summing to one must be rejected");
    expect_invalid(
        [&] { select_trap_move(std::vector<TrapCandidateInput>{candidate("x", std::nan(""), {})}, 1.0, weights); },
        "NaN evaluation must be rejected");
}

// {
//   責務: [test_orientation: 先後反転で評価の符号が揃い、2回反転で元に戻ることを検証する],
//   処理: [1: 後手番では基礎評価と応手評価の符号が反転することを見る] [2: 先手番では変わらないことを見る] [3: 2回反転で元に戻ることを見る],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れればruntime_error]
// }
void test_orientation() {
    const auto stored = fixture_solid_and_trap();
    const auto white = orient_candidates(stored, false);
    require(near(white[0].robust_value, -1.0) && near(white[1].replies[0].value, -1.5),
            "white mover negates stored black-perspective values");
    require(near(white[1].replies[0].probability, 0.8), "orientation keeps probabilities");

    const auto black = orient_candidates(stored, true);
    require(near(black[0].robust_value, 1.0) && near(black[1].robust_value, 0.9), "black mover keeps stored values");

    const auto back = orient_candidates(white, false);
    require(near(back[1].robust_value, 0.9) && near(back[1].replies[1].value, 0.6),
            "orientation applied twice returns the original values");
}

// {
//   責務: [test_weight_update: 重み更新の対局数不足・刻み・範囲・不正入力を検証する],
//   処理: [1: 対局数不足では変わらないことを見る] [2: 利得不足と失敗率超過で重みが動くことを見る] [3: 上限で頭打ちになることを見る] [4: 不正な入力を拒否することを見る],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が崩れればruntime_error]
// }
void test_weight_update() {
    const auto current = weights_fixture();
    TrapTuningConfig config;
    config.learning_rate = 0.1;
    config.min_samples = 100;
    config.target_exploit_gain = 0.0;
    config.target_failure_rate = 0.1;
    config.exploit_weight_min = 0.0;
    config.exploit_weight_max = 4.0;
    config.downside_weight_min = 0.0;
    config.downside_weight_max = 4.0;

    // 対局数が 100 未満なら値は変えない。
    const auto few = update_trap_weights(current, TrapLeagueStats{50, 0.2, 0.0}, config);
    require(near(few.exploit_weight, 1.0) && near(few.downside_weight, 1.0), "too few samples keep the weights");

    // 利得 0.3（目標 0.0）、失敗率 0.05（目標 0.1）では、相手利用が 1.0 + 0.1 * 0.35 = 1.035 になり、罰則が 1.0 - 0.005 = 0.995 になる。
    const auto moved = update_trap_weights(current, TrapLeagueStats{200, 0.3, 0.05}, config);
    require(near(moved.exploit_weight, 1.035) && near(moved.downside_weight, 0.995),
            "weights move by the learning rate");
    // 失敗率 0.05（目標 0.1）では、許容上限が 0.5 + 0.1 * 0.05 = 0.505 に広がり、閾値が 0.1 * (-0.05) = -0.005 だけ動く。
    require(near(moved.max_robust_drop, 0.505) && near(moved.confidence_low, 0.295) &&
                near(moved.confidence_high, 0.695),
            "drop limit and thresholds move with the failure rate");

    // 失敗率が目標を超えると、相手利用は下がり罰則は上がる。
    const auto failing = update_trap_weights(current, TrapLeagueStats{200, 0.0, 0.5}, config);
    require(failing.exploit_weight < current.exploit_weight && failing.downside_weight > current.downside_weight,
            "high failure weakens the trap and raises the penalty");

    // 上限を超える更新は上限に収める。
    TrapWeights high = current;
    high.exploit_weight = 3.99;
    const auto capped = update_trap_weights(high, TrapLeagueStats{200, 10.0, 0.0}, config);
    require(near(capped.exploit_weight, 4.0), "exploit weight is capped at the maximum");

    // 失敗率が目標を超えると、許容上限は狭まり、信頼度の閾値は上がる。
    require(failing.max_robust_drop < current.max_robust_drop && failing.confidence_low > current.confidence_low &&
                failing.confidence_high > current.confidence_high,
            "high failure tightens the drop limit and raises the thresholds");
    require(near(failing.max_robust_drop, 0.46) && near(failing.confidence_low, 0.34) &&
                near(failing.confidence_high, 0.74),
            "the drop limit and thresholds follow the learning rate");

    // 閾値と許容上限は範囲内に収め、閾値の順序は崩さない。
    TrapTuningConfig narrow = config;
    narrow.max_robust_drop_max = 0.48;
    narrow.confidence_max = 0.72;
    const auto bounded = update_trap_weights(current, TrapLeagueStats{200, 0.0, 0.5}, narrow);
    require(near(bounded.max_robust_drop, 0.46) && near(bounded.confidence_high, 0.72) &&
                bounded.confidence_low <= bounded.confidence_high,
            "drop limit and thresholds stay within their bounds");
    TrapTuningConfig narrow_drop = config;
    narrow_drop.max_robust_drop_max = 0.45;
    const auto capped_drop = update_trap_weights(current, TrapLeagueStats{200, 0.0, 0.0}, narrow_drop);
    require(near(capped_drop.max_robust_drop, 0.45), "drop limit is capped at its maximum");
    expect_invalid(
        [&] {
            update_trap_weights(current, TrapLeagueStats{200, 0.0, 0.0},
                                TrapTuningConfig{.max_robust_drop_min = 1.0, .max_robust_drop_max = 0.5});
        },
        "inverted drop limit bounds must be rejected");
    expect_invalid([&] { update_trap_weights(current, TrapLeagueStats{200, 0.0, 1.5}, config); },
                   "failure rate above one must be rejected");
    expect_invalid([&] { update_trap_weights(current, TrapLeagueStats{200, std::nan(""), 0.0}, config); },
                   "NaN gain must be rejected");
    TrapTuningConfig inverted = config;
    inverted.exploit_weight_min = 5.0;
    expect_invalid([&] { update_trap_weights(current, TrapLeagueStats{200, 0.0, 0.0}, inverted); },
                   "inverted weight range must be rejected");
    TrapWeights negative = current;
    negative.exploit_weight = -1.0;
    expect_invalid([&] { update_trap_weights(negative, TrapLeagueStats{200, 0.0, 0.0}, config); },
                   "negative exploit weight must be rejected");
}

// {
//   責務: [expect_runtime_error: 関数が runtime_error を送出することを確かめる],
//   処理: [1: 関数を実行する] [2: runtime_error なら成功とする] [3: それ以外は失敗とする],
//   引数: [action: 実行する処理] [message: 失敗時の理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [送出されなければruntime_error]
// }
void expect_runtime_error(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [test_opponent_model: 相手応手分布の予測・信頼度・checkpoint の保存と復元・不正入力の拒否を検証する],
//   処理: [1: 観測なしの一様分布と信頼度0を確かめる] [2: 局面と全体の観測から確率と信頼度を確かめる] [3: 合法手外の観測を無視する] [4: checkpoint の往復と不正文書を確かめる] [5: 不正な入力を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と異なればruntime_error]
// }
void test_opponent_model() {
    using kadoka::trap_mouse::deserialize_opponent_model;
    using kadoka::trap_mouse::OpponentModel;
    using kadoka::trap_mouse::OpponentModelConfig;
    using kadoka::trap_mouse::serialize_opponent_model;

    const std::vector<std::string> legal{"a", "b"};

    // 観測がなければ一様分布で、信頼度は0になる。
    OpponentModel empty;
    const auto blank = empty.predict("p", legal);
    require(near(blank.probabilities[0], 0.5) && near(blank.probabilities[1], 0.5),
            "no observations give a uniform prior");
    require(near(blank.confidence, 0.0) && blank.observations == 0, "no observations give zero confidence");

    // 局面で a を3件、b を1件観測する。全体も同じ観測なので、事前分布は (a 0.6667, b 0.3333)。
    // 局面の観測は 4 件で、信頼度は 4 / (4 + 20) になる。
    OpponentModel model;
    model.observe("p", "a", 3);
    model.observe("p", "b");
    require(model.total_observations() == 4, "total observations count every observed reply");
    const auto learned = model.predict("p", legal);
    require(near(learned.probabilities[0], (3.0 + 2.0 * (4.0 / 6.0)) / 6.0) &&
                near(learned.probabilities[1], (1.0 + 2.0 * (2.0 / 6.0)) / 6.0),
            "position counts are blended with the general prior");
    require(near(learned.probabilities[0] + learned.probabilities[1], 1.0), "prediction sums to one");
    require(near(learned.confidence, 4.0 / 24.0) && learned.observations == 4, "confidence grows with observations");

    // 別の局面は観測を持たず、全体の分布だけを使う。
    const auto other = model.predict("q", legal);
    require(other.observations == 0 && near(other.confidence, 0.0), "other positions have no position confidence");
    require(near(other.probabilities[0], 4.0 / 6.0), "other positions use the general distribution");

    // 合法手に無い応手の観測は、予測にも信頼度にも入らない。
    OpponentModel filtered;
    filtered.observe("p", "x", 5);
    const auto ignored = filtered.predict("p", legal);
    require(near(ignored.probabilities[0], 0.5) && ignored.observations == 0,
            "observations outside the legal replies are ignored");

    // checkpoint は往復で同じ予測を返し、同じ学習状態からは同じ文書になる。
    const std::string saved = serialize_opponent_model(model);
    require(saved.rfind("kadoka.trap_mouse.opponent_model.v1\n", 0) == 0, "checkpoint starts with its version header");
    const OpponentModel restored = deserialize_opponent_model(saved);
    const auto restored_prediction = restored.predict("p", legal);
    require(near(restored_prediction.probabilities[0], learned.probabilities[0]) &&
                near(restored_prediction.confidence, learned.confidence),
            "checkpoint round trip keeps the prediction");
    require(serialize_opponent_model(restored) == saved, "checkpoint output is deterministic");

    expect_runtime_error([] { (void)deserialize_opponent_model("wrong.header\nC\t2\t20\n"); },
                         "wrong header must be rejected");
    expect_runtime_error([] { (void)deserialize_opponent_model("kadoka.trap_mouse.opponent_model.v1\nC\t2\t20"); },
                         "checkpoint without final LF must be rejected");
    expect_runtime_error(
        [] { (void)deserialize_opponent_model("kadoka.trap_mouse.opponent_model.v1\nC\t2\t20\nO\tp\ta\tx\n"); },
        "non-numeric count must be rejected");

    // 不正な入力は invalid_argument で拒否する。
    expect_invalid([] { (void)OpponentModel(OpponentModelConfig{0.0, 20.0}); }, "zero prior strength must be rejected");
    expect_invalid([] { (void)OpponentModel(OpponentModelConfig{2.0, -1.0}); },
                   "negative confidence scale must be rejected");
    expect_invalid(
        [] {
            OpponentModel bad;
            bad.observe("", "a");
        },
        "empty position key must be rejected");
    expect_invalid(
        [] {
            OpponentModel bad;
            bad.observe("p\t", "a");
        },
        "tab in position key must be rejected");
    expect_invalid(
        [] {
            OpponentModel bad;
            bad.observe("p", "a", 0);
        },
        "zero observation count must be rejected");
    expect_invalid([&] { (void)empty.predict("p", std::vector<std::string>{}); },
                   "empty legal replies must be rejected");
    expect_invalid([&] { (void)empty.predict("p", std::vector<std::string>{"a", "a"}); },
                   "duplicate legal replies must be rejected");
}

// {
//   責務: [test_league: リーグ対局の罠の集計・公式個体の登録と設定差による ID の違い・不正入力の拒否を検証する],
//   処理: [1: 罠を採用した対局だけを集計することを確かめる] [2: 採用0件と不正な記録を確かめる] [3: 公式個体の登録と重複・不正値の拒否を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と異なればruntime_error]
// }
void test_league() {
    using kadoka::best::ParticipantRegistry;
    using kadoka::trap_mouse::aggregate_trap_league_stats;
    using kadoka::trap_mouse::register_trap_mouse;
    using kadoka::trap_mouse::TrapMatchRecord;
    using kadoka::trap_mouse::TrapMouseManifest;

    // 罠を採用した2局（利得 0.2 と -0.4、失敗1局）だけを数える。採用しなかった局は入らない。
    const std::vector<TrapMatchRecord> records = {
        {true, false, 0.2}, {true, true, -0.4}, {false, false, 0.5}, {false, false, -1.0}};
    const auto stats = aggregate_trap_league_stats(records);
    require(stats.sample_count == 2 && near(stats.mean_exploit_gain, -0.1) && near(stats.trap_failure_rate, 0.5),
            "league stats count only the matches where the trap was used");
    const auto none = aggregate_trap_league_stats(std::vector<TrapMatchRecord>{{false, false, 0.3}});
    require(none.sample_count == 0 && near(none.mean_exploit_gain, 0.0) && near(none.trap_failure_rate, 0.0),
            "no trap matches give an empty stats record");
    expect_invalid([] { (void)aggregate_trap_league_stats(std::vector<TrapMatchRecord>{{true, false, std::nan("")}}); },
                   "NaN realized gain must be rejected");
    expect_invalid([] { (void)aggregate_trap_league_stats(std::vector<TrapMatchRecord>{{false, true, 0.0}}); },
                   "failure without a used trap must be rejected");

    // 公式個体は AI Pool に1件登録され、同じ設定の再登録は重複として拒否する。
    TrapMouseManifest manifest;
    manifest.model_version = "stage2";
    manifest.orchestrator_config_hash = "sha256:" + std::string(64, 'a');
    manifest.time_control_config_hash = "sha256:" + std::string(64, 'b');
    ParticipantRegistry pool;
    const auto id = register_trap_mouse(pool, manifest);
    const auto* registered = pool.find(id);
    require(registered != nullptr && registered->family == "trap_mouse",
            "official trap mouse is registered in the pool");
    expect_invalid([&] { register_trap_mouse(pool, manifest); }, "duplicate official trap mouse must be rejected");

    // 罠の設定が変われば、別の個体 ID になる。
    TrapMouseManifest tuned = manifest;
    tuned.weights.max_robust_drop = 0.25;
    require(register_trap_mouse(pool, tuned).value != id.value, "a changed trap setting gives another participant");

    TrapMouseManifest blank = manifest;
    blank.model_version = "";
    expect_invalid([&] { register_trap_mouse(pool, blank); }, "empty model version must be rejected");
}

// {
//   責務: [test_pipeline: 基礎エンジンの候補と相手予測を罠の選択へ渡す一連の処理と、先後の揃えを検証する],
//   処理: [1: 予測の分布と評価の組み合わせを確かめる] [2: 信頼度に応じて罠と取消が選ばれることを確かめる] [3: 後手番で同じ結果になることを確かめる] [4: 空の候補と不正な入力を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と異なればruntime_error]
// }
void test_pipeline() {
    using kadoka::trap_mouse::choose_trap_move;
    using kadoka::trap_mouse::make_reply_distribution;
    using kadoka::trap_mouse::OpponentModel;
    using kadoka::trap_mouse::TrapMoveRequest;

    // 相手予測の確率を評価と組み合わせる。
    OpponentModel model;
    model.observe("p", "a", 3);
    model.observe("p", "b", 1);
    const std::vector<std::string> legal{"a", "b"};
    const auto prediction = model.predict("p", legal);
    const std::vector<double> values{0.9, 0.6};
    const auto replies = make_reply_distribution(prediction, values);
    require(replies.size() == 2 && near(replies[0].value, 0.9) &&
                near(replies[1].probability, prediction.probabilities[1]),
            "reply distribution pairs values with predicted probabilities");
    expect_invalid([&] { (void)make_reply_distribution(prediction, std::vector<double>{0.9}); },
                   "value count mismatch must be rejected");
    expect_invalid([&] { (void)make_reply_distribution(prediction, std::vector<double>{0.9, std::nan("")}); },
                   "NaN reply value must be rejected");

    // a は基礎評価が最大だが、応手が悪い。b は基礎評価が少し低いが、相手が必ず最善を指す形ではない。
    // 候補 c は詰み誘発なので除外される。
    const std::vector<TrapCandidateInput> lines = {
        {"a", 1.0, {{0.9, 0.5}, {0.6, 0.5}}, false, false},
        {"b", 0.9, {{1.0, 1.0}}, false, false},
        {"c", 1.2, {{1.0, 1.0}}, true, false},
    };
    TrapMoveRequest request;
    request.base_lines = lines;
    request.mover_is_black = true;
    request.model_confidence = 1.0;
    const auto trapped = choose_trap_move(request);
    require(trapped.candidates.size() == 2, "forced-loss lines are removed before the choice");
    require(trapped.decision.index.has_value() && trapped.candidates[*trapped.decision.index].move_id == "b" &&
                trapped.decision.is_trap,
            "a confident model chooses the trap move");

    // 信頼度が0なら罠を取り消し、baseline（a）へ戻す。
    request.model_confidence = 0.0;
    const auto cancelled = choose_trap_move(request);
    require(cancelled.decision.index.has_value() && cancelled.candidates[*cancelled.decision.index].move_id == "a" &&
                !cancelled.decision.is_trap,
            "an unconfident model returns to the baseline");

    // 後手番では保存時の視点を反転して同じ判断になる。
    std::vector<TrapCandidateInput> saved = lines;
    for (TrapCandidateInput& line : saved) {
        line.robust_value = -line.robust_value;
        for (ReplyEvaluation& reply : line.replies)
            reply.value = -reply.value;
    }
    TrapMoveRequest white = request;
    white.base_lines = saved;
    white.mover_is_black = false;
    white.model_confidence = 1.0;
    const auto mirrored = choose_trap_move(white);
    require(mirrored.decision.index.has_value() && mirrored.candidates[*mirrored.decision.index].move_id == "b",
            "saved values are oriented to the mover before the choice");

    // 候補が無い時は選べる手が無い。
    TrapMoveRequest empty;
    const auto none = choose_trap_move(empty);
    require(!none.decision.index.has_value() && none.candidates.empty(), "no candidates give no move");

    // 根の評価と予測から候補を作り、先後の両方で同じ判断になることを確かめる。
    using kadoka::trap_mouse::make_trap_candidates;
    using kadoka::trap_mouse::RootCandidateSource;
    const std::vector<RootCandidateSource> roots = {
        {"a", 1.0, {0.9, 0.6}, prediction, false, false},
        {"b", 0.9, {1.0, 1.0}, model.predict("p", legal), false, false},
        {"c", 1.2, {1.0, 1.0}, model.predict("p", legal), true, false},
    };
    const auto black_lines = make_trap_candidates(roots, true);
    TrapMoveRequest from_roots;
    from_roots.base_lines = black_lines;
    from_roots.mover_is_black = true;
    from_roots.model_confidence = 1.0;
    const auto black_choice = choose_trap_move(from_roots);
    require(black_choice.decision.index.has_value() &&
                black_choice.candidates[*black_choice.decision.index].move_id == "b",
            "root candidates choose the trap move for a black mover");

    // 後手番では符号を反転して保存し、choose_trap_move で手番側へ戻すので、同じ基礎評価に戻る。
    const auto white_lines = make_trap_candidates(roots, false);
    require(near(white_lines[0].robust_value, -1.0) && near(white_lines[0].replies[0].value, -0.9),
            "white mover values are stored in the black viewpoint");
    TrapMoveRequest from_white = from_roots;
    from_white.base_lines = white_lines;
    from_white.mover_is_black = false;
    const auto white_choice = choose_trap_move(from_white);
    require(white_choice.decision.index.has_value() &&
                white_choice.candidates[*white_choice.decision.index].move_id == "b" &&
                near(white_choice.candidates[0].robust_value, 1.0),
            "root candidates choose the same trap move for a white mover");

    // 終局（応手も予測も空）は応手分布が空になる。個数の不一致と非有限の評価は拒否する。
    const std::vector<RootCandidateSource> terminal = {
        {"t", 0.5, {}, kadoka::trap_mouse::OpponentPrediction{}, false, false}};
    require(make_trap_candidates(terminal, true)[0].replies.empty(), "a terminal root has no replies");
    expect_invalid(
        [&] {
            (void)make_trap_candidates(std::vector<RootCandidateSource>{{"x", 0.0, {0.1}, prediction, false, false}},
                                       true);
        },
        "reply value count mismatch must be rejected");
    expect_invalid(
        [&] {
            (void)make_trap_candidates(std::vector<RootCandidateSource>{{"x", std::nan(""), {}, {}, false, false}},
                                       true);
        },
        "NaN base value must be rejected");
}

} // namespace

// {
//   責務: [test_league_ingestion: リーグ対局の罠の結果の収集と、棋譜からの観測の投入を固定の結果で検証する],
//   処理: [1: 採用なしと採用の記録（利得・失敗）を確かめる] [2: 不正な入力の拒否を確かめる] [3: 収集した記録の集計を確かめる] [4: 棋譜の観測の投入と、拒否時に元が変わらないことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待が外れたらruntime_error]
// }
void test_league_ingestion() {
    using kadoka::trap_mouse::aggregate_trap_league_stats;
    using kadoka::trap_mouse::collect_trap_match_record;
    using kadoka::trap_mouse::ingest_kifu_observations;
    using kadoka::trap_mouse::KifuReplyObservation;
    using kadoka::trap_mouse::OpponentModel;
    using kadoka::trap_mouse::TrapDecision;
    using kadoka::trap_mouse::TrapMatchRecord;

    // 基礎評価 A=1.0（baseline）、B=0.9（罠の候補）。
    const std::vector<TrapCandidateInput> candidates = {candidate("A", 1.0, {}), candidate("B", 0.9, {})};
    TrapDecision trap;
    trap.index = 1;
    trap.is_trap = true;
    TrapDecision baseline_choice;
    baseline_choice.index = 0;
    baseline_choice.is_trap = false;

    // 採用なしは利得0で、失敗にしない。
    const TrapMatchRecord none = collect_trap_match_record(candidates, baseline_choice, -7.0);
    require(!none.trap_used && !none.trap_failed && near(none.realized_gain, 0.0),
            "a non-trap game must record no adoption");

    // 罠の実現評価 0.6 は baseline 1.0 より低いので失敗、1.3 は成功。
    const TrapMatchRecord failed = collect_trap_match_record(candidates, trap, 0.6);
    require(failed.trap_used && failed.trap_failed && near(failed.realized_gain, -0.4),
            "a trap below the baseline must count as a failure with the gain from the baseline");
    const TrapMatchRecord won = collect_trap_match_record(candidates, trap, 1.3);
    require(won.trap_used && !won.trap_failed && near(won.realized_gain, 0.3),
            "a trap above the baseline must not count as a failure");

    // 不正な入力は拒否する。
    expect_invalid([&] { (void)collect_trap_match_record(candidates, trap, std::nan("")); },
                   "non-finite realized value must be rejected");
    TrapDecision out_of_range = trap;
    out_of_range.index = 5;
    expect_invalid([&] { (void)collect_trap_match_record(candidates, out_of_range, 0.5); },
                   "out of range trap index must be rejected");
    expect_invalid([&] { (void)collect_trap_match_record({}, trap, 0.5); },
                   "empty candidates must be rejected for a trap");

    // 採用した2局（利得 -0.4 と 0.3）だけが集計に入る。
    const std::vector<TrapMatchRecord> games = {none, failed, won};
    const auto stats = aggregate_trap_league_stats(games);
    require(stats.sample_count == 2 && near(stats.trap_failure_rate, 0.5) && near(stats.mean_exploit_gain, -0.05),
            "aggregation must count only the adopted games");

    // 棋譜の観測を投入する。
    OpponentModel model;
    const std::vector<KifuReplyObservation> kifu = {{"p", "a"}, {"p", "a"}, {"p", "b"}};
    require(ingest_kifu_observations(model, kifu) == 3 && model.total_observations() == 3,
            "every kifu observation must be ingested");
    const std::vector<std::string> legal = {"a", "b"};
    require(model.predict("p", legal).observations == 3, "ingested observations must reach the prediction");

    // 不正な観測が混じると、全体を拒否して元の予測器を変えない。
    const std::vector<KifuReplyObservation> broken = {{"p", "a"}, {"", "b"}};
    expect_invalid([&] { (void)ingest_kifu_observations(model, broken); },
                   "an invalid kifu observation must be rejected");
    require(model.total_observations() == 3, "a rejected ingestion must leave the model unchanged");
}

// {
//   責務: [test_holdout: held-out の分割と予測精度の評価、事前強さの選択を固定の標本で検証する],
//   処理: [1: 決定的な分割と不正な間隔の拒否を確かめる] [2: 実際の応手の確率の負の対数と一致・信頼度を確かめる] [3: 不正な標本と空の入力の拒否を確かめる] [4: 事前強さの選択が候補の中で損失最小のものになることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待が外れたらruntime_error]
// }
void test_holdout() {
    using kadoka::trap_mouse::evaluate_holdout_prediction;
    using kadoka::trap_mouse::HeldoutReply;
    using kadoka::trap_mouse::is_holdout_sample;
    using kadoka::trap_mouse::KifuReplyObservation;
    using kadoka::trap_mouse::OpponentModel;
    using kadoka::trap_mouse::OpponentModelConfig;
    using kadoka::trap_mouse::select_prior_strength;

    // 5件に1件を held-out にする（0, 5 が held-out）。
    require(is_holdout_sample(0, 5) && !is_holdout_sample(1, 5) && is_holdout_sample(5, 5),
            "every fifth sample must be held out");
    expect_invalid([] { (void)is_holdout_sample(0, 0); }, "a zero holdout interval must be rejected");

    OpponentModel model;
    model.observe("p", "a", 3);
    model.observe("p", "b");
    const std::vector<std::string> legal = {"a", "b"};
    const auto prediction = model.predict("p", legal);

    const std::vector<HeldoutReply> heldout = {{"p", legal, "a"}, {"p", legal, "b"}};
    const auto score = evaluate_holdout_prediction(model, heldout);
    const double expected_loss = (-std::log(prediction.probabilities[0]) - std::log(prediction.probabilities[1])) / 2.0;
    require(score.count == 2 && near(score.mean_log_loss, expected_loss),
            "held-out loss must be the mean negative log probability of the actual replies");
    require(near(score.top1_accuracy, 0.5), "top-1 accuracy must count only the matching most likely reply");
    require(near(score.mean_confidence, prediction.confidence), "mean confidence must follow the prediction");
    require(evaluate_holdout_prediction(model, std::span<const HeldoutReply>{}).count == 0,
            "an empty held-out set must score zero samples");

    // 合法応手に無い実際の応手と、合法応手が空の標本は拒否する。
    const std::vector<HeldoutReply> outside = {{"p", legal, "z"}};
    expect_invalid([&] { (void)evaluate_holdout_prediction(model, outside); },
                   "an actual reply outside the legal replies must be rejected");
    const std::vector<HeldoutReply> no_legal = {{"p", {}, "a"}};
    expect_invalid([&] { (void)evaluate_holdout_prediction(model, no_legal); },
                   "a sample without legal replies must be rejected");

    // 事前強さの選択は候補の中で held-out の損失が最小のものを返す。
    const std::vector<KifuReplyObservation> training = {{"p", "a"}, {"p", "a"}, {"p", "a"}, {"p", "b"}};
    const std::vector<double> candidates = {0.5, 2.0, 8.0};
    const OpponentModelConfig chosen = select_prior_strength(OpponentModelConfig{}, training, heldout, candidates);
    double best_loss = 0.0;
    bool best_found = false;
    for (const double candidate : candidates) {
        OpponentModelConfig config;
        config.prior_strength = candidate;
        OpponentModel tuned(config);
        for (const auto& observation : training)
            tuned.observe(observation.position_key, observation.reply_id, 1);
        const double loss = evaluate_holdout_prediction(tuned, heldout).mean_log_loss;
        if (!best_found || loss < best_loss) {
            best_loss = loss;
            best_found = true;
        }
    }
    OpponentModel check(chosen);
    for (const auto& observation : training)
        check.observe(observation.position_key, observation.reply_id, 1);
    require(near(evaluate_holdout_prediction(check, heldout).mean_log_loss, best_loss),
            "the selected prior strength must have the lowest held-out loss");
    require(chosen.prior_strength == 0.5 || chosen.prior_strength == 2.0 || chosen.prior_strength == 8.0,
            "the selected prior strength must come from the candidates");
    expect_invalid([&] { (void)select_prior_strength(OpponentModelConfig{}, training, heldout, {}); },
                   "empty prior strength candidates must be rejected");
    expect_invalid([&] { (void)select_prior_strength(OpponentModelConfig{}, training, {}, candidates); },
                   "an empty held-out set must be rejected");
}

int main() {
    try {
        test_generation();
        test_selection();
        test_orientation();
        test_weight_update();
        test_opponent_model();
        test_league();
        test_league_ingestion();
        test_holdout();
        test_pipeline();
    } catch (const std::exception& error) {
        std::cerr << "trap_mouse_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "trap_mouse_test passed\n";
    return 0;
}
