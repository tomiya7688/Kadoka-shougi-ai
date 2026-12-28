#include "kadoka/json/json_document.hpp"
#include "kadoka/position.hpp"
#include "kadoka/risk_search/risk_search_strategy.hpp"
#include "kadoka/specialty/decision_key.hpp"
#include "kadoka/specialty/fear_components.hpp"
#include "kadoka/specialty/fear_horizon.hpp"
#include "kadoka/specialty/fear_ordering.hpp"
#include "kadoka/specialty/fear_state.hpp"
#include "kadoka/specialty/fear_transform.hpp"
#include "kadoka/specialty/flow_objective.hpp"
#include "kadoka/specialty/flow_state.hpp"
#include "kadoka/specialty/objective.hpp"
#include "kadoka/specialty/objective_runner.hpp"
#include "kadoka/specialty/panic_controller.hpp"
#include "kadoka/specialty/piece_symmetry_objective.hpp"
#include "kadoka/specialty/scariest_response.hpp"
#include "kadoka/specialty/score_fusion_adapter.hpp"
#include "kadoka/specialty/specialty_config.hpp"
#include "kadoka/specialty/telemetry.hpp"
#include "kadoka/types.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::risk_search::CvarStrategy;
using kadoka::risk_search::WorstCaseStrategy;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;
using kadoka::specialty::CandidateContext;
using kadoka::specialty::CandidateEvaluation;
using kadoka::specialty::canonical_decision_key;
using kadoka::specialty::catastrophe_penalty;
using kadoka::specialty::DecisionKey;
using kadoka::specialty::EpisodeState;
using kadoka::specialty::escape_value;
using kadoka::specialty::evaluate_candidates;
using kadoka::specialty::EvaluationStatus;
using kadoka::specialty::fear_adjusted_score;
using kadoka::specialty::fear_from_risk;
using kadoka::specialty::fear_horizon_extensions;
using kadoka::specialty::fear_ordering;
using kadoka::specialty::fear_state_v0;
using kadoka::specialty::FearState;
using kadoka::specialty::FearStateParams;
using kadoka::specialty::FlowObjective;
using kadoka::specialty::FlowStateV0;
using kadoka::specialty::kFearHorizonExtensionPlies;
using kadoka::specialty::make_decision_key;
using kadoka::specialty::Metric;
using kadoka::specialty::neutral_objective_result;
using kadoka::specialty::ObjectiveResult;
using kadoka::specialty::OpponentReplyFeatures;
using kadoka::specialty::panic_controller_v0;
using kadoka::specialty::PanicPolicy;
using kadoka::specialty::PieceSymmetryObjective;
using kadoka::specialty::scariest_response;
using kadoka::specialty::ScariestResponse;
using kadoka::specialty::SpecialtyConfig;
using kadoka::specialty::SpecialtyObjective;
using kadoka::specialty::SpecialtyPreset;
using kadoka::specialty::TelemetryRecord;
using kadoka::specialty::unknown_fear;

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
//   責務: [expect_throws: 関数が invalid_argument を送出することを確かめる],
//   処理: [1: 関数を実行する] [2: invalid_argument が出なければ失敗にする],
//   引数: [action: 実行する関数] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [送出されなければruntime_error]
// }
template <typename Action> void expect_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [move_of: 筋と段で指定した移動の指し手を作る],
//   処理: [1: 移動元と移動先を作る],
//   引数: [from_file] [from_rank] [to_file] [to_rank]: 盤上の座標（1..9）,
//   戻り値: [move: 通常の指し手],
//   副作用: [なし],
//   エラー: [なし]
// }
Move move_of(int from_file, int from_rank, int to_file, int to_rank) {
    Move move;
    move.from = Square{static_cast<std::uint8_t>(from_file), static_cast<std::uint8_t>(from_rank)};
    move.to = Square{static_cast<std::uint8_t>(to_file), static_cast<std::uint8_t>(to_rank)};
    return move;
}

// {
//   責務: [NoopEpisode: 状態を持たない対局状態（stateless な評価の入力に使う）],
//   処理: [1: 遷移と開始を無視する],
//   フィールド: [なし],
//   副作用: [なし],
//   エラー: [なし]
// }
class NoopEpisode final : public EpisodeState {
  public:
    void on_game_start(const Position&) override {}
    void on_transition(const Position&, Move, const Position&) override {}
};

// {
//   責務: [candidate_after: 初期局面から1手進めた候補の文脈を作る],
//   処理: [1: 初期局面を作る] [2: 指し手で進めた局面を after に入れる],
//   引数: [move: 指し手],
//   戻り値: [context: 候補の文脈（before は与えた局面を指す）],
//   副作用: [なし],
//   エラー: [不正な手は Position 側の例外]
// }
CandidateContext candidate_after(const Position& before, const Move& move) {
    CandidateContext context;
    context.before = &before;
    context.move = move;
    context.after = before.after_move(move);
    return context;
}

// {
//   責務: [test_result_range_is_enforced: ObjectiveResult の範囲外と NaN を例外にすることを検証する],
//   処理: [1: 境界値は通ることを確かめる] [2: 範囲外・NaN・Infを拒否することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_result_range_is_enforced() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    kadoka::specialty::validate_objective_result(ObjectiveResult{-1.0, 0.0, {}});
    kadoka::specialty::validate_objective_result(ObjectiveResult{1.0, 1.0, {Metric{"x", -2.5}}});

    expect_throws([&] { kadoka::specialty::validate_objective_result(ObjectiveResult{1.5, 0.5, {}}); },
                  "score above 1 must throw");
    expect_throws([&] { kadoka::specialty::validate_objective_result(ObjectiveResult{-1.01, 0.5, {}}); },
                  "score below -1 must throw");
    expect_throws([&] { kadoka::specialty::validate_objective_result(ObjectiveResult{nan, 0.5, {}}); },
                  "NaN score must throw");
    expect_throws([&] { kadoka::specialty::validate_objective_result(ObjectiveResult{inf, 0.5, {}}); },
                  "Inf score must throw");
    expect_throws([&] { kadoka::specialty::validate_objective_result(ObjectiveResult{0.0, 1.1, {}}); },
                  "confidence above 1 must throw");
    expect_throws([&] { kadoka::specialty::validate_objective_result(ObjectiveResult{0.0, -0.1, {}}); },
                  "negative confidence must throw");
    expect_throws([&] { kadoka::specialty::validate_objective_result(ObjectiveResult{0.0, nan, {}}); },
                  "NaN confidence must throw");
    expect_throws([&] { kadoka::specialty::validate_objective_result(ObjectiveResult{0.0, 1.0, {Metric{"x", nan}}}); },
                  "NaN metric must throw");
    expect_throws([&] { kadoka::specialty::validate_objective_result(ObjectiveResult{0.0, 1.0, {Metric{"", 1.0}}}); },
                  "empty metric key must throw");
}

// {
//   責務: [expect_near: 2つの実数が許容誤差内で一致することを確かめる],
//   処理: [1: 差の絶対値が許容誤差以下か確かめる],
//   引数: [actual: 実際の値] [expected: 期待値] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [一致しなければruntime_error]
// }
void expect_near(const double actual, const double expected, const std::string& message) {
    require(std::fabs(actual - expected) <= 1e-9, message);
}

