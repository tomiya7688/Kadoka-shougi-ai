#pragma once

/* {
  "責務": { "攻撃性能の集計（#195）": "対局結果を攻撃側の勝ち・負け・引き分け・未確定に分け、未確定を分母から除いた勝率と Wilson 95% 信頼区間を出す" },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "合格閾値は初回測定後に決める。ここでは閾値を持たない",
    "基準探索との比較と固定 SFEN 集合の対局は未実施（doc/ai/tsumeru_yatsu/ に記録）"
  ]
} */

#include <cstddef>
#include <vector>

namespace kadoka::tsumeru {

/* {
  "責務": { "GameResult": "1局の結果（攻撃側の視点）を表す" },
  "値": {
    "AttackWin": "攻撃側の勝ち",
    "AttackLoss": "攻撃側の負け",
    "Draw": "引き分け",
    "Unknown": "判定できなかった（分母から除く）"
  }
} */
enum class GameResult {
    AttackWin,
    AttackLoss,
    Draw,
    Unknown,
};

/* {
  "責務": { "AttackMetrics": "集計結果（件数・勝率・信頼区間）を保持する" },
  "フィールド": {
    "wins": "攻撃側の勝ち数",
    "losses": "攻撃側の負け数",
    "draws": "引き分け数",
    "unknowns": "未確定の数（分母から除く）",
    "win_rate": "勝ち ÷ (勝ち+負け+引き分け)。分母が 0 なら 0",
    "ci_low": "Wilson 95% 信頼区間の下限",
    "ci_high": "Wilson 95% 信頼区間の上限"
  }
} */
struct AttackMetrics {
    std::size_t wins = 0;
    std::size_t losses = 0;
    std::size_t draws = 0;
    std::size_t unknowns = 0;
    double win_rate = 0.0;
    double ci_low = 0.0;
    double ci_high = 1.0;
};

/* {
  "責務": { "compute_attack_metrics": "対局結果の列から勝率と Wilson 95% 信頼区間を求める" },
  "処理": [
    "結果を数え、未確定を除いた件数 n を求める",
    "n が 0 なら勝率 0、信頼区間は [0, 1] とする",
    "n が 1 以上なら、勝率 p と z = 1.959963984540054 から Wilson の区間を求める"
  ],
  "引数": { "results": "対局結果の列（攻撃側の視点）" },
  "戻り値": { "metrics": "集計結果" },
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] AttackMetrics compute_attack_metrics(const std::vector<GameResult>& results);

} // namespace kadoka::tsumeru
