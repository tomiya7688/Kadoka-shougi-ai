#pragma once

/* {
  "責務": "寄せ専用の評価値（証明状態と寄せ特徴量）から、候補手を1手選ぶ純粋な I/F と選択関数を提供する（#193）",
  "依存": ["kadoka_shogi_core（Move）"],
  "補足": "探索本体（詰み証明 #191、必至・詰めろ #192）と局面からの特徴量抽出は未実装（依存: #191, #192）。本ファイルは入力を受けて選ぶ部分だけを持つ"
} */

#include "kadoka/types.hpp"

#include <cstdint>
#include <optional>
#include <span>

namespace kadoka::finish {

using shogi::Move;

/* {
  "責務": "ProofState: 候補手の証明状態を表す。証明済み勝ちを最優先し、不詰の証明済みは選ばない",
  "値": {
    "ProvenWin": "詰みまたは必至が証明済み（勝ち切りの根拠がある）",
    "Unknown": "未証明（証明が得られていない。特徴量で比べる）",
    "Disproved": "不詰が証明済み（この手では寄らない。選択の対象外）"
  }
} */
enum class ProofState : std::uint8_t {
    ProvenWin,
    Unknown,
    Disproved,
};

/* {
  "責務": "FinishFeatures: 1候補手の寄せ特徴量（すべて非負の整数）。単純な王手回数や駒得は含めない",
  "フィールド": {
    "king_escape_count": "相手玉の合法な逃走先の数（少ないほど寄せに近い）",
    "valid_defense_count": "有効な受けの数（少ないほど寄せに近い）",
    "independent_threat_count": "独立した脅威の数（多いほど攻めが多方向にある）",
    "attacker_reach_count": "相手玉へ届く攻め駒の数（多いほど寄せに近い）",
    "estimated_distance": "推定寄せ距離（手数。少ないほど良い。推定できなければ nullopt）"
  },
  "補足": "型を uint16_t にして重み付き和の溢れを防ぐ"
} */
struct FinishFeatures {
    std::uint16_t king_escape_count = 0;
    std::uint16_t valid_defense_count = 0;
    std::uint16_t independent_threat_count = 0;
    std::uint16_t attacker_reach_count = 0;
    std::optional<std::uint16_t> estimated_distance{};
};

/* {
  "責務": "FinishCandidate: 候補手1手と、その証明状態・寄せ特徴量の組",
  "フィールド": {
    "move": "候補の指し手",
    "proof": "証明状態",
    "features": "寄せ特徴量"
  }
} */
struct FinishCandidate {
    Move move{};
    ProofState proof = ProofState::Unknown;
    FinishFeatures features{};
};

/* {
  "責務": "FinishWeights: 寄せ特徴量の重みと、推定寄せ距離が不明なときの距離の代用値を保持する",
  "フィールド": {
    "king_escape": "逃走先1つあたりの減点",
    "valid_defense": "有効な受け1つあたりの減点",
    "independent_threat": "独立した脅威1つあたりの加点",
    "attacker_reach": "攻め駒1つあたりの加点",
    "distance": "推定寄せ距離1手あたりの減点",
    "unknown_distance_cap": "推定寄せ距離が nullopt のときに使う距離（この値で減点する）"
  },
  "補足": "既定値 1 と unknown_distance_cap の 32 は仮の値（#193）。重みの比較実験（#195 の対局ベンチマーク）による決定は未実施（依存: #195）"
} */
struct FinishWeights {
    std::uint16_t king_escape = 1;
    std::uint16_t valid_defense = 1;
    std::uint16_t independent_threat = 1;
    std::uint16_t attacker_reach = 1;
    std::uint16_t distance = 1;
    std::uint16_t unknown_distance_cap = 32;
};

/* {
  "責務": "finish_score: 寄せ特徴量と重みから、同じ証明状態の中で比べる整数の点数を求める",
  "処理": [
    "1: 逃走先・有効な受け・推定寄せ距離（不明なら unknown_distance_cap）は減点する",
    "2: 独立した脅威・攻め駒の到達数は加点する",
    "3: 重み付き和を int64 で求める（型の上限より小さいため溢れない）"
  ],
  "引数": {
    "features": "寄せ特徴量",
    "weights": "重み"
  },
  "戻り値": "点数（大きいほど寄せに近い）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::int64_t finish_score(const FinishFeatures& features, const FinishWeights& weights) noexcept;

/* {
  "責務": "select_finish_move: 候補手から寄せに最も近い1手を決定的に選ぶ",
  "処理": [
    "1: Disproved の候補を対象外とする",
    "2: 証明状態の順（ProvenWin を Unknown より優先）で比べる",
    "3: 同じ証明状態の中では finish_score の大きい手を選ぶ",
    "4: 同点は候補の並び順で先の手を選ぶ"
  ],
  "引数": {
    "candidates": "証明状態と特徴量を付けた候補手（順序は呼び出し側が決める）",
    "weights": "寄せ特徴量の重み"
  },
  "戻り値": "選んだ手。対象になる候補が無ければ nullopt",
  "副作用": "なし",
  "エラー": "なし（例外は出さない）"
} */
[[nodiscard]] std::optional<Move> select_finish_move(std::span<const FinishCandidate> candidates,
                                                     const FinishWeights& weights);

} /* namespace kadoka::finish */