// {
//   責務: [make_config: 指定の preset と weight を持つ Specialty 設定を作る],
//   処理: [1: objective_id と版を既定値で作る] [2: preset と weight を入れる],
//   引数: [preset: 合成方法] [weight: 合成時の重み],
//   戻り値: [config: 設定],
//   副作用: [なし],
//   エラー: [なし]
// }
SpecialtyConfig make_config(const SpecialtyPreset preset, const double weight) {
    SpecialtyConfig config;
    config.objective_id = "test_objective";
    config.preset = preset;
    config.weight = weight;
    return config;
}

// {
//   責務: [test_score_fusion_adapter: 最終スコアの Pure・Integrated 合成、基準欠損、正規化の範囲、不正入力を検証する],
//   処理: [1: Pure は基準 cp に影響されず specialty の score になることを確かめる] [2: Integrated は基準と specialty を加重平均することを確かめる]
//         [3: 基準が無ければ specialty だけになることを確かめる] [4: 基準 cp は ±1 に正規化されることを確かめる] [5: NaN の score を拒否することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_score_fusion_adapter() {
    const Position start = Position::startpos();
    const Move move = move_of(5, 7, 5, 6);
    const double nan = std::numeric_limits<double>::quiet_NaN();

    // Pure: 基準 cp 5000 があっても基準の重みは0なので、specialty の score が最終値になる
    CandidateContext pure_context = candidate_after(start, move);
    pure_context.base_score_cp = 5000;
    const auto pure = kadoka::specialty::final_score(pure_context, ObjectiveResult{0.5, 1.0, {}},
                                                     make_config(SpecialtyPreset::Pure, 1.0));
    require(pure.has_value(), "pure final score must exist");
    expect_near(*pure, 0.5, "pure final score must equal specialty score");

    // Integrated: 基準 0（正規化 0）と specialty 1.0 を等しい重みで平均すると 0.5 になる
    CandidateContext zero_context = candidate_after(start, move);
    zero_context.base_score_cp = 0;
    const auto integrated = kadoka::specialty::final_score(zero_context, ObjectiveResult{1.0, 1.0, {}},
                                                           make_config(SpecialtyPreset::Integrated, 1.0));
    require(integrated.has_value(), "integrated final score must exist");
    expect_near(*integrated, 0.5, "integrated final score must average base and specialty");

    // 基準評価が無ければ基準成分は欠損になり、specialty だけの値になる
    CandidateContext missing_context = candidate_after(start, move);
    const auto missing = kadoka::specialty::final_score(missing_context, ObjectiveResult{0.3, 1.0, {}},
                                                        make_config(SpecialtyPreset::Integrated, 1.0));
    require(missing.has_value(), "final score without base must exist");
    expect_near(*missing, 0.3, "missing base must leave only specialty score");

    // 基準 cp 100000 は ±1000cp を超えるので正規化して 1.0 に収まり、平均は 0.5 になる
    CandidateContext clamped_context = candidate_after(start, move);
    clamped_context.base_score_cp = 100000;
    const auto clamped = kadoka::specialty::final_score(clamped_context, ObjectiveResult{0.0, 1.0, {}},
                                                        make_config(SpecialtyPreset::Integrated, 1.0));
    require(clamped.has_value(), "clamped final score must exist");
    expect_near(*clamped, 0.5, "base cp beyond the scale must be clamped to 1");

    // 不正な specialty の score（NaN）は invalid_argument
    expect_throws(
        [&] {
            kadoka::specialty::final_score(zero_context, ObjectiveResult{nan, 1.0, {}},
                                           make_config(SpecialtyPreset::Integrated, 1.0));
        },
        "NaN specialty score must throw");
}

// {
//   責務: [test_config_parse_and_hash: 設定の解析・既定の検査・config hash の決定性と変化を検証する],
//   処理: [1: 正しい設定を解析する] [2: 同じ入力は同じhashにする] [3: weight を変えるとhashが変わる] [4: 不正な preset と値を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_config_parse_and_hash() {
    const std::string text =
        R"({"specialty":{"objective_id":"lr_piece_symmetry","objective_version":1,"preset":"pure","weight":1.0,"params":{"b":2,"a":"x"}}})";
    const SpecialtyConfig config = kadoka::specialty::parse_specialty_config(text);
    require(config.objective_id == "lr_piece_symmetry", "objective_id must be parsed");
    require(config.objective_version == 1, "objective_version must be parsed");
    require(config.preset == SpecialtyPreset::Pure, "preset must be parsed");
    require(config.params.size() == 2 && config.params[0].key == "a" && config.params[1].key == "b",
            "params must be sorted by key");

    const SpecialtyConfig again = kadoka::specialty::parse_specialty_config(text);
    require(kadoka::specialty::specialty_config_hash(config) == kadoka::specialty::specialty_config_hash(again),
            "same input must give the same hash");

    const std::string heavier =
        R"({"specialty":{"objective_id":"lr_piece_symmetry","objective_version":1,"preset":"pure","weight":0.5,"params":{"a":"x","b":2}}})";
    const SpecialtyConfig changed = kadoka::specialty::parse_specialty_config(heavier);
    require(kadoka::specialty::specialty_config_hash(config) != kadoka::specialty::specialty_config_hash(changed),
            "weight change must change the hash");

    const std::string integrated =
        R"({"specialty":{"objective_id":"lr_piece_symmetry","objective_version":1,"preset":"integrated","weight":1.0,"params":{}}})";
    require(kadoka::specialty::parse_specialty_config(integrated).preset == SpecialtyPreset::Integrated,
            "integrated preset must be parsed");

    expect_throws(
        [] {
            kadoka::specialty::parse_specialty_config(
                R"({"specialty":{"objective_id":"lr_piece_symmetry","objective_version":1,"preset":"bogus","weight":1.0}})");
        },
        "unknown preset must throw");
    expect_throws(
        [] {
            kadoka::specialty::parse_specialty_config(
                R"({"specialty":{"objective_id":"lr_piece_symmetry","objective_version":1,"preset":"pure","weight":-1}})");
        },
        "negative weight must throw");
    expect_throws(
        [] {
            kadoka::specialty::parse_specialty_config(
                R"({"specialty":{"objective_id":"Bad-Id","objective_version":1,"preset":"pure","weight":1.0}})");
        },
        "invalid objective_id must throw");
    expect_throws(
        [] {
            kadoka::specialty::parse_specialty_config(
                R"({"specialty":{"objective_id":"lr_piece_symmetry","objective_version":0,"preset":"pure","weight":1.0}})");
        },
        "objective_version 0 must throw");
    expect_throws(
        [] {
            kadoka::specialty::parse_specialty_config(
                R"({"specialty":{"objective_id":"lr_piece_symmetry","objective_version":1,"preset":"pure","weight":1.0,"extra":1}})");
        },
        "unknown key must throw");
    expect_throws([] { kadoka::specialty::parse_specialty_config("{\"specialty\":"); }, "broken JSON must throw");
}

