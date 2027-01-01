#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/katai/full_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using kadoka::bad_move::BadMoveEvaluation;
using kadoka::bad_move::BadMoveEvaluator;
using kadoka::bad_move::BadMoveScore;
using kadoka::bad_move::RuleBasedBadMoveEvaluator;
using kadoka::bad_move::SafetySelectionConfig;
using kadoka::katai::FullEngineConfig;
using kadoka::katai::SelectionReason;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

/*
{
  "責務": { "require": "回帰条件を Release でも評価し、失敗理由を報告する" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "期待条件が偽のとき" },
  "処理": ["条件が偽なら例外を送出する"]
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "FixedEvaluator": "テスト用に、入力順ごとの badness と共通の confidence を返す評価器" },
  "フィールド": {
    "name_": "評価器の名前",
    "badness_": "入力の合法手と同じ件数の badness 列",
    "confidence_": "全手に付ける confidence"
  }
}
*/
class FixedEvaluator final : public BadMoveEvaluator {
  public:
    /*
    {
      "責務": { "FixedEvaluator": "名前・badness 列・confidence を指定して作る" },
      "引数": { "name": "評価器の名前", "badness": "入力順の badness 列", "confidence": "全手の confidence" },
      "戻り値": {},
      "副作用": {},
      "エラー": {}
    }
    */
    FixedEvaluator(std::string name, std::vector<double> badness, double confidence)
        : name_(std::move(name)), badness_(std::move(badness)), confidence_(confidence) {}

    /*
    {
      "責務": { "name": "評価器の表示名を返す" },
      "戻り値": { "name": "作成時の名前" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::string_view name() const noexcept override {
        return name_;
    }

    /*
    {
      "責務": { "evaluate": "入力順に badness を割り当てた評価を返す" },
      "処理": ["入力の件数と badness 列の件数を比べる", "入力順に1件ずつ評価を作る"],
      "引数": { "position": "局面（使わない）", "legal_moves": "評価対象の合法手" },
      "戻り値": { "evaluation": "合法手と1対1の評価" },
      "副作用": {},
      "エラー": { "invalid_argument": "件数が一致しないとき" }
    }
    */
    [[nodiscard]] BadMoveEvaluation evaluate(const Position& position,
                                             std::span<const Move> legal_moves) const override {
        (void)position;
        if (legal_moves.size() != badness_.size())
            throw std::invalid_argument("fixed evaluator size mismatch");
        BadMoveEvaluation evaluation{};
        for (std::size_t i = 0; i < legal_moves.size(); ++i) {
            BadMoveScore score{};
            score.move = legal_moves[i];
            score.badness = badness_[i];
            score.confidence = confidence_;
            evaluation.moves.push_back(score);
        }
        return evaluation;
    }

  private:
    std::string name_;
    std::vector<double> badness_;
    double confidence_;
};

/*
{
  "責務": { "uniform": "件数分の同じ値の列を作る" },
  "引数": { "count": "件数", "value": "各要素の値" },
  "戻り値": { "values": "作った列" },
  "副作用": {},
  "エラー": {},
  "処理": ["同じ値を件数分並べる"]
}
*/
std::vector<double> uniform(const std::size_t count, const double value) {
    return std::vector<double>(count, value);
}

