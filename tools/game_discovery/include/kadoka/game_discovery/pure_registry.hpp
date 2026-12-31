#pragma once

/* {
  "責務": {"PureDiscoveryRegistry": "学習と評価が実行できる Game Discovery の手法を Pure/Reference の機械名で登録する（#328、#317）"},
  "依存": ["kadoka_shogi_game_discovery（TabularRuleModel と EpisodeOptions）"]
} */

#include "kadoka/game_discovery/discovery_episode.hpp"

#include <span>
#include <string>
#include <string_view>

namespace kadoka::game_discovery {

/* {
  "責務": {"PureDiscoveryEntry": "1つの Pure/Reference 登録を保持する"},
  "フィールド": {
    "id": "機械名", "display_name": "表示名（Tomiya pure <手法名> AI）",
    "training_mode": "学習時の対局目的。情報利得の重みを決める", "evaluation_mode": "Frozen 評価時の対局目的"
  }
} */
struct PureDiscoveryEntry {
    std::string_view id;
    std::string_view display_name;
    DiscoveryMode training_mode;
    DiscoveryMode evaluation_mode;
};

/* {
  "責務": {"pure_discovery_entries": "登録済みの Pure/Reference の一覧を返す"},
  "処理": ["静的な登録表を返す"],
  "引数": {},
  "戻り値": {"entries": "登録の一覧"}
} */
[[nodiscard]] std::span<const PureDiscoveryEntry> pure_discovery_entries() noexcept;

/* {
  "責務": {"pure_discovery_options": "機械名と評価段階から、その手法のエピソード実行条件を作る"},
  "処理": ["1: 登録表から機械名を探す", "2: Frozen なら評価時、それ以外は学習時の対局目的を選ぶ", "3: モデル版に機械名を入れる"],
  "引数": {"id": "機械名", "phase": "評価段階", "max_interactions": "相互作用の上限"},
  "戻り値": {"options": "実行条件"},
  "エラー": {"std::invalid_argument": "未登録の機械名"}
} */
[[nodiscard]] EpisodeOptions pure_discovery_options(std::string_view id, EvaluationPhase phase,
                                                    std::uint64_t max_interactions);

} // namespace kadoka::game_discovery