// {
//   責務: [test_telemetry_line_is_closed_json: 1行JSONが閉じており必須キーを持つことを検証する],
//   処理: [1: 記録を1行にする] [2: 改行がないことを確かめる] [3: JSONとして解析し必須キーを確かめる] [4: 文字列のエスケープを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_telemetry_line_is_closed_json() {
    TelemetryRecord record;
    record.game_id = "game\"1\\x";
    record.ply = 42;
    record.participant_id = "p1";
    record.objective_id = "lr_piece_symmetry";
    record.candidate = "7g7f";
    record.specialty_score = 0.61;
    record.confidence = 1.0;
    record.metrics = {Metric{"symmetry", 0.9}};
    record.selected = true;

    const std::string line = kadoka::specialty::telemetry_json_line(record);
    require(line.find('\n') == std::string::npos, "telemetry line must not contain a newline");

    const auto parsed = kadoka::shogi::json::parse(line);
    require(parsed.kind == kadoka::shogi::json::Kind::Object, "telemetry line must be a JSON object");
    for (const char* key : {"schema_version", "game_id", "ply", "participant_id", "objective_id", "candidate",
                            "specialty_score", "confidence", "metrics", "selected"}) {
        require(parsed.find(key) != nullptr, std::string("telemetry key missing: ") + key);
    }
    require(parsed.find("schema_version")->text == "1", "schema_version must be 1");
    require(parsed.find("game_id")->text == "game\"1\\x", "game_id must round-trip through escaping");
    require(parsed.find("selected")->boolean, "selected must be true");

    expect_throws(
        [] {
            TelemetryRecord bad;
            bad.specialty_score = std::numeric_limits<double>::quiet_NaN();
            kadoka::specialty::telemetry_json_line(bad);
        },
        "NaN score in telemetry must throw");
}

// {
//   責務: [test_piece_symmetry_objective: 対称な手が非対称な手より高く、範囲内で決定的であることを検証する],
//   処理: [1: 初期局面から対称に保つ手と崩す手を指す] [2: 対称な方の score が高いことを確かめる] [3: 範囲と有限性を確かめる] [4: 同じ入力で2回呼び結果が同じことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_piece_symmetry_objective() {
    const Position start = Position::startpos();
    const PieceSymmetryObjective objective;
    const NoopEpisode episode;

    // 5g5f は中央の筋の歩を動かすので左右対称を保つ。7g7f は左右の歩の組を崩す。
    const CandidateContext symmetric = candidate_after(start, move_of(5, 7, 5, 6));
    const CandidateContext asymmetric = candidate_after(start, move_of(7, 7, 7, 6));

    const ObjectiveResult symmetric_result = objective.evaluate(symmetric, episode);
    const ObjectiveResult asymmetric_result = objective.evaluate(asymmetric, episode);

    require(symmetric_result.score > asymmetric_result.score,
            "symmetric candidate must score higher than asymmetric one");
    for (const ObjectiveResult* result : {&symmetric_result, &asymmetric_result}) {
        require(std::isfinite(result->score) && result->score >= -1.0 && result->score <= 1.0,
                "score must be finite and within [-1, 1]");
        require(result->confidence == 1.0, "confidence must be 1.0 for the 1-ply symmetry objective");
        require(result->metrics.size() == 1 && result->metrics[0].key == "symmetry", "metrics must contain symmetry");
    }

    const ObjectiveResult again = objective.evaluate(symmetric, episode);
    require(again.score == symmetric_result.score && again.confidence == symmetric_result.confidence &&
                again.metrics[0].value == symmetric_result.metrics[0].value,
            "same input must give the same result");
}

// {
//   責務: [test_flow_state_and_objective: 流砂の番人の連続駒取り・切れた手数・履歴による評価の違い・決定性を検証する],
//   処理: [1: 同一局面で履歴の違う状態を比べ score が違うことを確かめる] [2: 別種の状態は score と confidence が0になることを確かめる]
//         [3: on_game_start で初期化されることを確かめる] [4: 符号の切り替えと手番側視点の評価を確かめる] [5: 駒取りを挟むと連続が切れ turning_ply が記録されることを確かめる] [6: 同じ入力で結果が同じことを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_flow_state_and_objective() {
    // 先手が 5e の飛で 5h の角を取れる局面（先手番）
    const Position black_capture = Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1");
    // 後手が 5h の飛で 5e の飛を取れる局面（後手番）
    const Position white_capture = Position::from_sfen("k8/9/9/9/4R4/9/9/4r4/K8 w - 1");
    const Move black_take = move_of(5, 5, 5, 8);
    const Move black_quiet = move_of(5, 5, 5, 6);
    const Move white_take = move_of(5, 8, 5, 5);
    const Position black_after = black_capture.after_move(black_take);
    const Position black_quiet_after = black_capture.after_move(black_quiet);
    const Position white_after = white_capture.after_move(white_take);
    const FlowObjective objective;
    const NoopEpisode noop;

    // 同一局面・異なる履歴: 先手の駒取りを2回重ねた状態と、初期の状態
    FlowStateV0 with_streak;
    with_streak.on_game_start(black_capture);
    with_streak.on_transition(black_capture, black_take, black_after);
    with_streak.on_transition(black_capture, black_take, black_after);
    require(with_streak.capture_streak == 2, "two black captures must give streak 2");

    FlowStateV0 fresh;
    fresh.on_game_start(black_capture);

    const CandidateContext candidate = candidate_after(black_capture, black_take);
    const ObjectiveResult streak_result = objective.evaluate(candidate, with_streak);
    const ObjectiveResult fresh_result = objective.evaluate(candidate, fresh);
    expect_near(streak_result.score, 0.4, "streak 2 capture must score 2/5 for black");
    expect_near(fresh_result.score, 0.0, "fresh state must score 0");
    require(streak_result.score != fresh_result.score, "same position with different history must differ");
    expect_near(streak_result.confidence, 0.4, "confidence must be |streak|/5");

    // 別種の状態（NoopEpisode）は情報なし
    const ObjectiveResult other = objective.evaluate(candidate, noop);
    expect_near(other.score, 0.0, "other episode type must give score 0");
    expect_near(other.confidence, 0.0, "other episode type must give confidence 0");

    // 決定性: 同じ入力で2回呼ぶと同じ結果
    const ObjectiveResult again = objective.evaluate(candidate, with_streak);
    require(again.score == streak_result.score && again.confidence == streak_result.confidence &&
                again.metrics.size() == 1 && again.metrics[0].value == streak_result.metrics[0].value,
            "same input must give the same result");

    // on_game_start で全フィールドが初期化される
    with_streak.on_game_start(black_capture);
    require(with_streak.capture_streak == 0 && with_streak.turning_ply == 0 && with_streak.ply == 0,
            "on_game_start must reset all fields");

    // 駒取りを挟むと連続が切れ、切れた手数が記録される（先手の駒取り→静かな手）
    FlowStateV0 flow;
    flow.on_game_start(black_capture);
    flow.on_transition(black_capture, black_take, black_after);
    require(flow.capture_streak == 1 && flow.ply == 1, "one capture must give streak 1 and ply 1");
    flow.on_transition(black_capture, black_quiet, black_quiet_after);
    require(flow.capture_streak == 0, "quiet move must reset streak");
    require(flow.turning_ply == 1, "quiet move after a streak must record turning_ply");
    require(flow.ply == 2, "ply must count every adopted move");

    // 符号が変わる駒取りは1から数え直す（先手の連続1 → 後手の駒取りで -1）
    flow.on_transition(black_capture, black_take, black_after);
    flow.on_transition(white_capture, white_take, white_after);
    require(flow.capture_streak == -1, "opposite-side capture must restart streak from -1");

    // 後手の連続2回では、後手を手番側とした評価は正（後手に有利）になる
    FlowStateV0 white_streak;
    white_streak.on_game_start(white_capture);
    white_streak.on_transition(white_capture, white_take, white_after);
    white_streak.on_transition(white_capture, white_take, white_after);
    require(white_streak.capture_streak == -2, "two white captures must give streak -2");
    const ObjectiveResult white_result = objective.evaluate(candidate_after(white_capture, white_take), white_streak);
    expect_near(white_result.score, 0.4, "white mover must see its own streak as positive");
    expect_near(white_result.confidence, 0.4, "white streak confidence must be |streak|/5");

    // 駒取りでない候補は score 0（confidence は状態の連続で決まる）
    const ObjectiveResult quiet_result = objective.evaluate(candidate_after(black_capture, black_quiet), with_streak);
    expect_near(quiet_result.score, 0.0, "non-capture candidate must score 0");

    // 同じ履歴を再生した状態は同じダイジェストになり、履歴が違えば別のダイジェストになる
    FlowStateV0 history_a;
    history_a.on_game_start(black_capture);
    history_a.on_transition(black_capture, black_take, black_after);
    FlowStateV0 history_b;
    history_b.on_game_start(black_capture);
    history_b.on_transition(black_capture, black_take, black_after);
    require(history_a.digest() == history_b.digest(), "same replayed history must give the same digest");
    require(history_a.digest() != fresh.digest(), "different history must give a different digest");
}