/*
{
  "責務": { "expect_invalid": "関数が invalid_argument を送出することを確かめる" },
  "引数": { "action": "実行する処理", "message": "失敗時の理由" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "例外が送出されなかったとき" },
  "処理": ["処理を実行し、invalid_argument なら成功とする"]
}
*/
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "test_config_validation": "設定の既定値と検査（プロファイル・評価器名・閾値）を確かめる" },
  "処理": ["既定設定が有効か確かめる", "不正な値を1つずつ与えて検出されるか確かめる", "設定 map の値を確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "期待と違うとき" }
}
*/
void test_config_validation() {
    const FullEngineConfig defaults{};
    require(kadoka::katai::validate_full_engine_config(defaults).empty(), "default config must be valid");

    const auto map = kadoka::katai::to_config_map(defaults);
    require(map.at("unsafe_threshold") == "0.5", "unsafe_threshold must be 0.5 by default");
    require(map.at("min_confidence") == "0", "min_confidence must be 0 by default");
    require(map.at("profile") == "deterministic", "profile must be deterministic");
    require(kadoka::katai::to_config_map(defaults) == map, "config map must be deterministic");

    FullEngineConfig randomized = defaults;
    randomized.profile = "randomized";
    require(!kadoka::katai::validate_full_engine_config(randomized).empty(), "randomized profile must be rejected");

    FullEngineConfig unnamed = defaults;
    unnamed.evaluator_name.clear();
    require(!kadoka::katai::validate_full_engine_config(unnamed).empty(), "empty evaluator name must be rejected");

    const double bad_values[] = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                                 -0.1, 1.5};
    for (const double value : bad_values) {
        FullEngineConfig threshold = defaults;
        threshold.safety.unsafe_threshold = value;
        require(!kadoka::katai::validate_full_engine_config(threshold).empty(),
                "out of range unsafe_threshold must be rejected");
        FullEngineConfig confidence = defaults;
        confidence.safety.min_confidence = value;
        require(!kadoka::katai::validate_full_engine_config(confidence).empty(),
                "out of range min_confidence must be rejected");
    }
}

/*
{
  "責務": { "test_safe_and_least_bad": "危険閾値未満の手・全危険時の least-bad・同点の入力順を確かめる" },
  "処理": ["閾値未満の手が1つあれば、その手を safe_candidate で選ぶ", "全手が危険なら least_bad_fallback で最小の手を選ぶ", "同点なら入力順で先の手を選ぶ"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "期待と違うとき" }
}
*/
void test_safe_and_least_bad() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    require(legal.size() > 7, "startpos must have enough legal moves");
    const FullEngineConfig config{};

    std::vector<double> badness = uniform(legal.size(), 0.8);
    badness[7] = 0.2;
    const FixedEvaluator safe_eval(std::string(config.evaluator_name), badness, 1.0);
    const auto safe = kadoka::katai::select_katai_move(position, legal, safe_eval, config);
    require(safe.move && kadoka::bad_move::same_move(*safe.move, legal[7]), "the only safe move must be chosen");
    require(safe.reason == SelectionReason::safe_candidate, "safe candidate reason expected");
    require(safe.badness == 0.2, "badness of the chosen move must be reported");

    badness = uniform(legal.size(), 0.9);
    badness[3] = 0.7;
    const FixedEvaluator least_eval(std::string(config.evaluator_name), badness, 1.0);
    const auto least = kadoka::katai::select_katai_move(position, legal, least_eval, config);
    require(least.move && kadoka::bad_move::same_move(*least.move, legal[3]), "least-bad move must be chosen");
    require(least.reason == SelectionReason::least_bad_fallback, "least-bad reason expected");
    require(least.move.has_value(), "least-bad must still return a move");

    const FixedEvaluator tie_eval(std::string(config.evaluator_name), uniform(legal.size(), 0.2), 1.0);
    const auto tie = kadoka::katai::select_katai_move(position, legal, tie_eval, config);
    require(tie.move && kadoka::bad_move::same_move(*tie.move, legal[0]), "ties must keep the input order");
}

/*
{
  "責務": { "test_confidence_fallback": "信頼度の下限を満たす評価が無い時に投了せず選ぶことを確かめる" },
  "処理": ["全手の confidence を下限未満にする", "low_confidence_fallback で最小の悪さの手を選ぶ"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "期待と違うとき" }
}
*/
void test_confidence_fallback() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    FullEngineConfig config{};
    config.safety.min_confidence = 0.5;

    std::vector<double> badness = uniform(legal.size(), 0.1);
    badness[5] = 0.05;
    const FixedEvaluator low_confidence(std::string(config.evaluator_name), badness, 0.1);
    const auto decision = kadoka::katai::select_katai_move(position, legal, low_confidence, config);
    require(decision.move && kadoka::bad_move::same_move(*decision.move, legal[5]),
            "low confidence must fall back to the least-bad move");
    require(decision.reason == SelectionReason::low_confidence_fallback, "low confidence reason expected");
    require(decision.confidence == 0.1, "confidence of the chosen move must be reported");
}

