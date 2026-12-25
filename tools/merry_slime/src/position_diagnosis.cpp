#include "kadoka/merry_slime/position_diagnosis.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::merry_slime {
namespace {

// {
//   責務: [PointCandidate: 手ごとに採用した点推定（手番側から見た値と完了深さ）を保持する],
//   フィールド: [score: 手番側から見た評価値] [depth: 完了した探索深さ]
// }
struct PointCandidate {
    double score = 0.0;
    int depth = 0;
};

// {
//   責務: [validate_budget: 予算要求の時間とノード数が有効で、予約が残り以下かを検査する],
//   処理: [1: 残り時間と予約時間が有限かつ非負か確かめる] [2: 予約時間が残り時間以下か確かめる] [3: 予約ノード数が残りノード数以下か確かめる],
//   引数: [budget: 予算要求],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正な予算は invalid_argument]
// }
void validate_budget(const BudgetRequest& budget) {
    if (!std::isfinite(budget.remaining_ms) || !std::isfinite(budget.reserve_ms) || budget.remaining_ms < 0.0 ||
        budget.reserve_ms < 0.0)
        throw std::invalid_argument("position diagnosis: time must be finite and non-negative");
    if (budget.reserve_ms > budget.remaining_ms)
        throw std::invalid_argument("position diagnosis: reserve time exceeds remaining time");
    if (budget.reserve_nodes > budget.remaining_nodes)
        throw std::invalid_argument("position diagnosis: reserve nodes exceed remaining nodes");
}

// {
//   責務: [validate_legal_moves: 合法手が空欄・重複を含まないかを検査し、集合を作る],
//   処理: [1: 空欄を拒否する] [2: 重複を拒否する] [3: 集合を返す],
//   引数: [legal_moves: 合法手のUSI列],
//   戻り値: [moves: 合法手の集合],
//   副作用: [なし],
//   エラー: [空欄・重複は invalid_argument]
// }
std::set<std::string> validate_legal_moves(std::span<const std::string> legal_moves) {
    std::set<std::string> moves;
    for (const std::string& move : legal_moves) {
        if (move.empty())
            throw std::invalid_argument("position diagnosis: legal move must not be empty");
        if (!moves.insert(move).second)
            throw std::invalid_argument("position diagnosis: duplicate legal move");
    }
    return moves;
}

} // namespace

PositionDiagnosis diagnose_position(std::span<const std::string> legal_moves, std::span<const RootEvidence> first_pass,
                                    const BudgetRequest& budget, ScoreScale reference_scale) {
    // 1〜2: 予算と合法手の入力を検査する（Issue #443）
    validate_budget(budget);
    const std::set<std::string> moves = validate_legal_moves(legal_moves);

    // 3: 合法手数と利用可能時間を求める。1手以下なら追加計算は不要（Issue #443）
    PositionDiagnosis diagnosis;
    diagnosis.legal_move_count = moves.size();
    diagnosis.forced = moves.size() <= 1;
    diagnosis.available_ms = budget.remaining_ms - budget.reserve_ms;

    // 4〜5: 完了した評価のうち合法手に属するものから、証明の有無と点推定の手ごとの最良値を集める（Issue #443）
    std::map<std::string, PointCandidate> best;
    for (const RootEvidence& evidence : first_pass) {
        if (!moves.contains(evidence.move_usi) || evidence.status != EvidenceStatus::Completed)
            continue;
        if (evidence.check == ProofCheck::Verified && evidence.claim != ProofClaim::None)
            diagnosis.proof_found = true;
        if (evidence.scale != reference_scale)
            continue;
        if (evidence.kind != ScoreKind::Exact && evidence.kind != ScoreKind::Estimate)
            continue;
        if (!std::isfinite(evidence.score))
            continue;
        const double score = evidence.perspective == Perspective::Opponent ? -evidence.score : evidence.score;
        const auto found = best.find(evidence.move_usi);
        if (found == best.end())
            best.emplace(evidence.move_usi, PointCandidate{score, evidence.completed_depth});
        else if (evidence.completed_depth > found->second.depth)
            found->second = PointCandidate{score, evidence.completed_depth};
    }

    // 6: 点推定の上位2手の差を求める。2手未満なら差は無い（Issue #443）
    std::vector<double> values;
    values.reserve(best.size());
    for (const auto& [move, candidate] : best)
        values.push_back(candidate.score);
    std::sort(values.begin(), values.end(), std::greater<double>());
    if (values.size() >= 2)
        diagnosis.top_gap = values[0] - values[1];

    return diagnosis;
}

} // namespace kadoka::merry_slime