// {
//   責務: [NanRiskStrategy: 危険度が常に NaN を返す方式を作る（非有限の危険度を検出できるかを確かめるテスト用）],
//   処理: [1: 応手が空なら nullopt を返す] [2: 空でなければ NaN を返す],
//   フィールド: [なし（状態を持たない）]
// }
class NanRiskStrategy final : public kadoka::risk_search::RiskSearchStrategy {
  public:
    // {
    //   責務: [name: 方式の表示名を返す],
    //   戻り値: [name: "nan_risk"]
    // }
    [[nodiscard]] std::string name() const override {
        return "nan_risk";
    }

    // {
    //   責務: [aggregate: 応手があれば NaN を返す],
    //   引数: [replies: 応手ごとの評価の列],
    //   戻り値: [value: NaN。応手が無ければ nullopt],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::optional<double> aggregate(std::span<const double> replies) const override {
        if (replies.empty())
            return std::nullopt;
        return std::numeric_limits<double>::quiet_NaN();
    }
};

// {
//   責務: [test_fear_transform: Risk Search 出力から Fear への v0 変換と fear 調整後の評価の範囲・不正入力を検証する],
//   処理: [1: 最悪ケースで paranoia=0 と1の fear と最小値の添字を確かめる] [2: CVaR(1.0) では危険度が0になることを確かめる] [3: paranoia が大きい時 fear が1.0で頭打ちになることを確かめる] [4: 空の応手と不正な paranoia の扱いを確かめる] [5: fear_adjusted_score の値と範囲外の不正入力を確かめる] [6: 大きい評価の平均がオーバーフローしても paranoia=0 の fear が0になることを確かめる] [7: 非有限の応手評価・危険度・lambda・board_value が invalid_argument になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_fear_transform() {
    const WorstCaseStrategy worst_case;
    const std::vector<double> replies = {0.5, -0.1, 0.3};

    // paranoia=0 なら恐れは0、最も恐ろしい応手は最小値の添字
    const auto zero = fear_from_risk(replies, worst_case, 0.0);
    require(zero.has_value(), "fear_from_risk must return a value for non-empty replies");
    expect_near(zero->fear, 0.0, "paranoia 0 must give fear 0");
    require(zero->scariest_index == 1, "scariest_index must be the index of the minimum");

    // paranoia=1 なら恐れは平均から最小値を引いた値（mean=0.2333..., min=-0.1）
    const auto one = fear_from_risk(replies, worst_case, 1.0);
    require(one.has_value(), "fear_from_risk must return a value with paranoia 1");
    const double mean = (0.5 - 0.1 + 0.3) / 3.0;
    expect_near(one->objective_risk, mean - (-0.1), "objective_risk must be mean minus min");
    expect_near(one->fear, 1.0 / 3.0, "paranoia 1 must give fear = mean - min");

    // 同値の最小値は先頭の添字を返す
    const std::vector<double> ties = {0.2, -0.1, -0.1};
    const auto tie = fear_from_risk(ties, worst_case, 1.0);
    require(tie.has_value() && tie->scariest_index == 1, "ties must select the first minimum");

    // CVaR(1.0) は平均と同じなので危険度は0、恐れも0
    const CvarStrategy full_mean(1.0);
    const auto mean_only = fear_from_risk(replies, full_mean, 5.0);
    require(mean_only.has_value(), "fear_from_risk must return a value for CVaR");
    expect_near(mean_only->objective_risk, 0.0, "CVaR(1.0) must give objective_risk 0");
    expect_near(mean_only->fear, 0.0, "CVaR(1.0) must give fear 0");

    // paranoia が大きいと恐れは 1.0 で頭打ちになる
    const auto capped = fear_from_risk(replies, worst_case, 1000.0);
    require(capped.has_value(), "fear_from_risk must return a value for large paranoia");
    expect_near(capped->fear, 1.0, "fear must be capped at 1.0");

    // 空の応手は nullopt、不正な paranoia は invalid_argument
    const std::vector<double> empty;
    require(!fear_from_risk(empty, worst_case, 1.0).has_value(), "empty replies must give nullopt");
    expect_throws([&] { (void)fear_from_risk(replies, worst_case, -1.0); }, "negative paranoia must throw");
    expect_throws([&] { (void)fear_from_risk(replies, worst_case, std::numeric_limits<double>::quiet_NaN()); },
                  "NaN paranoia must throw");

    // fear_adjusted_score は board_value - lambda * fear を返し、fear の範囲外は例外
    expect_near(fear_adjusted_score(0.5, 0.4, 1.0), 0.1, "fear_adjusted_score must subtract lambda * fear");
    expect_throws([] { (void)fear_adjusted_score(0.5, 1.5, 1.0); }, "fear above 1 must throw");

    // 平均を和で求めると inf になる大きな評価でも、paranoia=0 の fear は有限の0になる
    const std::vector<double> huge = {1e308, 1e308};
    const auto huge_zero = fear_from_risk(huge, worst_case, 0.0);
    require(huge_zero.has_value(), "fear_from_risk must return a value for huge replies");
    require(std::isfinite(huge_zero->fear), "huge replies with paranoia 0 must give finite fear");
    expect_near(huge_zero->fear, 0.0, "huge replies with paranoia 0 must give fear 0");

    // 応手評価に NaN が含まれると invalid_argument
    const std::vector<double> with_nan = {0.5, std::numeric_limits<double>::quiet_NaN()};
    expect_throws([&] { (void)fear_from_risk(with_nan, worst_case, 1.0); }, "NaN reply must throw");

    // 方式が返す危険度が NaN なら invalid_argument
    const NanRiskStrategy nan_risk;
    expect_throws([&] { (void)fear_from_risk(replies, nan_risk, 1.0); }, "NaN strategy risk must throw");

    // fear_adjusted_score の lambda が NaN・負・inf なら invalid_argument
    expect_throws([] { (void)fear_adjusted_score(0.5, 0.4, std::numeric_limits<double>::quiet_NaN()); },
                  "NaN lambda must throw");
    expect_throws([] { (void)fear_adjusted_score(0.5, 0.4, -1.0); }, "negative lambda must throw");
    expect_throws([] { (void)fear_adjusted_score(0.5, 0.4, std::numeric_limits<double>::infinity()); },
                  "infinite lambda must throw");

    // fear_adjusted_score の board_value が NaN なら invalid_argument
    expect_throws([] { (void)fear_adjusted_score(std::numeric_limits<double>::quiet_NaN(), 0.4, 1.0); },
                  "NaN board_value must throw");
}

