#pragma once

/* {"責務": "寄せ専用評価器のI/Fと着手選択の純粋部分を提供する。候補手ごとの証明状態と評価値から、証明済み勝ちを最優先に並べ、同点は候補の並び順が小さい方を選ぶ", "依存": ["kadoka_shogi_core（Position と Move）"], "補足": "局面依存の算出（詰み証明・玉の逃走先・受けの有効性・脅威の独立性・攻め駒の到達性・推定寄せ距離）は FinishEvaluator の派生クラスに残す。この層では実装しない（Issue #193、依存は #190 系の証明探索）"} */

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::finish_evaluator {

using shogi::Move;
using shogi::Position;

/* {"責務": "ProofStatus: 候補手の詰み・寄せの証明状態を表す", "値": {"ProvenWin": "証明済みの勝ち（この手から寄せ切れると確定した）", "Unknown": "未証明（勝ちも負けも確定していない）", "ProvenLoss": "否定された（この手では寄せ切れないと確定した）"}, "補足": "並べ替えの優先度は ProvenWin > Unknown > ProvenLoss。評価値は同じ証明状態の中でだけ比べる"} */
enum class ProofStatus {
    ProvenWin,
    Unknown,
    ProvenLoss,
};

/* {"責務": "FinishScore: 1候補手の寄せ評価（証明状態と評価値）を保持する", "フィールド": {"status": "証明状態", "score": "有限の評価値（大きいほど寄せに近い）。単位と算出は評価器ごとに決め、同じ証明状態の中でだけ比べる"}} */
struct FinishScore {
    ProofStatus status = ProofStatus::Unknown;
    double score = 0.0;
};

/* {"責務": "FinishCandidate: 候補手と、その寄せ評価の組を保持する", "フィールド": {"move": "候補手", "score": "候補手の寄せ評価"}} */
struct FinishCandidate {
    Move move{};
    FinishScore score{};
};

/* {"責務": "FinishEvaluator: 局面の合法手ごとに寄せ評価を返す交換可能な評価I/F", "処理": ["1: 局面と合法手の列を受け取る", "2: 合法手と同じ順・同じ件数の評価を返す"], "フィールド": {"なし": "状態を持たない（派生クラスが必要な参照を持つ）"}} */
class FinishEvaluator {
  public:
    /* {"責務": "~FinishEvaluator: 派生クラスを基底ポインタ経由で安全に破棄する", "副作用": "なし", "エラー": "なし"} */
    virtual ~FinishEvaluator() = default;

    /* {"責務": "name: 評価器の表示名を返す（ログと記録に使う）", "戻り値": {"name": "評価器の名前"}} */
    [[nodiscard]] virtual std::string name() const = 0;

    /* {"責務": "evaluate: 局面の合法手それぞれの寄せ評価を求める（局面依存の算出は派生クラスが行う）", "処理": ["1: 局面と合法手を読む（局面は変更しない）", "2: 合法手と同じ順・同じ件数の評価を返す"], "引数": {"position": "現在の局面（変更しない）", "legal_moves": "評価する合法手の列"}, "戻り値": {"scores": "legal_moves と同じ順・同じ件数の寄せ評価"}, "副作用": "派生クラスの定義に従う（既定では状態を変えない）", "エラー": "派生クラスの定義に従う（件数が合わない結果は choose_finish_move が拒否する）"} */
    [[nodiscard]] virtual std::vector<FinishScore> evaluate(const Position& position,
                                                            std::span<const Move> legal_moves) const = 0;
};

/* {"責務": "order_finish_candidates: 候補の並び順の添字を、着手の優先順（先に指す手が先）に並べて返す", "処理": ["1: 評価値が有限かを確かめる", "2: 証明状態の優先度（ProvenWin、Unknown、ProvenLoss の順）で並べる", "3: 同じ優先度の中では評価値の大きい方を先にする", "4: 同点は候補の並び順の添字が小さい方を先にする（手番の小さい方の規則。決定的）"], "引数": {"candidates": "並べる候補（変更しない）"}, "戻り値": {"order": "候補の添字の並び（候補と同じ件数の順列。候補が空なら空）"}, "副作用": "なし", "エラー": "評価値が NaN か無限大なら std::invalid_argument"} */
[[nodiscard]] std::vector<std::size_t> order_finish_candidates(std::span<const FinishCandidate> candidates);

/* {"責務": "select_finish_move: 候補から、着手の優先順で先頭の手を選ぶ", "処理": ["1: order_finish_candidates で優先順を求める", "2: 先頭の候補の手を返す"], "引数": {"candidates": "寄せ評価付きの候補（変更しない）"}, "戻り値": {"move": "選んだ手。候補が無ければ nullopt"}, "副作用": "なし", "エラー": "評価値が NaN か無限大なら std::invalid_argument"} */
[[nodiscard]] std::optional<Move> select_finish_move(std::span<const FinishCandidate> candidates);

/* {"責務": "choose_finish_move: 評価器で合法手を評価し、寄せの着手を1手選ぶ", "処理": ["1: evaluator で合法手ごとの評価を求める", "2: 評価の件数が合法手と同じか確かめる", "3: 合法手と評価を組にして select_finish_move で選ぶ"], "引数": {"evaluator": "寄せ評価器", "position": "現在の局面（変更しない）", "legal_moves": "合法手の列（空なら手を返さない）"}, "戻り値": {"move": "選んだ手。合法手が無ければ nullopt"}, "副作用": "evaluator の定義に従う", "エラー": "評価の件数が合法手と違う、または評価値が NaN か無限大なら std::invalid_argument"} */
[[nodiscard]] std::optional<Move> choose_finish_move(const FinishEvaluator& evaluator, const Position& position,
                                                     std::span<const Move> legal_moves);

} /* namespace kadoka::finish_evaluator */
