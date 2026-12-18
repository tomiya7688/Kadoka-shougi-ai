#pragma once

#include "kadoka/obake_kadoka/kadoka_candidate_generator.hpp"
#include "kadoka/obake_kadoka/kadoka_config.hpp"
#include "kadoka/obake_kadoka/kadoka_distraction.hpp"
#include "kadoka/obake_kadoka/kadoka_episode_memory.hpp"
#include "kadoka/obake_kadoka/kadoka_random.hpp"
#include "kadoka/obake_kadoka/kadoka_reason.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaDecision": "候補選択の結果と、選んだ根拠（reason・予算・記憶の影響）を保持する" },
  "フィールド": {
    "candidate_index": "選ばれた候補の添字（候補列の中）",
    "candidate": "選ばれた候補",
    "score": "選ばれた候補の合計点",
    "reasons": "選んだ理由の reason code（ManyPlaces・CanCapture・SelectedHere の順）",
    "eligible_before": "予算影響なしで評価に進んだ候補数",
    "eligible_after": "無駄な推論の影響を受けた後で評価に進んだ候補数",
    "limit_before": "候補数の上限（無駄な推論の前）",
    "limit_after": "候補数の上限（無駄な推論の後）",
    "budget_before": "探索予算（無駄な推論の前）",
    "budget_after": "探索予算（無駄な推論の後）",
    "distraction_affected": "無駄な推論が無ければ選ばれなかったはずの手が選ばれたか",
    "memory_hit": "選んだ候補の鍵に経験があったか",
    "memory_preference": "選んだ候補の鍵の好み（-100〜100）"
  }
} */
struct KadokaDecision {
    std::size_t candidate_index{0};
    KadokaCandidate candidate{};
    std::int32_t score{0};
    std::vector<KadokaReason> reasons{};
    std::size_t eligible_before{0};
    std::size_t eligible_after{0};
    std::uint32_t limit_before{0};
    std::uint32_t limit_after{0};
    std::uint32_t budget_before{0};
    std::uint32_t budget_after{0};
    bool distraction_affected{false};
    bool memory_hit{false};
    int memory_preference{0};
};

/* {
  "責務": { "KadokaBrain": "候補手の列から、知覚の特徴・一局の経験・無駄な推論の影響を合わせて1手を選ぶ" },
  "処理": [
    "候補ごとに基礎点（取れる・到達マス数・小さな前進の好み・乱数の揺れ）を付ける",
    "一局の経験の好みを、設定の係数で点へ換算する（減点は探索の抽選で無視できる）",
    "基礎点の上位 candidate_limit 件を評価に進める（無駄な推論があれば上限を減らす）",
    "評価に進んだ中で合計点が最大の候補を選ぶ（同点は添字の小さい方）"
  ],
  "補足": [
    "候補の反映の順序は生成順で決まり、同じ seed と入力なら同じ結果になる",
    "reason code は台詞ではなく安定した英字の値で返す"
  ]
} */
class KadokaBrain {
  public:
    /* {
      "責務": { "choose": "候補列から1手を選び、その根拠を返す" },
      "処理": [
        "各候補の基礎点と記憶の好みを計算し、減点の探索抽選を行う",
        "無駄な推論の前と後の評価対象を決め、選択を2通り求める",
        "後の選択を採用し、理由（ManyPlaces・CanCapture・SelectedHere）を付ける"
      ],
      "引数": {
        "candidates": "拒否済みを除いた候補の列（空であってはならない）",
        "memory": "一局の経験。読み取りのみ",
        "config": "係数と予算",
        "rng": "揺れと探索抽選に使う乱数",
        "distraction": "この手番の無駄な推論の結果"
      },
      "戻り値": { "decision": "選択結果" },
      "副作用": { "rng": "候補ごとに揺れと探索抽選で乱数を消費する" },
      "エラー": { "std::invalid_argument": "候補列が空の時" }
    } */
    [[nodiscard]] KadokaDecision choose(const std::vector<KadokaCandidate>& candidates,
                                        const KadokaEpisodeMemory& memory, const KadokaConfig& config,
                                        KadokaRandom& rng, const KadokaDistractionOutcome& distraction) const;
};

} // namespace kadoka::shogi::obake_kadoka