// {
//   責務: [test_fear_components: UnknownFear・破滅のペナルティ・EscapeValue の v0 の値・境界・不正入力を検証する],
//   処理: [1: unknown_fear の空・同値・母標準偏差・大きい値のオーバーフロー・NaN を確かめる] [2: catastrophe_penalty の閾値以下・超過・頭打ち・不正な閾値と危険度を確かめる] [3: escape_value の割合・空・不正な閾値と NaN を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_fear_components() {
    // unknown_fear: 空と同値は0、母標準偏差 1.0 は 1.0、大きい同値でもオーバーフローしない
    expect_near(unknown_fear(std::vector<double>{}), 0.0, "empty replies must give unknown_fear 0");
    expect_near(unknown_fear(std::vector<double>{0.5, 0.5, 0.5}), 0.0, "equal replies must give unknown_fear 0");
    expect_near(unknown_fear(std::vector<double>{1.0, -1.0}), 1.0, "population stddev 1.0 must give unknown_fear 1.0");
    expect_near(unknown_fear(std::vector<double>{1e308, 1e308}), 0.0, "huge equal replies must give unknown_fear 0");
    expect_throws([] { (void)unknown_fear(std::vector<double>{0.5, std::numeric_limits<double>::quiet_NaN()}); },
                  "NaN reply must throw for unknown_fear");

    // catastrophe_penalty: 閾値以下は0、超過分は二乗、1.0 で頭打ち
    expect_near(catastrophe_penalty(0.3, 0.5), 0.0, "risk below threshold must give penalty 0");
    expect_near(catastrophe_penalty(0.75, 0.5), 0.25, "risk 0.75 with threshold 0.5 must give penalty 0.25");
    expect_near(catastrophe_penalty(2.0, 0.5), 1.0, "large risk must cap penalty at 1.0");
    expect_throws([] { (void)catastrophe_penalty(0.5, 1.0); }, "threshold 1.0 must throw");
    expect_throws([] { (void)catastrophe_penalty(0.5, -0.1); }, "negative threshold must throw");
    expect_throws([] { (void)catastrophe_penalty(0.5, std::numeric_limits<double>::quiet_NaN()); },
                  "NaN threshold must throw");
    expect_throws([] { (void)catastrophe_penalty(std::numeric_limits<double>::quiet_NaN(), 0.5); },
                  "NaN objective_risk must throw");

    // escape_value: 閾値以上の応手の割合、空は0、不正な閾値と NaN 応手は例外
    const std::vector<double> escape_replies = {0.5, -0.2, 0.1, 0.0};
    expect_near(escape_value(escape_replies, 0.0), 0.75, "three of four replies must give escape_value 0.75");
    expect_near(escape_value(std::vector<double>{}, 0.0), 0.0, "empty replies must give escape_value 0");
    expect_throws([&] { (void)escape_value(escape_replies, 2.0); }, "safe_threshold above 1 must throw");
    expect_throws([&] { (void)escape_value(std::vector<double>{0.5, std::numeric_limits<double>::quiet_NaN()}, 0.0); },
                  "NaN reply must throw for escape_value");
}

// {
//   責務: [test_fear_state: FearState v0 の式・Panic mode の境界・空の応手・不正入力の伝播を検証する],
//   処理: [1: paranoia=0 なら perceived_fear=0 で panic=false になることを確かめる] [2: paranoia=1 の perceived_fear を objective_risk と母標準偏差の和で確かめる] [3: paranoia が大きい時 perceived_fear が1.0で頭打ちになり panic=true になることを確かめる] [4: 空の応手は nullopt になり、不正な paranoia と組み合わさっても nullopt になることを確かめる] [5: 不正な paranoia・panic_threshold と NaN の応手が invalid_argument になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_fear_state() {
    const WorstCaseStrategy worst_case;
    const std::vector<double> replies = {0.5, -0.1, 0.3};

    // paranoia=0 なら perceived_fear は0、panic は false、最も恐ろしい応手は最小値の添字
    const auto zero = fear_state_v0(replies, worst_case, FearStateParams{0.0, 0.9, 0.0, 0.9});
    require(zero.has_value(), "fear_state_v0 must return a value for non-empty replies");
    expect_near(zero->perceived_fear, 0.0, "paranoia 0 must give perceived_fear 0");
    require(!zero->panic, "paranoia 0 must not panic");
    require(zero->scariest_index == 1, "scariest_index must be the index of the minimum");

    // paranoia=1 では objective_risk = mean - min = (0.2333...) - (-0.1) = 0.3333...、
    // unknown_fear は母標準偏差（平均からの差の二乗の平均の平方根）、catastrophe_penalty は 0.3333 <= 0.9 で 0、
    // perceived_fear = min(1, objective_risk + unknown_fear) を期待値とし、0.9 未満なので panic は false
    const double mean = (0.5 - 0.1 + 0.3) / 3.0;
    double variance = 0.0;
    for (const double value : replies)
        variance += (value - mean) * (value - mean) / 3.0;
    const double expected_unknown = std::sqrt(variance);
    const double expected_objective = mean - (-0.1);
    const auto one = fear_state_v0(replies, worst_case, FearStateParams{1.0, 0.9, 0.0, 0.9});
    require(one.has_value(), "fear_state_v0 must return a value with paranoia 1");
    expect_near(one->objective_risk, 1.0 / 3.0, "objective_risk must be mean minus min");
    expect_near(one->unknown_fear, expected_unknown, "unknown_fear must be the population stddev");
    expect_near(one->catastrophe_penalty, 0.0, "risk below catastrophe threshold must give penalty 0");
    expect_near(one->perceived_fear, std::min(1.0, expected_objective + expected_unknown),
                "perceived_fear must be min(1, objective_risk + unknown_fear)");
    require(!one->panic, "perceived_fear below panic_threshold must not panic");

    // paranoia が大きいと perceived_fear は 1.0 で頭打ちになり、panic_threshold 以上で panic は true
    const auto capped = fear_state_v0(replies, worst_case, FearStateParams{1000.0, 0.9, 0.0, 0.5});
    require(capped.has_value(), "fear_state_v0 must return a value for large paranoia");
    expect_near(capped->perceived_fear, 1.0, "perceived_fear must be capped at 1.0");
    require(capped->panic, "perceived_fear 1.0 must panic when panic_threshold is 0.5");

    // 空の応手は nullopt
    const std::vector<double> empty;
    require(!fear_state_v0(empty, worst_case, FearStateParams{1.0, 0.9, 0.0, 0.9}).has_value(),
            "empty replies must give nullopt");

    // 空の応手と不正な paranoia(-1) の組み合わせも、検査より先に空判定が働いて nullopt になる
    require(!fear_state_v0(empty, worst_case, FearStateParams{-1.0, 0.9, 0.0, 0.9}).has_value(),
            "empty replies with invalid paranoia must give nullopt");

    // 不正な paranoia と panic_threshold は invalid_argument
    expect_throws([&] { (void)fear_state_v0(replies, worst_case, FearStateParams{-1.0, 0.9, 0.0, 0.9}); },
                  "negative paranoia must throw");
    expect_throws([&] { (void)fear_state_v0(replies, worst_case, FearStateParams{1.0, 0.9, 0.0, 1.5}); },
                  "panic_threshold above 1 must throw");
    expect_throws(
        [&] {
            (void)fear_state_v0(replies, worst_case,
                                FearStateParams{1.0, 0.9, 0.0, std::numeric_limits<double>::quiet_NaN()});
        },
        "NaN panic_threshold must throw");

    // 応手評価に NaN が含まれると部品の invalid_argument がそのまま伝播する
    const std::vector<double> with_nan = {0.5, std::numeric_limits<double>::quiet_NaN()};
    expect_throws([&] { (void)fear_state_v0(with_nan, worst_case, FearStateParams{1.0, 0.9, 0.0, 0.9}); },
                  "NaN reply must throw");
}

