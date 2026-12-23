#include "kadoka/finish_evaluator/finish_evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace kadoka::finish_evaluator {
namespace {

/* {"責務": "status_rank: 証明状態の優先度を数値にする（大きいほど先に指す）", "処理": ["1: ProvenWin を 2、Unknown を 1、ProvenLoss を 0 にする"], "引数": {"status": "証明状態"}, "戻り値": {"rank": "優先度（0以上2以下）"}, "副作用": "なし", "エラー": "なし"} */
int status_rank(const ProofStatus status) noexcept {
    switch (status) {
    case ProofStatus::ProvenWin:
        return 2;
    case ProofStatus::Unknown:
        return 1;
    case ProofStatus::ProvenLoss:
        return 0;
    }
    return 0;
}

/* {"責務": "require_finite_scores: 全候補の評価値が有限かを確かめる", "処理": ["1: 各候補の評価値が NaN と無限大でないか調べる"], "引数": {"candidates": "検査する候補"}, "戻り値": {}, "副作用": "なし", "エラー": "非有限の評価値があれば std::invalid_argument"} */
void require_finite_scores(std::span<const FinishCandidate> candidates) {
    /* 比較が成り立たない値を先に拒否し、並べ替えの前提を崩さないようにする。 */
    for (const FinishCandidate& candidate : candidates) {
        if (!std::isfinite(candidate.score.score))
            throw std::invalid_argument("寄せ評価の評価値は有限の値である必要があります");
    }
}

} /* namespace */

/* {"責務": "order_finish_candidates: 候補の並び順の添字を、着手の優先順に並べて返す", "処理": ["1: 評価値が有限かを確かめる", "2: 証明状態の優先度、評価値、並び順の添字の順に比べて並べる"], "引数": {"candidates": "並べる候補（変更しない）"}, "戻り値": {"order": "候補の添字の並び"}, "副作用": "なし", "エラー": "評価値が非有限なら std::invalid_argument"} */
std::vector<std::size_t> order_finish_candidates(std::span<const FinishCandidate> candidates) {
    require_finite_scores(candidates);

    std::vector<std::size_t> order(candidates.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&candidates](const std::size_t lhs, const std::size_t rhs) {
        const FinishScore& left = candidates[lhs].score;
        const FinishScore& right = candidates[rhs].score;
        /* 証明済み勝ちを、未証明の高得点より必ず先にする。 */
        const int left_rank = status_rank(left.status);
        const int right_rank = status_rank(right.status);
        if (left_rank != right_rank)
            return left_rank > right_rank;
        if (left.score != right.score)
            return left.score > right.score;
        /* 同点は並び順の添字が小さい方を先にする（決定的な規則）。 */
        return lhs < rhs;
    });
    return order;
}

/* {"責務": "select_finish_move: 候補から、着手の優先順で先頭の手を選ぶ", "処理": ["1: order_finish_candidates で優先順を求める", "2: 先頭の候補の手を返す"], "引数": {"candidates": "寄せ評価付きの候補（変更しない）"}, "戻り値": {"move": "選んだ手。候補が無ければ nullopt"}, "副作用": "なし", "エラー": "評価値が非有限なら std::invalid_argument"} */
std::optional<Move> select_finish_move(std::span<const FinishCandidate> candidates) {
    const std::vector<std::size_t> order = order_finish_candidates(candidates);
    if (order.empty())
        return std::nullopt;
    return candidates[order.front()].move;
}

/* {"責務": "choose_finish_move: 評価器で合法手を評価し、寄せの着手を1手選ぶ", "処理": ["1: evaluator で合法手ごとの評価を求める", "2: 評価の件数が合法手と同じか確かめる", "3: 合法手と評価を組にして select_finish_move で選ぶ"], "引数": {"evaluator": "寄せ評価器", "position": "現在の局面（変更しない）", "legal_moves": "合法手の列"}, "戻り値": {"move": "選んだ手。合法手が無ければ nullopt"}, "副作用": "evaluator の定義に従う", "エラー": "評価の件数が違う、または評価値が非有限なら std::invalid_argument"} */
std::optional<Move> choose_finish_move(const FinishEvaluator& evaluator, const Position& position,
                                       std::span<const Move> legal_moves) {
    if (legal_moves.empty())
        return std::nullopt;

    const std::vector<FinishScore> scores = evaluator.evaluate(position, legal_moves);
    /* 件数が合わない評価は、どの手に対応するか決まらないため拒否する。 */
    if (scores.size() != legal_moves.size())
        throw std::invalid_argument("寄せ評価の件数が合法手の件数と一致しません");

    std::vector<FinishCandidate> candidates;
    candidates.reserve(legal_moves.size());
    for (std::size_t i = 0; i < legal_moves.size(); ++i)
        candidates.push_back(FinishCandidate{legal_moves[i], scores[i]});
    return select_finish_move(candidates);
}

} /* namespace kadoka::finish_evaluator */
