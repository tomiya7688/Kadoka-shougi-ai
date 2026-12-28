#include "kadoka/full_engine/full_engine.hpp"

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::full_engine {

namespace {

/*
{
  "責務": { "is_unit_interval": "値が [0, 1] の有限値か判定する" },
  "引数": { "value": "判定する値" },
  "戻り値": { "ok": "有限かつ [0, 1] ならtrue" },
  "副作用": ["なし"],
  "エラー": { "なし": "例外を送出しない" }
}
*/
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": { "is_non_negative_finite": "値が0以上の有限値か判定する" },
  "引数": { "value": "判定する値" },
  "戻り値": { "ok": "有限かつ0以上ならtrue" },
  "副作用": ["なし"],
  "エラー": { "なし": "例外を送出しない" }
}
*/
bool is_non_negative_finite(const double value) {
    return std::isfinite(value) && value >= 0.0;
}

/*
{
  "責務": { "validate_config": "設定の値が契約の範囲にあるか検査する" },
  "処理": ["閾値と信頼度の下限が [0, 1] の有限値か確かめる", "各重みが0以上の有限値か確かめる", "badness の重みが正か確かめる（0なら統合できない）"],
  "引数": { "config": "検査する設定" },
  "戻り値": {},
  "副作用": ["なし"],
  "エラー": { "std::invalid_argument": "設定の値が範囲外または非有限の場合" }
}
*/
void validate_config(const FullEngineConfig& config) {
    if (!is_unit_interval(config.unsafe_threshold))
        throw std::invalid_argument("unsafe_threshold は [0, 1] の有限値である必要があります");
    if (!is_unit_interval(config.min_confidence))
        throw std::invalid_argument("min_confidence は [0, 1] の有限値である必要があります");
    if (!is_non_negative_finite(config.badness_weight) || config.badness_weight <= 0.0)
        throw std::invalid_argument("badness_weight は正の有限値である必要があります");
    if (!is_non_negative_finite(config.risk_weight))
        throw std::invalid_argument("risk_weight は0以上の有限値である必要があります");
    if (!is_non_negative_finite(config.collapse_weight))
        throw std::invalid_argument("collapse_weight は0以上の有限値である必要があります");
}

/*
{
  "責務": { "fuse_danger": "1手分の悪手評価を Score Fusion で1つの統合危険度にする" },
  "処理": ["badness を必須の成分として入れる", "risk と collapse は未計算でなければ成分に加える", "重みつき平均を返す（融合の信頼度は1とし、選択時の閾値で扱う）"],
  "引数": { "fusion": "統合方式", "config": "重みの設定", "score": "1手分の悪手評価" },
  "戻り値": { "danger": "統合危険度（[0, 1]）" },
  "副作用": ["なし"],
  "エラー": { "std::logic_error": "統合できない場合（badness の重みが正なので通常は起きない）" }
}
*/
double fuse_danger(const score_fusion::WeightedFusion& fusion, const FullEngineConfig& config,
                   const bad_move::BadMoveScore& score) {
    std::vector<score_fusion::FusionInput> inputs;
    // badness は必ずある成分。scale 1 は値が既に [0, 1] であることを表す。
    inputs.push_back(score_fusion::FusionInput{score.badness, 1.0, config.badness_weight, 1.0});
    if (score.risk.has_value())
        inputs.push_back(score_fusion::FusionInput{score.risk, 1.0, config.risk_weight, 1.0});
    if (score.collapse.has_value())
        inputs.push_back(score_fusion::FusionInput{score.collapse, 1.0, config.collapse_weight, 1.0});
    const std::optional<double> danger = fusion.fuse(inputs);
    if (!danger.has_value())
        throw std::logic_error("統合危険度を求められません（badness の重みは正である必要があります）");
    return *danger;
}

} // namespace

/*
{
  "責務": { "SearchBudget": "評価数の上限と中断判定を指定して作る" },
  "引数": { "max_evaluations": "評価する合法手の上限", "should_stop": "中断判定（空なら中断しない）" },
  "戻り値": { "budget": "作った予算" },
  "副作用": ["なし"],
  "エラー": { "なし": "値の範囲は呼び出し時に検査しない" }
}
*/
SearchBudget::SearchBudget(const std::size_t max_evaluations, std::function<bool()> should_stop)
    : max_evaluations_(max_evaluations), should_stop_(std::move(should_stop)) {}

/*
{
  "責務": { "max_evaluations": "評価する合法手の上限を返す" },
  "戻り値": { "max_evaluations": "評価数の上限" },
  "副作用": ["なし"],
  "エラー": { "なし": "例外を送出しない" }
}
*/
std::size_t SearchBudget::max_evaluations() const noexcept {
    return max_evaluations_;
}