// {
//   責務: [test_scariest_response: 最大危険度の添字・同値時の先頭優先・空入力の nullopt・非有限値の invalid_argument を検証する],
//   処理: [1: 空の列は nullopt になることを確かめる] [2: 最大値の添字と値を確かめる] [3: 同値なら先に出た添字を返すことを確かめる] [4: NaN と inf が invalid_argument になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_scariest_response() {
    // 空の列は nullopt
    const std::vector<double> empty;
    require(!scariest_response(empty).has_value(), "empty risks must give nullopt");

    // 最大危険度の添字と値
    const std::vector<double> risks = {0.2, 0.9, -0.5, 0.4};
    const auto found = scariest_response(risks);
    require(found.has_value(), "scariest_response must return a value for non-empty risks");
    require(found->index == 1, "scariest index must be the index of the maximum");
    expect_near(found->risk, 0.9, "scariest risk must be the maximum value");

    // 同値なら先に出た添字を返す
    const std::vector<double> tied = {0.3, 0.7, 0.7, 0.1};
    const auto first = scariest_response(tied);
    require(first.has_value() && first->index == 1, "tie must pick the earlier index");

    // NaN と inf は invalid_argument
    const std::vector<double> with_nan = {0.5, std::numeric_limits<double>::quiet_NaN()};
    expect_throws([&] { (void)scariest_response(with_nan); }, "NaN risk must throw");
    const std::vector<double> with_inf = {0.5, std::numeric_limits<double>::infinity()};
    expect_throws([&] { (void)scariest_response(with_inf); }, "infinite risk must throw");
}

// {
//   責務: [test_panic_controller: panic 時と非 panic 時の PanicPolicy の値と、同じ入力で同じ出力になることを検証する],
//   処理: [1: panic=false の時は既定値の PanicPolicy になることを確かめる] [2: panic=true の時は定数の値になることを確かめる] [3: 同じ入力を2回与えて同じ出力になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_panic_controller() {
    // 非 panic 時は既定値
    FearState calm;
    calm.panic = false;
    const PanicPolicy normal = panic_controller_v0(calm);
    expect_near(normal.safety_weight_multiplier, 1.0, "non-panic safety multiplier must be 1.0");
    require(normal.extra_escape_candidates == 0, "non-panic extra escape candidates must be 0");
    require(normal.search_extension_plies == 0, "non-panic search extension must be 0");
    expect_near(normal.simplification_bonus, 0.0, "non-panic simplification bonus must be 0.0");

    // panic 時は v0 の仮の値
    FearState alarmed;
    alarmed.panic = true;
    const PanicPolicy panic = panic_controller_v0(alarmed);
    expect_near(panic.safety_weight_multiplier, 1.5, "panic safety multiplier must be 1.5");
    require(panic.extra_escape_candidates == 2, "panic extra escape candidates must be 2");
    require(panic.search_extension_plies == 1, "panic search extension must be 1");
    expect_near(panic.simplification_bonus, 0.1, "panic simplification bonus must be 0.1");

    // 決定性: 同じ入力は同じ出力
    require(panic_controller_v0(alarmed) == panic, "same panic input must give same policy");
    require(panic_controller_v0(calm) == normal, "same non-panic input must give same policy");
}

// {
//   責務: [test_fear_ordering: 空入力、区分の順、同区分の危険度順、同値の添字順、複数区分の扱い、非有限値の invalid_argument を検証する],
//   処理: [1: 空入力は空の結果になることを確かめる] [2: 王手から通常までの区分の順に並ぶことを確かめる] [3: 同区分では危険度の降順になることを確かめる] [4: 同値では添字の昇順になることを確かめる] [5: 複数の性質を持つ応手は最初の区分に入ることを確かめる] [6: 非有限の risk・uncertainty・閾値が invalid_argument になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_fear_ordering() {
    // 空入力は空の結果（検査より先に返す）
    const std::vector<OpponentReplyFeatures> none;
    require(fear_ordering(none, 0.5).empty(), "empty replies must give empty order");

    // 区分の順: 0 通常, 1 王手, 2 強制の取り, 3 犠牲, 4 成り, 5 玉への攻撃, 6 不確かさ（危険度は同じ 0.0）
    OpponentReplyFeatures normal;
    OpponentReplyFeatures uncertain;
    uncertain.uncertainty = 0.9;
    OpponentReplyFeatures king_attack;
    king_attack.is_king_attack = true;
    OpponentReplyFeatures promotion;
    promotion.is_promotion = true;
    OpponentReplyFeatures sacrifice;
    sacrifice.is_sacrifice = true;
    OpponentReplyFeatures forcing;
    forcing.is_forcing_capture = true;
    OpponentReplyFeatures check;
    check.is_check = true;
    const std::vector<OpponentReplyFeatures> sections = {normal,    uncertain, king_attack, promotion,
                                                         sacrifice, forcing,   check};
    const std::vector<std::size_t> expected_sections = {6, 5, 4, 3, 2, 1, 0};
    require(fear_ordering(sections, 0.5) == expected_sections,
            "sections must be ordered check, forcing, sacrifice, promotion, king attack, uncertain, normal");

    // 同じ区分の中は危険度の降順
    OpponentReplyFeatures low_risk_check;
    low_risk_check.is_check = true;
    low_risk_check.risk = 0.1;
    OpponentReplyFeatures high_risk_check;
    high_risk_check.is_check = true;
    high_risk_check.risk = 0.8;
    OpponentReplyFeatures mid_risk_check;
    mid_risk_check.is_check = true;
    mid_risk_check.risk = 0.4;
    const std::vector<OpponentReplyFeatures> by_risk = {low_risk_check, high_risk_check, mid_risk_check};
    const std::vector<std::size_t> expected_by_risk = {1, 2, 0};
    require(fear_ordering(by_risk, 0.5) == expected_by_risk, "same section must be ordered by risk descending");

    // 危険度が同値なら元の添字の昇順
    OpponentReplyFeatures tie_a;
    tie_a.risk = 0.5;
    OpponentReplyFeatures tie_b;
    tie_b.risk = 0.5;
    OpponentReplyFeatures tie_c;
    tie_c.risk = 0.5;
    const std::vector<OpponentReplyFeatures> ties = {tie_a, tie_b, tie_c};
    const std::vector<std::size_t> expected_ties = {0, 1, 2};
    require(fear_ordering(ties, 0.5) == expected_ties, "equal risk must keep index ascending");

    // 複数の性質を持つ応手は最初の区分に入る（王手かつ強制の取りは区分1）
    OpponentReplyFeatures check_and_forcing;
    check_and_forcing.is_check = true;
    check_and_forcing.is_forcing_capture = true;
    check_and_forcing.is_king_attack = true;
    check_and_forcing.uncertainty = 0.9;
    check_and_forcing.risk = 0.1;
    OpponentReplyFeatures plain_forcing;
    plain_forcing.is_forcing_capture = true;
    plain_forcing.risk = 0.9;
    const std::vector<OpponentReplyFeatures> multi = {plain_forcing, check_and_forcing};
    const std::vector<std::size_t> expected_multi = {1, 0};
    require(fear_ordering(multi, 0.5) == expected_multi, "check with forcing capture must be in section 1");

    // 不確かさは閾値以上で区分6（閾値ちょうどを含む）
    OpponentReplyFeatures at_threshold;
    at_threshold.uncertainty = 0.5;
    OpponentReplyFeatures below_threshold;
    below_threshold.uncertainty = 0.4;
    const std::vector<OpponentReplyFeatures> thresholds = {below_threshold, at_threshold};
    const std::vector<std::size_t> expected_thresholds = {1, 0};
    require(fear_ordering(thresholds, 0.5) == expected_thresholds, "uncertainty at threshold must be section 6");

    // 非有限の risk・uncertainty・閾値は invalid_argument
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    OpponentReplyFeatures nan_risk;
    nan_risk.risk = nan;
    OpponentReplyFeatures inf_risk;
    inf_risk.risk = inf;
    OpponentReplyFeatures nan_uncertainty;
    nan_uncertainty.uncertainty = nan;
    OpponentReplyFeatures finite_reply;
    const std::vector<OpponentReplyFeatures> with_nan_risk = {finite_reply, nan_risk};
    const std::vector<OpponentReplyFeatures> with_inf_risk = {inf_risk};
    const std::vector<OpponentReplyFeatures> with_nan_uncertainty = {nan_uncertainty};
    expect_throws([&] { (void)fear_ordering(with_nan_risk, 0.5); }, "NaN risk must throw");
    expect_throws([&] { (void)fear_ordering(with_inf_risk, 0.5); }, "infinite risk must throw");
    expect_throws([&] { (void)fear_ordering(with_nan_uncertainty, 0.5); }, "NaN uncertainty must throw");
    expect_throws([&] { (void)fear_ordering(sections, nan); }, "NaN threshold must throw");
    expect_throws([&] { (void)fear_ordering(sections, inf); }, "infinite threshold must throw");
}

