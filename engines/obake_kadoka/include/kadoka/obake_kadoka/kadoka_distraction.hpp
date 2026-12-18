#pragma once

#include "kadoka/obake_kadoka/kadoka_config.hpp"
#include "kadoka/obake_kadoka/kadoka_random.hpp"
#include "kadoka/obake_kadoka/kadoka_reason.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaDistractionOutcome": "1手の無駄な推論の結果（発生したか、思考の種類、推論予算への影響）を保持する" },
  "フィールド": {
    "occurred": "この手番で無駄な推論が起きたか",
    "reasons": "起きた思考の reason code の列（みかん等）",
    "candidate_cut": "検討候補数を減らす量（起きた時だけ有効）",
    "exploration_cost": "探索予算から引く量（起きた時だけ有効）"
  },
  "補足": ["将棋のルール推定には関係しない。KadokaEpisodeMemory へは渡さない"]
} */
struct KadokaDistractionOutcome {
    bool occurred{false};
    std::vector<KadokaReason> reasons{};
    std::uint32_t candidate_cut{0};
    std::uint32_t exploration_cost{0};
};

/* {
  "責務": { "KadokaDistraction": "将棋と無関係な一時的な思考（みかん等）を、seed と設定から再現可能に発生させる" },
  "処理": [
    "無効なら何もしない",
    "発生確率で抽選する",
    "発生した時は思考の並びを抽選し、推論予算への影響を設定から取る"
  ],
  "補足": [
    "乱数は KadokaRandom から受け取り、同じ seed と同じ手番列なら同じ発生列になる",
    "メモリ（KadokaEpisodeMemory）を引数に取らないため、無関係な因果を記憶へ書けない構造にしている"
  ]
} */
class KadokaDistraction {
  public:
    /* {
      "責務": { "roll": "この手番の無駄な推論の発生を抽選する" },
      "処理": [
        "無効なら発生なしを返す",
        "発生確率で抽選する",
        "発生時は [みかんある] だけ、または [みかんある・みかん食べる・おいしい] の並びを選ぶ"
      ],
      "引数": {
        "rng": "抽選に使う乱数",
        "config": "有効フラグ、確率、予算への影響"
      },
      "戻り値": { "outcome": "発生の結果" },
      "副作用": { "rng": "有効な時は必ず1回以上乱数を消費する" }
    } */
    [[nodiscard]] KadokaDistractionOutcome roll(KadokaRandom& rng, const KadokaConfig& config) const;
};

} // namespace kadoka::shogi::obake_kadoka