/*
{
  "責務": { "should_stop_requested": "中断判定を呼び、中断すべきかを返す" },
  "処理": ["中断判定が空なら偽を返す", "中断判定があれば結果をそのまま返す"],
  "戻り値": { "stop": "中断すべきならtrue" },
  "副作用": ["中断判定の関数を1回呼ぶ"],
  "エラー": { "なし": "中断判定が送出する例外はそのまま伝える" }
}
*/
bool SearchBudget::should_stop_requested() const {
    if (!should_stop_)
        return false;
    return should_stop_();
}

/*
{
  "責務": { "FullEngine": "悪手評価器と設定を受け取り、エンジンを作る" },
  "処理": ["評価器が空でないことを確かめる", "設定の値の範囲を検査する"],
  "引数": { "evaluator": "悪手評価器（所有権を受け取る）", "config": "安全判定と統合の設定" },
  "戻り値": { "engine": "作ったエンジン" },
  "副作用": ["なし"],
  "エラー": { "std::invalid_argument": "評価器が空、または設定の値が範囲外・非有限の場合" }
}
*/
FullEngine::FullEngine(std::unique_ptr<bad_move::BadMoveEvaluator> evaluator, FullEngineConfig config)
    : evaluator_(std::move(evaluator)), config_(config) {
    if (!evaluator_)
        throw std::invalid_argument("悪手評価器が空です");
    validate_config(config_);
}

/*
{
  "責務": { "name": "エンジンの表示名を返す（設定の記録に使う）" },
  "処理": ["full_engine_v1 と評価器の名前を組にして返す"],
  "戻り値": { "name": "表示名" },
  "副作用": ["なし"],
  "エラー": { "なし": "例外を送出しない" }
}
*/
std::string FullEngine::name() const {
    return "full_engine_v1(" + std::string(evaluator_->name()) + ")";
}

/*
{
  "責務": { "decide": "局面から予算の範囲で1手を決める" },
  "処理": [
    "合法手を生成する",
    "件数に応じて唯一応手・評価・安全手選択・先頭手の fallback に分ける",
    "評価の結果から選んだ手と状態を組にして返す"
  ],
  "引数": { "position": "手番側の局面（変更しない）", "budget": "評価数の上限と中断判定" },
  "戻り値": { "decision": "選んだ手と根拠の件数" },
  "副作用": ["悪手評価器を1手ずつ呼ぶ（評価器の副作用はその仕様に従う）"],
  "エラー": { "std::invalid_argument": "評価器が評価の契約に違反した場合（検証の失敗をそのまま伝える）" }
}
*/
FullEngineDecision FullEngine::decide(const shogi::Position& position, const SearchBudget& budget) const {
    FullEngineDecision decision{};
    const std::vector<Move> legal = shogi::generate_legal_moves(position);
    decision.legal_count = legal.size();

    if (legal.empty()) {
        decision.status = DecisionStatus::kNoLegalMove;
        return decision;
    }
    // 唯一応手は評価せずに返す（判断の余地が無い）。
    if (legal.size() == 1) {
        decision.move = legal.front();
        decision.status = DecisionStatus::kOnlyMove;
        return decision;
    }

    const score_fusion::WeightedFusion fusion;
    // 予算の範囲で評価した手の統合結果（入力の合法手の順を保つ）。
    bad_move::BadMoveEvaluation evaluated{};
    for (std::size_t index = 0; index < legal.size(); ++index) {
        if (index >= budget.max_evaluations() || budget.should_stop_requested()) {
            decision.budget_exhausted = true;
            break;
        }
        const std::span<const Move> one(&legal[index], 1);
        const bad_move::BadMoveEvaluation result = evaluator_->evaluate(position, one);
        bad_move::validate_evaluation(one, result);

        const bad_move::BadMoveScore& score = result.moves.front();
        bad_move::BadMoveScore fused{};
        fused.move = score.move;
        fused.badness = fuse_danger(fusion, config_, score);
        fused.confidence = score.confidence;
        evaluated.moves.push_back(fused);
        ++decision.evaluated_count;
    }

    // 閾値未満の有効手があればその中で最小、無ければ最小の危険度（least-bad）を選ぶ。
    const bad_move::SafetySelectionConfig selection{config_.unsafe_threshold, config_.min_confidence};
    const std::optional<Move> chosen = bad_move::select_safe_move(evaluated, selection);
    if (!chosen.has_value()) {
        // 評価できた有効手が無い（予算切れ、または全手の信頼度が下限未満）。
        decision.move = legal.front();
        decision.status = DecisionStatus::kFallbackFirstLegal;
        return decision;
    }

    decision.move = chosen;
    for (const bad_move::BadMoveScore& score : evaluated.moves) {
        if (bad_move::same_move(score.move, *chosen)) {
            decision.danger = score.badness;
            break;
        }
    }
    decision.status =
        (decision.danger.value() < config_.unsafe_threshold) ? DecisionStatus::kSafe : DecisionStatus::kLeastBad;
    return decision;
}

} // namespace kadoka::full_engine
