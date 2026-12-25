#pragma once

/* {
  "責務": "Specialty AIの評価キャッシュの鍵（DecisionKey）を、局面SFEN・EpisodeStateのdigest・Objective設定のhashの組で表す",
  "依存": ["kadoka_shogi_specialty（SpecialtyConfig・specialty_config_hash）", "kadoka_shogi_core（Position）"]
} */

#include "kadoka/position.hpp"
#include "kadoka/specialty/specialty_config.hpp"

#include <cstdint>
#include <string>

namespace kadoka::specialty {

/* {
  "責務": "DecisionKey: 同じ評価結果を再利用してよい条件（局面・対局状態・設定）の組を表す。SFENだけをキーにしない",
  "フィールド": {
    "position_sfen": "局面のSFEN（Position::to_sfen の結果）",
    "episode_digest": "EpisodeState の digest（呼び出し側が対局状態から求める値）",
    "objective_config_hash": "Objective設定の config hash（specialty_config_hash の値）"
  },
  "副作用": "なし",
  "エラー": "なし",
  "補足": "履歴依存のObjectiveでは、局面が同じでも対局状態が違えば別の決定として扱う"
} */
struct DecisionKey {
    std::string position_sfen;
    std::uint64_t episode_digest{0};
    std::uint64_t objective_config_hash{0};

    /* {
      "責務": "等価判定: 3つの成分がすべて一致するときだけ同じ鍵とする",
      "引数": { "other": "比較する鍵" },
      "戻り値": "一致すれば true",
      "副作用": "なし",
      "エラー": "なし"
    } */
    bool operator==(const DecisionKey& other) const {
        return position_sfen == other.position_sfen && episode_digest == other.episode_digest &&
               objective_config_hash == other.objective_config_hash;
    }
};

/* {
  "責務": "make_decision_key: 局面・対局状態の digest・設定から DecisionKey を作る",
  "処理": [
    "局面を to_sfen で文字列にする",
    "設定を specialty_config_hash で hash にする",
    "digest と合わせて DecisionKey にする"
  ],
  "引数": {
    "position": "評価する局面（手前の局面）",
    "episode_digest": "対局状態の digest",
    "config": "Objective設定"
  },
  "戻り値": "局面・対局状態・設定の組を表す DecisionKey",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "設定が違えば hash が変わるため、同じ局面でも別の鍵になる"
} */
[[nodiscard]] DecisionKey make_decision_key(const shogi::Position& position, std::uint64_t episode_digest,
                                            const SpecialtyConfig& config);

/* {
  "責務": "canonical_decision_key: DecisionKey を一意な文字列にする（キャッシュの map のキーやログに使う）",
  "処理": [
    "SFEN を先頭に置く",
    "digest と hash を16桁の小文字16進数にする",
    "区切り記号 | で連結する"
  ],
  "引数": { "key": "文字列にする DecisionKey" },
  "戻り値": "同じ鍵には必ず同じ文字列。例: sfen|0123456789abcdef|0123456789abcdef",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "SFEN には | が現れないため、区切りは一意に読み戻せる"
} */
[[nodiscard]] std::string canonical_decision_key(const DecisionKey& key);

} // namespace kadoka::specialty
