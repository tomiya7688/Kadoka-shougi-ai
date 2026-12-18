#pragma once

#include "kadoka/obake_kadoka/kadoka_reason.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaThoughtTrace": "1手の思考の軌跡（選んだ手、理由、予算、無駄な推論、記憶の更新）を観測可能な形で保持する" },
  "フィールド": {
    "engine_version": "Kadoka の版",
    "seed": "設定の seed",
    "decision_cycle": "対局開始からの提案の番号（拒否された再提出も1回と数える）",
    "retry_index": "同じ局面で拒否された回数",
    "rejected_usi": "この局面で拒否された手（USI）",
    "selected_usi": "提案した手（USI）",
    "reasons": "選択理由（reason code）",
    "candidate_count": "生成された候補数（拒否済みを除く前）",
    "eligible_before": "予算影響なしで評価に進んだ候補数",
    "eligible_after": "評価に進んだ候補数",
    "candidate_limit_before": "候補数の上限（無駄な推論の前）",
    "candidate_limit_after": "候補数の上限（無駄な推論の後）",
    "exploration_budget_before": "探索予算（無駄な推論の前）",
    "exploration_budget_after": "探索予算（無駄な推論の後）",
    "distraction_reasons": "無駄な推論の reason code（無ければ空）",
    "distraction_affected_selection": "無駄な推論が選択を変えたか",
    "memory_hit": "選んだ手の鍵に一局の経験があったか",
    "memory_preference": "選んだ手の鍵の好み（-100〜100）",
    "memory_update": "前の提案への記憶の更新（accepted / illegal / none）"
  },
  "補足": [
    "debug・training・analysis 用であり、通常の GUI は全文を表示しない",
    "台詞文字列は持たない。表示は KadokaPresenter が reason code から作る"
  ]
} */
struct KadokaThoughtTrace {
    std::string engine_version{};
    std::uint64_t seed{0};
    std::uint64_t decision_cycle{0};
    std::uint32_t retry_index{0};
    std::vector<std::string> rejected_usi{};
    std::string selected_usi{};
    std::vector<KadokaReason> reasons{};
    std::size_t candidate_count{0};
    std::size_t eligible_before{0};
    std::size_t eligible_after{0};
    std::uint32_t candidate_limit_before{0};
    std::uint32_t candidate_limit_after{0};
    std::uint32_t exploration_budget_before{0};
    std::uint32_t exploration_budget_after{0};
    std::vector<KadokaReason> distraction_reasons{};
    bool distraction_affected_selection{false};
    bool memory_hit{false};
    int memory_preference{0};
    std::string memory_update{"none"};

    /* {
      "責務": { "summary": "trace を1行の reason code 列にする（SearchResult.info 用）" },
      "処理": [
        "選択理由を reason code のまま並べる",
        "無駄な推論の reason code があれば続けて並べる",
        "カンマ区切りで連結する"
      ],
      "戻り値": { "line": "1行の文字列（理由が無ければ空）" },
      "補足": ["台詞には変換しない。ログ・検査で読むための形式"]
    } */
    [[nodiscard]] std::string summary() const;
};

} // namespace kadoka::shogi::obake_kadoka