/*
{
  "責務": { "test_no_legal_move_and_mismatch": "合法手が無い時と評価器名の不一致を確かめる" },
  "処理": ["合法手が空なら no_legal_move で手を作らない", "評価器名が違えば invalid_argument にする"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "期待と違うとき" }
}
*/
void test_no_legal_move_and_mismatch() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    const FullEngineConfig config{};

    const RuleBasedBadMoveEvaluator evaluator;
    const auto none = kadoka::katai::select_katai_move(position, std::span<const Move>{}, evaluator, config);
    require(!none.move.has_value(), "no legal move must not produce a move");
    require(none.reason == SelectionReason::no_legal_move, "no legal move reason expected");

    const FixedEvaluator other("other_evaluator", uniform(legal.size(), 0.1), 1.0);
    expect_invalid([&] { static_cast<void>(kadoka::katai::select_katai_move(position, legal, other, config)); },
                   "evaluator name mismatch must be rejected");
}

/*
{
  "責務": { "test_material_smoke": "参照評価器での deterministic smoke（同じ入力は同じ手）を確かめる" },
  "処理": ["startpos で参照評価器を2回実行する", "同じ手・同じ理由になり、駒損の無い手（badness 0）を選ぶことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "期待と違うとき" }
}
*/
void test_material_smoke() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    const FullEngineConfig config{};
    const RuleBasedBadMoveEvaluator evaluator;

    const auto first = kadoka::katai::select_katai_move(position, legal, evaluator, config);
    const auto second = kadoka::katai::select_katai_move(position, legal, evaluator, config);
    require(first.move && second.move, "startpos must produce a move");
    require(kadoka::bad_move::same_move(*first.move, *second.move), "same input must give the same move");
    require(first.reason == second.reason, "same input must give the same reason");
    require(first.badness == 0.0, "startpos moves must not lose material");
    require(first.reason == SelectionReason::safe_candidate, "startpos must give a safe candidate");
    require(first.evaluator_name == "rule_based_material_loss", "evaluator name must be recorded");
}

/*
{
  "責務": { "test_manifest": "Full 層 manifest の構成・検査・hash の再現性を確かめる" },
  "処理": [
    "既定設定から manifest を作り、検査が通ることを確かめる",
    "JSON へ変換して復元し、hash が一致することを確かめる",
    "閾値を変えると hash が変わることを確かめる",
    "package_version が空なら拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": { "runtime_error": "期待と違うとき" }
}
*/
void test_manifest() {
    const FullEngineConfig config{};
    const auto manifest = kadoka::katai::build_full_engine_manifest(config, "1.0.0");
    require(kadoka::best::validate_manifest(manifest).empty(), "full engine manifest must be valid");
    require(manifest.layer == kadoka::best::LayerType::full, "manifest must be full layer");

    const auto json = kadoka::best::serialize_manifest(manifest);
    const auto restored = kadoka::best::deserialize_manifest(json);
    require(restored.config_hash == manifest.config_hash, "config hash must survive serialization");

    FullEngineConfig stricter = config;
    stricter.safety.unsafe_threshold = 0.4;
    const auto changed = kadoka::katai::build_full_engine_manifest(stricter, "1.0.0");
    require(changed.config_hash != manifest.config_hash, "threshold change must change the config hash");

    expect_invalid([&] { static_cast<void>(kadoka::katai::build_full_engine_manifest(config, "")); },
                   "empty package version must be rejected");
}

} // namespace

int main() {
    try {
        test_config_validation();
        test_safe_and_least_bad();
        test_confidence_fallback();
        test_no_legal_move_and_mismatch();
        test_material_smoke();
        test_manifest();
    } catch (const std::exception& error) {
        std::cerr << "katai_full_engine_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
