#pragma once

/* {
  "責務": { "根の手の評価（#193）": "証明済みの勝ちを最上位の層にし、未証明の脅威と駒の価値を下位の層として、探索の RootScorer を作る" },
  "依存": ["mate_proof.hpp（詰み証明）", "kadoka/tsumeru/search_contract.hpp（RootScorer）", "alpha_beta::Evaluator（駒の価値）"],
  "補足": [
    "層の順は 証明済み勝ち > 未証明の詰めろ > それ以外。層の中で駒の価値の差を比べる",
    "駒の価値の重みは比較実験で決める（未実施。doc/ai/tsumeru_yatsu/ に記録）",
    "手番側の視点の値を返す"
  ]
} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"
#include "kadoka/tsumeru/search_contract.hpp"

#include <cstdint>

namespace kadoka::tsumeru {

/* {
  "責務": { "ScoreTier": "根の手の層（証明の強さ）を表す" },
  "値": {
    "Unproven": "証明できなかった（未確定を含む）",
    "MateThreat": "防御側がパスすれば N 手詰み（詰めろ）",
    "Proven": "証明済みの勝ち（王手の詰み、または全防御応手に対する必至）"
  }
} */
enum class ScoreTier : std::uint8_t {
    Unproven = 0,
    MateThreat = 1,
    Proven = 2,
};

/* {
  "責務": { "kTierWidth": "層の幅。駒の価値の差がこの幅を超えないように clamp する" },
  "補足": ["仮の値 #193（比較実験で決める）"]
} */
inline constexpr int kTierWidth = 10000000; // 仮の値 #193（層の幅）

/* {
  "責務": { "MaterialMode": "層の中で駒の価値の差をどの局面で測るかを表す（重みの比較実験 #193 で選ぶ）" },
  "値": {
    "None": "駒の価値を使わない（層だけで比べ、同点は探索の seed で解消する）",
    "AfterMove": "根の手を指した直後の局面の駒の差（1手先）",
    "WorstReply": "根の手の後、防御側の全応手のうち攻め側に最も不利な局面の駒の差（2手先の最悪値）"
  },
  "補足": ["正の重みを掛けるだけでは同じ手が選ばれるため（argmax が変わらない）、重みの候補はこの3つの測り方で比べる"]
} */
enum class MaterialMode : std::uint8_t {
    None,
    AfterMove,
    WorstReply,
};

/* {
  "責務": { "ScoringConfig": "根の手の評価の設定（詰みまでの手数・証明の予算・駒の測り方）を保持する" },
  "フィールド": {
    "mate_moves": "詰みまでの攻め側の手数 N（既定 3。仮の値 #193）",
    "budget": "1回の証明探索のノード上限",
    "material_mode": "駒の価値の測り方（既定 WorstReply。#193 の比較実験の結果で選ぶ）"
  }
} */
struct ScoringConfig {
    unsigned mate_moves = 3; // 仮の値 #193（N=3）
    ProofBudget budget{};
    MaterialMode material_mode = MaterialMode::WorstReply;
};

/* {
  "責務": { "tier_score": "層と駒の価値の差から、探索に使う評価値を作る" },
  "処理": [
    "駒の価値の差を ±(kTierWidth/2 - 1) に clamp する",
    "層 × kTierWidth に clamp 後の差を足す"
  ],
  "引数": {
    "tier": "根の手の層",
    "material_delta": "手番側から見た駒の価値の差"
  },
  "戻り値": { "score": "評価値（層が高いほど大きい）" },
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] int tier_score(ScoreTier tier, int material_delta);

/* {
  "責務": { "make_tsumeru_scorer": "証明の層と駒の価値から RootScorer を作る" },
  "処理": [
    "prove_after_move で根の手の全防御応手に対する N 手詰みを調べ、証明できれば Proven",
    "証明できなければ、防御側をパスさせた局面で prove_mate_in を調べ、証明できれば MateThreat",
    "それ以外は Unproven。駒の価値は手番側の視点で、evaluator の値を反転して使う",
    "層と駒の価値を tier_score で合成して返す"
  ],
  "引数": {
    "config": "詰みまでの手数と証明の予算",
    "evaluator": "駒の価値の評価関数（呼び出し中は寿命が尽きないこと）"
  },
  "戻り値": { "scorer": "search_root に渡す RootScorer（例外を投げず、候補を除外しない）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "N が 0、または予算が 0（評価時に投げる）" }
} */
[[nodiscard]] RootScorer make_tsumeru_scorer(ScoringConfig config, const alpha_beta::Evaluator& evaluator);

} // namespace kadoka::tsumeru
