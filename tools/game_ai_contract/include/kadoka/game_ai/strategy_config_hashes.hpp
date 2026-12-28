#pragma once

#include "kadoka/best/manifest.hpp"
#include "kadoka/game_ai/game_ai_contract.hpp"

#include <map>
#include <string>

namespace kadoka::game_ai {

/* {
  "責務": "StrategyConfigHashes: 手法を競技個体として登録する時の3つの設定 hash を表す",
  "フィールド": [
    "search_config_hash: 制限と手法の設定の hash",
    "orchestrator_config_hash: orchestrator の設定の hash（orchestrator がなければ空 map の hash）",
    "time_control_config_hash: 制限だけの hash"
  ],
  "補足": "項目名は kadoka::best::Participant と一致させる。#205 の手法 manifest との接続は未実装（依存: #205、#209）"
}
*/
struct StrategyConfigHashes {
    std::string search_config_hash;
    std::string orchestrator_config_hash;
    std::string time_control_config_hash;
};

/* {
  "責務": "strategy_config_hashes: 制限・手法の設定・orchestrator の設定から3つの設定 hash を計算する",
  "処理": [
    "1: search_config_map の結果を hash にする",
    "2: orchestrator の設定を hash にする",
    "3: limits_config_map の結果を hash にする"
  ],
  "引数": [
    "limits: 登録する個体の既定の制限",
    "technique_settings: 手法を構築する時に固定した設定（固定の seed を含む）",
    "orchestrator_settings: orchestrator の設定。orchestrator がなければ空"
  ],
  "戻り値": "3つの設定 hash",
  "副作用": "なし",
  "エラー": "手法の設定のキーが limits. で始まる、制限の時間が負、または不正な UTF-8 なら std::invalid_argument"
}
*/
[[nodiscard]] inline StrategyConfigHashes
strategy_config_hashes(const DecisionLimits& limits, const std::map<std::string, std::string>& technique_settings,
                       const std::map<std::string, std::string>& orchestrator_settings = {}) {
    return {kadoka::best::compute_config_hash(search_config_map(limits, technique_settings)),
            kadoka::best::compute_config_hash(orchestrator_settings),
            kadoka::best::compute_config_hash(limits_config_map(limits))};
}

} /* namespace kadoka::game_ai */