// {
//   責務: [test_fear_horizon: 空入力、閾値未満・ちょうど・超過の延長、長さと順、非有限値と負の延長手数の invalid_argument を検証する],
//   処理: [1: 空入力は空の結果になることを確かめる] [2: 閾値未満は0、閾値ちょうどと超過は延長手数になることを確かめる] [3: 結果の長さと順が入力と一致することを確かめる] [4: 非有限の perceived_fear・閾値と負の延長手数が invalid_argument になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_fear_horizon() {
    // 空入力は空の結果（検査より先に返す）
    const std::vector<double> none;
    require(fear_horizon_extensions(none, 0.5, kFearHorizonExtensionPlies).empty(),
            "empty fears must give empty extensions");

    // 閾値未満は 0、閾値ちょうどと閾値より大きい値は extension_plies
    const std::vector<double> fears = {0.2, 0.5, 0.9};
    const std::vector<int> expected = {0, 2, 2};
    require(fear_horizon_extensions(fears, 0.5, 2) == expected,
            "below threshold must be 0, at or above threshold must be extension_plies");

    // 結果の長さと順は入力と一致する（怖い応手だけが延長される）
    const std::vector<double> mixed = {0.9, 0.1, 0.6, 0.3, 0.7};
    const std::vector<int> expected_mixed = {3, 0, 3, 0, 3};
    const std::vector<int> actual_mixed = fear_horizon_extensions(mixed, 0.5, 3);
    require(actual_mixed.size() == mixed.size(), "extensions length must match input length");
    require(actual_mixed == expected_mixed, "extensions must keep input order");

    // 非有限の perceived_fear・閾値と負の延長手数は invalid_argument
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<double> with_nan = {0.1, nan};
    const std::vector<double> with_inf = {inf};
    expect_throws([&] { (void)fear_horizon_extensions(with_nan, 0.5, 2); }, "NaN perceived fear must throw");
    expect_throws([&] { (void)fear_horizon_extensions(with_inf, 0.5, 2); }, "infinite perceived fear must throw");
    expect_throws([&] { (void)fear_horizon_extensions(fears, nan, 2); }, "NaN threshold must throw");
    expect_throws([&] { (void)fear_horizon_extensions(fears, inf, 2); }, "infinite threshold must throw");
    expect_throws([&] { (void)fear_horizon_extensions(fears, 0.5, -1); }, "negative extension plies must throw");
}

/* {
  "責務": "ScriptedObjective: 候補の手の到着順で決まった結果を返す検査用 Objective（呼び出し回数を数える）",
  "フィールド": {
    "calls": "evaluate の呼び出し回数",
    "fail_on_call": "この呼び出し番号（1始まり）で例外を投げる（0 なら投げない）",
    "bad_on_call": "この呼び出し番号で範囲外の結果を返す（0 なら返さない）",
    "cancel_on_call": "この呼び出し番号の後に立てるキャンセルフラグ（nullptr なら何もしない）"
  },
  "処理": ["呼び出し回数を増やす", "指定された番号なら例外・範囲外・キャンセルを発生させる", "それ以外は score 0.5 を返す"],
  "副作用": "cancel_on_call に指定したフラグを立てる",
  "エラー": "fail_on_call の番号では std::runtime_error を投げる",
  "補足": "検査のために evaluate の内部状態を変更する（const 関数だが、検査用に mutable で数える）"
} */
class ScriptedObjective final : public SpecialtyObjective {
  public:
    mutable int calls{0};
    int fail_on_call{0};
    int bad_on_call{0};
    int cancel_on_call{0};
    std::atomic<bool>* cancel_flag{nullptr};

    ObjectiveResult evaluate(const CandidateContext&, const EpisodeState&) const override {
        ++calls;
        if (calls == fail_on_call)
            throw std::runtime_error("scripted failure");
        if (calls == bad_on_call)
            return ObjectiveResult{2.0, 0.5, {}};
        if (calls == cancel_on_call && cancel_flag != nullptr)
            cancel_flag->store(true, std::memory_order_release);
        return ObjectiveResult{0.5, 1.0, {}};
    }
};

