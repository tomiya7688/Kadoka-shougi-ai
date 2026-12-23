#pragma once

// {
//   責務: [トラップネズミ（#307）段階2の接続として、基礎エンジンの強い手の読み（保存時の視点の候補）と相手応手分布の予測を、罠の選択へ渡す順序（先後反転・候補絞り・選択）にまとめる純粋ロジックを提供する],
//   依存: [kadoka_shogi_trap_mouse]
// }

#include "kadoka/trap_mouse/opponent_model.hpp"
#include "kadoka/trap_mouse/trap_mouse.hpp"

#include <span>
#include <vector>

namespace kadoka::trap_mouse {

// {
//   責務: [TrapMoveRequest: 罠の手を1回選ぶための入力（基礎エンジンの候補と局面の条件）を表す],
//   フィールド: [base_lines: 基礎エンジンの強い手の候補（保存時の視点）] [mover_is_black: 手番が先手ならtrue] [model_confidence: 相手予測の信頼度] [weights: 罠の重み] [generation: 候補を絞る条件]
// }
struct TrapMoveRequest {
    std::span<const TrapCandidateInput> base_lines;
    bool mover_is_black = true;
    double model_confidence = 0.0;
    TrapWeights weights;
    TrapGenerationConfig generation;
};

// {
//   責務: [TrapMoveResult: 罠の選択の結果と、その判断に使った候補の並びを表す],
//   フィールド: [candidates: 手番側の視点へ揃え、窓と上限で絞った候補（decision.index はこの並びの添字）] [decision: 選んだ手・罠の採否・内訳]
// }
struct TrapMoveResult {
    std::vector<TrapCandidateInput> candidates;
    TrapDecision decision;
};

// {
//   責務: [make_reply_distribution: 合法応手ごとの評価と、相手応手の予測確率を組み合わせて罠の候補の応手分布を作る],
//   処理: [1: 評価の数と合法応手の数が一致することを検証する] [2: 評価が有限であることを検証する] [3: 予測の確率と評価を応手の順に組み合わせる],
//   引数: [prediction: 局面の相手応手分布の予測（合法応手の順）] [reply_values: 各合法応手を指した後の手番側から見た評価（合法応手の順）],
//   戻り値: [TrapCandidateInput::replies に入れる応手分布],
//   副作用: [なし],
//   エラー: [個数の不一致・非有限の評価はinvalid_argument]
// }
[[nodiscard]] std::vector<ReplyEvaluation> make_reply_distribution(const OpponentPrediction& prediction,
                                                                   std::span<const double> reply_values);

// {
//   責務: [RootCandidateSource: 根の1手について、探索側の基礎評価・応手後の評価・相手の応手予測・安全上の印を、探索本体に依存しない形で表す],
//   フィールド: [move_id: 根の手の識別子] [base_value: 基礎評価（手番側の視点。相手最善の応手を前提とした値）] [reply_values: 相手の合法応手の順に並べた応手後の評価（手番側の視点。終局は空）] [prediction: 子局面の相手応手分布の予測（合法応手の順）] [induces_forced_loss: 詰み・必敗を誘発するか] [refuted_by_deep_search: 深い探索が否定したか]
//   補足: [値は手番側の視点。探索の整数値は呼び出し側が同じ尺度の実数へ変換してから渡す（#307 仮の決定）]
// }
struct RootCandidateSource {
    std::string move_id;
    double base_value = 0.0;
    std::vector<double> reply_values;
    OpponentPrediction prediction;
    bool induces_forced_loss = false;
    bool refuted_by_deep_search = false;
};

// {
//   責務: [make_trap_candidates: 根の手ごとの評価と相手の応手予測を、罠の選択へ渡す TrapCandidateInput の並びへ変換する],
//   処理: [1: 各根の手について、応手の評価と予測を組み合わせて応手分布を作る] [2: 手番が後手なら値の符号を反転し、保存時の視点（先手の視点）へ揃える] [3: 入力の順を保って返す],
//   引数: [sources: 根の手ごとの評価と予測（根の合法手の順）] [mover_is_black: 手番が先手ならtrue（choose_trap_move の mover_is_black と同じ値を渡す）],
//   戻り値: [保存時の視点の候補。choose_trap_move へそのまま渡せる],
//   副作用: [なし],
//   エラー: [基礎評価・応手評価が非有限、または応手評価の個数と予測の個数が一致しない時は invalid_argument]
// }
[[nodiscard]] std::vector<TrapCandidateInput> make_trap_candidates(std::span<const RootCandidateSource> sources,
                                                                   bool mover_is_black);

// {
//   責務: [choose_trap_move: 基礎エンジンの候補から、手番側の視点へ揃え、窓と上限で絞り、罠を選ぶ一連の処理を行う],
//   処理: [1: 保存時の視点の候補を手番側へ揃える] [2: 詰み誘発・否定を除き、窓と上限で候補を絞る] [3: 絞った候補の中から罠を選ぶ（取消は baseline）],
//   引数: [request: 罠の選択の入力],
//   戻り値: [絞った候補と選択結果。候補が無い時は decision.index が無し],
//   副作用: [なし],
//   エラー: [候補・信頼度・重みの値が不正ならinvalid_argument]
// }
[[nodiscard]] TrapMoveResult choose_trap_move(const TrapMoveRequest& request);

} // namespace kadoka::trap_mouse
