#include "kadoka/ai_package/path_evaluator.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace kadoka::shogi::ai_package {
namespace {

constexpr std::string_view kTableKind{"kadoka.path_evaluator.table"};

/*
{
  "責務": "validate_request: 評価入力の局面・履歴・候補手の整合を検証する",
  "処理": "1: 履歴の存在と局面の一致を確かめる 2: 候補手が重複なく現局面の合法手か確かめる",
  "引数": "request: 検証する評価入力",
  "戻り値": "",
  "エラー": "不整合なら std::invalid_argument"
}
*/
void validate_request(const EvaluationRequest& request) {
    if (request.history == nullptr) {
        throw std::invalid_argument("evaluation request needs a path history");
    }
    if (request.history->current_position_sfen() != request.position_sfen) {
        throw std::invalid_argument("path history position does not match the evaluated position");
    }
    const Position position = Position::from_sfen(request.position_sfen);
    std::unordered_set<std::string> seen;
    for (const std::string& candidate : request.candidates_usi) {
        if (!seen.insert(candidate).second) {
            throw std::invalid_argument("duplicate candidate move: " + candidate);
        }
        if (!move_from_usi(position, candidate).has_value()) {
            throw std::invalid_argument("candidate is not a legal move in this position: " + candidate);
        }
    }
}

/*
{
  "責務": "fallback_result: 空モデル時の退避評価を作る",
  "処理": "1: 全候補の評価値を0にする 2: 入力順をそのまま順位にする",
  "引数": "request: 検証済みの評価入力",
  "戻り値": "退避評価の結果（used_fallback は true）"
}
*/
EvaluationResult fallback_result(const EvaluationRequest& request) {
    EvaluationResult result;
    result.used_fallback = true;
    result.ranked.reserve(request.candidates_usi.size());
    for (const std::string& candidate : request.candidates_usi) {
        result.ranked.push_back(CandidateScore{candidate, 0.0});
    }
    return result;
}

} // namespace

/*
{
  "責務": "TableCandidateEvaluator: 評価表と経路加点を保存して評価器を作る",
  "処理": "1: 表を移動して保存する 2: 加点の差し込み口を保存する",
  "引数": "table: 着手ごとの評価値, hook: 経路加点（省略可）",
  "戻り値": ""
}
*/
TableCandidateEvaluator::TableCandidateEvaluator(MoveScoreTable table, HistoryFeatureHook hook)
    : table_(std::move(table)), hook_(std::move(hook)) {}

/*
{
  "責務": "kind: 表ベース評価器の識別名を返す",
  "処理": "1: 固定名を返す",
  "戻り値": "kadoka.path_evaluator.table"
}
*/
std::string_view TableCandidateEvaluator::kind() const noexcept {
    return kTableKind;
}

/*
{
  "責務": "evaluate: 表と経路加点で候補手を並べる",
  "処理": "1: 入力を検証する 2: 表が空なら退避評価を返す 3: 表の値と加点を足し、安定ソートで大きい順にする",
  "引数": "request: 現局面・経路履歴・候補手",
  "戻り値": "順位付きの候補手と退避利用の有無",
  "エラー": "局面・履歴・候補手の不整合なら std::invalid_argument",
  "補足": "同点は入力順を保つ。評価値は学習値の大小のみを表す"
}
*/
EvaluationResult TableCandidateEvaluator::evaluate(const EvaluationRequest& request) const {
    validate_request(request);
    if (table_.empty()) {
        return fallback_result(request);
    }

    EvaluationResult result;
    result.ranked.reserve(request.candidates_usi.size());
    for (const std::string& candidate : request.candidates_usi) {
        double score = 0.0;
        if (const auto found = table_.find(candidate); found != table_.end()) {
            score += found->second;
        }
        if (hook_) {
            score += hook_(*request.history, candidate);
        }
        result.ranked.push_back(CandidateScore{candidate, score});
    }
    std::stable_sort(result.ranked.begin(), result.ranked.end(),
                     [](const CandidateScore& left, const CandidateScore& right) { return left.score > right.score; });
    return result;
}

/*
{
  "責務": "make_recent_move_hook: 直近着手と同じ候補へ一定の加点を返す経路加点を作る",
  "処理": "1: 設定を複製する 2: 呼び出し時に履歴末尾の window 手と候補を比べ、一致なら weight を返す",
  "引数": "settings: 直近手数と加点",
  "戻り値": "経路加点の差し込み口"
}
*/
HistoryFeatureHook make_recent_move_hook(RecentMoveHookSettings settings) {
    return [settings](const PathHistory& history, std::string_view move_usi) {
        const std::vector<std::string>& moves = history.moves_usi();
        const std::size_t count = std::min(settings.window, moves.size());
        for (std::size_t offset = 1; offset <= count; ++offset) {
            if (moves[moves.size() - offset] == move_usi) {
                return settings.weight;
            }
        }
        return 0.0;
    };
}

/*
{
  "責務": "is_adopted: 経路寄与の改善・棋力の許容範囲・既存制約を同時に満たすかを判定する",
  "処理": "1: 既存制約を確かめる 2: 経路寄与の改善量を閾値と比べる 3: 棋力の低下量を許容と比べる",
  "引数": "baseline: 比較元, candidate: 採用候補, thresholds: 閾値",
  "戻り値": "全条件を満たせば true"
}
*/
bool is_adopted(const AdoptionMetrics& baseline, const AdoptionMetrics& candidate,
                const AdoptionThresholds& thresholds) {
    if (!candidate.constraints_satisfied) {
        return false;
    }
    if (candidate.path_contribution - baseline.path_contribution < thresholds.min_path_gain) {
        return false;
    }
    return baseline.strength - candidate.strength <= thresholds.max_strength_loss;
}

} // namespace kadoka::shogi::ai_package
