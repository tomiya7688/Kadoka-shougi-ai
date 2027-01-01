#pragma once

// {
//   責務: [攻撃の停滞（居玉だけが残る失敗）を手数の単位で予測し、停滞時に取る対応を選ぶ純粋関数を提供する（仕様 #341 §7）],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>

namespace kadoka::kanikani {

// 仮の値 #341: 攻撃の進展の基準（盤面の特徴量に依存しない入力の式の定数）
inline constexpr double kMovesPerAttackResource = 2.0; // 攻撃資源1つが支える手数
inline constexpr double kStallHorizonMoves = 10.0; // この手数以上先まで攻めが続けば停滞リスクは0
inline constexpr std::size_t kEmergencyArrivalMoves = 2; // 反撃が玉へ届くまでの手数がこれ以下なら緊急の玉の安全
inline constexpr std::size_t kMaxAttackFronts = 4; // 攻撃点の種類（3筋・5筋・7筋・その他の戦術的な点）の上限

/*
{
  "責務": { "StallInputs": "停滞予測の入力。盤面の特徴量（#217）から呼び出し側が数値に直して渡す" },
  "フィールド": {
    "remaining_attack_resources": "残りの攻撃資源（攻撃に使える駒の数）",
    "opponent_consolidation_moves": "相手が守備を固めるのに要する手数（1以上）",
    "counterattack_arrival_moves": "相手の反撃が玉へ届くまでの手数",
    "attack_fronts_left": "残りの攻撃点の数（0〜kMaxAttackFronts）"
  },
  "補足": ["各値は呼び出し側が決める。値の意味は仮の値 #341 の式による"]
}
*/
struct StallInputs {
    std::size_t remaining_attack_resources = 0;
    std::size_t opponent_consolidation_moves = 1;
    std::size_t counterattack_arrival_moves = 0;
    std::size_t attack_fronts_left = 1;
};

/*
{
  "責務": { "StallForecast": "停滞予測の結果を保持する" },
  "フィールド": {
    "moves_until_stall": "攻めが止まるまでの予測手数 [0, ∞)",
    "stall_risk": "AttackStallRisk [0,1]"
  }
}
*/
struct StallForecast {
    double moves_until_stall = 0.0;
    double stall_risk = 0.0;
};

/*
{
  "責務": { "StallResponse": "停滞リスクが高い時に取る対応の種類（仕様 #341 §7）を表す" },
  "値": {
    "Continue": "停滞リスクが閾値未満。攻めを続ける",
    "EmergencyKingSafety": "反撃が近い。玉の安全を最優先にする",
    "ChangeAttackFront": "別の攻撃点へ攻めを移す",
    "StructureConversion": "攻めの形を別の構えへ変える",
    "Simplification": "駒を交換して局面を単純にする"
  }
}
*/
enum class StallResponse : unsigned char {
    Continue,
    EmergencyKingSafety,
    ChangeAttackFront,
    StructureConversion,
    Simplification,
};

// {
//   責務: [forecast_stall: 攻めが止まるまでの予測手数と停滞リスクを求める],
//   処理: [1: 入力を検査する] [2: 攻めが止まるまでの手数を資源と相手の固めの小さい方とする] [3: 停滞リスクを 1 - 手数 / kStallHorizonMoves を [0,1] に丸めた値とする],
//   引数: [inputs: 停滞予測の入力],
//   戻り値: [forecast: 予測手数と停滞リスク],
//   副作用: [なし],
//   エラー: [opponent_consolidation_moves が0、または attack_fronts_left が kMaxAttackFronts を超える時は invalid_argument]
// }
[[nodiscard]] StallForecast forecast_stall(const StallInputs& inputs);

// {
//   責務: [select_stall_response: 停滞リスクに応じて取る対応を決める],
//   処理: [1: 停滞リスクが stall_high 未満なら Continue] [2: 反撃が近ければ EmergencyKingSafety] [3: 攻撃点が2以上あれば ChangeAttackFront] [4: 資源が1以上なら StructureConversion] [5: それ以外は Simplification],
//   引数: [inputs: 停滞予測の入力] [forecast: forecast_stall の結果] [stall_high: 停滞とみなすリスクの閾値（仮の値 #341、既定 0.6）],
//   戻り値: [response: 取る対応],
//   副作用: [なし],
//   エラー: [stall_high が [0,1] の外か非有限なら invalid_argument。inputs が不正なら forecast_stall と同じ]
// }
[[nodiscard]] StallResponse select_stall_response(const StallInputs& inputs, const StallForecast& forecast,
                                                  double stall_high = 0.6); // 仮の値 #341

} // namespace kadoka::kanikani