/* {
  "責務": "test_decision_key: 評価キャッシュの鍵が局面・対局状態digest・設定の3つで区別されることを検査する",
  "処理": ["同じ入力から同じ鍵を作る", "digest が違えば別の鍵になる", "設定が違えば別の鍵になる", "文字列化が一意で固定長の形になる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void test_decision_key() {
    const Position start = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1");
    const Position other = Position::from_sfen("k8/9/9/9/4R4/9/9/4r4/K8 w - 1");
    kadoka::specialty::SpecialtyConfig config;
    config.objective_id = "piece_symmetry";
    config.objective_version = 1;
    config.weight = 1.0;
    kadoka::specialty::SpecialtyConfig heavier = config;
    heavier.weight = 0.5;

    const DecisionKey base = make_decision_key(start, 7, config);
    require(base == make_decision_key(start, 7, config), "same inputs must give the same decision key");
    require(!(base == make_decision_key(start, 8, config)), "different episode digest must change the key");
    require(!(base == make_decision_key(other, 7, config)), "different position must change the key");
    require(!(base == make_decision_key(start, 7, heavier)), "different config must change the key");

    const std::string text = canonical_decision_key(base);
    // SFEN・区切り・digest 16桁・hash 16桁の順で、固定の長さになる
    require(text == start.to_sfen() + "|0000000000000007|" + text.substr(text.size() - 16),
            "canonical decision key must place sfen, digest and hash in order");
    require(text.size() == start.to_sfen().size() + 1 + 16 + 1 + 16,
            "canonical decision key must have a fixed suffix length");
    require(canonical_decision_key(base) != canonical_decision_key(make_decision_key(start, 8, config)),
            "canonical keys must differ when the digest differs");
    const DecisionKey manual{"sfen", 1, 2};
    require(canonical_decision_key(manual) == "sfen|0000000000000001|0000000000000002",
            "canonical key must render digest and hash as 16 lowercase hex digits");
}

/* {
  "責務": "test_evaluate_candidates: 候補の評価が Evaluated・Fallback・Cancelled に正しく分かれ、中立結果に落ちることを検査する",
  "処理": ["通常の評価が全件 Evaluated になる", "例外と範囲外の結果が Fallback になり中立結果を使う", "開始前のキャンセルで全件 Cancelled になる", "途中のキャンセルは以降の候補だけに効く"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void test_evaluate_candidates() {
    const Position start = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1");
    const std::vector<CandidateContext> candidates{
        candidate_after(start, move_of(7, 7, 7, 6)),
        candidate_after(start, move_of(2, 7, 2, 6)),
        candidate_after(start, move_of(5, 7, 5, 6)),
    };
    const NoopEpisode episode;

    ScriptedObjective normal;
    const std::vector<CandidateEvaluation> all = evaluate_candidates(normal, candidates, episode, nullptr);
    require(all.size() == candidates.size(), "evaluation must return one entry per candidate");
    for (const CandidateEvaluation& entry : all) {
        require(entry.status == EvaluationStatus::Evaluated, "normal evaluation must be Evaluated");
        expect_near(entry.result.score, 0.5, "normal evaluation must keep the objective score");
    }

    ScriptedObjective faulty;
    faulty.fail_on_call = 1;
    faulty.bad_on_call = 2;
    const std::vector<CandidateEvaluation> mixed = evaluate_candidates(faulty, candidates, episode, nullptr);
    require(mixed[0].status == EvaluationStatus::Fallback, "a throwing objective must fall back");
    require(!mixed[0].error_message.empty(), "fallback must keep the failure reason");
    expect_near(mixed[0].result.confidence, 0.0, "fallback must use zero confidence");
    expect_near(mixed[0].result.score, 0.0, "fallback must use zero score");
    require(mixed[1].status == EvaluationStatus::Fallback, "an out-of-range result must fall back");
    require(mixed[2].status == EvaluationStatus::Evaluated, "a healthy candidate after failures must be Evaluated");

    const ObjectiveResult neutral = neutral_objective_result();
    expect_near(neutral.score, 0.0, "neutral score must be zero");
    expect_near(neutral.confidence, 0.0, "neutral confidence must be zero");
    require(neutral.metrics.empty(), "neutral result must have no metrics");

    std::atomic<bool> stop{true};
    ScriptedObjective cancelled;
    const std::vector<CandidateEvaluation> none = evaluate_candidates(cancelled, candidates, episode, &stop);
    require(cancelled.calls == 0, "an already-set cancel flag must prevent every evaluation");
    for (const CandidateEvaluation& entry : none)
        require(entry.status == EvaluationStatus::Cancelled, "cancelled candidates must be Cancelled");

    std::atomic<bool> midway{false};
    ScriptedObjective trigger;
    trigger.cancel_on_call = 2;
    trigger.cancel_flag = &midway;
    const std::vector<CandidateEvaluation> partial = evaluate_candidates(trigger, candidates, episode, &midway);
    require(partial[0].status == EvaluationStatus::Evaluated, "candidates before the cancel must be evaluated");
    require(partial[1].status == EvaluationStatus::Evaluated, "the candidate that set the flag was already evaluated");
    require(partial[2].status == EvaluationStatus::Cancelled, "candidates after the cancel must be Cancelled");
    require(trigger.calls == 2, "evaluation must stop calling the objective after the cancel");
}

/* {
  "責務": "test_runner_keeps_episode_and_weight_zero_neutral: 候補評価が対局状態を変えず、重み0の統合が specialty の値に依存しないことを検査する",
  "処理": ["流砂の番人の状態で候補評価の前後の digest・連続数・手数を比べる", "Integrated で重み0の最終スコアが specialty の score に依らないことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void test_runner_keeps_episode_and_weight_zero_neutral() {
    const Position black_capture = Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1");
    const Move black_take = move_of(5, 5, 5, 8);
    const Position black_after = black_capture.after_move(black_take);

    // 1手採用した状態を作り、評価の前後で同じ値のままであることを確かめる
    FlowStateV0 flow;
    flow.on_game_start(black_capture);
    flow.on_transition(black_capture, black_take, black_after);
    const auto digest_before = flow.digest();
    const auto streak_before = flow.capture_streak;
    const auto ply_before = flow.ply;

    const std::vector<CandidateContext> candidates{candidate_after(black_capture, black_take)};
    const FlowObjective objective;
    const std::vector<CandidateEvaluation> evaluations = evaluate_candidates(objective, candidates, flow, nullptr);
    require(evaluations.size() == 1 && evaluations[0].status == EvaluationStatus::Evaluated,
            "flow objective must be evaluated once");
    require(flow.digest() == digest_before && flow.capture_streak == streak_before && flow.ply == ply_before,
            "candidate evaluation must not mutate the episode state");

    // 重み0の Integrated は specialty の score に関係なく基準評価だけで決まる
    CandidateContext context = candidate_after(black_capture, black_take);
    context.base_score_cp = 0;
    const SpecialtyConfig integrated_zero = make_config(SpecialtyPreset::Integrated, 0.0);
    const auto high = kadoka::specialty::final_score(context, ObjectiveResult{0.9, 1.0, {}}, integrated_zero);
    const auto low = kadoka::specialty::final_score(context, ObjectiveResult{-0.9, 1.0, {}}, integrated_zero);
    require(high.has_value() && low.has_value(), "weight 0 integrated final score must exist");
    expect_near(*high, *low, "weight 0 must make the specialty score irrelevant");
}

} // namespace

int main() {
    try {
        test_result_range_is_enforced();
        test_config_parse_and_hash();
        test_telemetry_line_is_closed_json();
        test_piece_symmetry_objective();
        test_score_fusion_adapter();
        test_flow_state_and_objective();
        test_fear_transform();
        test_fear_components();
        test_fear_state();
        test_scariest_response();
        test_panic_controller();
        test_fear_ordering();
        test_fear_horizon();
        test_decision_key();
        test_evaluate_candidates();
        test_runner_keeps_episode_and_weight_zero_neutral();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
