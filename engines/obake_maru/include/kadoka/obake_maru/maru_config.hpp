#pragma once

#include <cstdint>
#include <string>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruWeights": "局所評価の係数を表す。正しい駒価値表は持たず、盤面の素朴な感覚だけを係数にする" },
  "フィールド": {
    "capture_bonus": "何かを取れたという出来事への加点。取った駒の種類は見ない",
    "promotion_bonus": "成る手への加点",
    "forward_bonus": "前へ進む手への小さな加点",
    "attack_bonus": "移動先が敵駒に隣接する手への加点",
    "abundance_bias": "動かす駒の種類が多く見えるときの加点（「歩はたくさんいるのだ！」）",
    "scarcity_bias": "動かす駒の種類が 1 枚しか見えないときの加点（希少感。駒価値には使わない）",
    "king_pressure_bonus": "移動先が敵玉に隣接する手への加点",
    "self_loss_penalty": "移動先が敵駒に隣接する非玉の手への減点（すぐ取られそうな手）",
    "king_danger_penalty": "玉を敵駒に隣接する場所へ動かす手への減点",
    "check_response_bonus": "王手を受けている時、その手で王手が解けることへの加点（加点のみで、候補を除く条件にはしない）",
    "intuition_amplitude": "seed 由来のノイズ（±この値）の振れ幅"
  },
  "補足": [
    "係数は学習で更新しない",
    "既定値は設計上の仮の値で、実測で調整する（#203）"
  ]
}
*/
struct MaruWeights {
    double capture_bonus = 30.0;        // 仮の値（#203）
    double promotion_bonus = 5.0;       // 仮の値（#203）
    double forward_bonus = 2.0;         // 仮の値（#203）
    double attack_bonus = 8.0;          // 仮の値（#203）
    double abundance_bias = 3.0;        // 仮の値（#203）
    double scarcity_bias = 2.0;         // 仮の値（#203）
    double king_pressure_bonus = 10.0;  // 仮の値（#203）
    double self_loss_penalty = 12.0;    // 仮の値（#203）
    double king_danger_penalty = 6.0;   // 仮の値（#203）
    double check_response_bonus = 40.0; // 仮の値（#203）
    double intuition_amplitude = 4.0;   // 仮の値（#203）
};

/*
{
  "責務": { "MaruConfig": "まるの版番号・seed・係数・知識の範囲・思考予算・再試行上限をまとめて表す" },
  "フィールド": {
    "algorithm_version": "アルゴリズムの版。旧版を benchmark fixture として残すために記録する",
    "config_version": "設定の版。共通メタデータ（#22）の対応先",
    "seed": "決定論的な乱数の基になる値。同じ版・設定・局面・再試行履歴・seed なら同じ提案列を返す",
    "weights": "局所評価の係数",
    "sliding_ignores_blockers": "真なら、敵駒で止まる利きを見落とすことがある（違法手を意図的に作る知識）。自駒で止まることは常に知っている",
    "enemy_blocker_miss_permille": "敵駒で止まる滑りを見落とす千分率（seed 由来）。違法手の意図的な割合を決める",
    "drops_ignore_restrictions": "真なら、二歩を見落とすことがある（違法な打ちを作る知識）。行き所のない駒の制限は常に知っている",
    "nifu_miss_permille": "自分の歩がある筋で、二歩を見落とす千分率（seed 由来）",
    "budget_steps": "1 手の思考予算（step 数）。観測・候補生成・候補評価・Fruit Thought が消費する",
    "observe_step_cost": "観測 1 回の消費 step",
    "generate_step_cost": "候補生成 1 回の消費 step",
    "scoring_step_cost": "候補 1 件の評価の消費 step",
    "fruit_thought_enabled": "真なら Fruit Thought（りんご・なし）が発火し得る",
    "fruit_fire_permille": "候補評価の前に Fruit Thought が発火する千分率",
    "apple_cost": "りんごを考える消費 step",
    "pear_cost": "なしを考える消費 step",
    "compare_cost": "果物を比べる消費 step",
    "compare_permille": "りんごまたはなしの後に比べるを続ける千分率",
    "abundance_threshold": "同種の駒がこの枚数以上見えると「たくさん」と感じる枚数",
    "max_attempts_per_turn": "1 手で提案し直せる最大回数（違法手の拒否を含む）"
  },
  "補足": [
    "学習で値を更新しない",
    "予算・発火率・係数の既定値は仮の値で、実測後に定義する（#203）",
    "時間制限（TimeLimit）は再現性のため使わず、step 予算だけで思考量を決める（#203）"
  ]
}
*/
struct MaruConfig {
    std::string algorithm_version = "obake-maru-v1";
    std::string config_version = "maru-config-v1";
    std::uint64_t seed = 203; // 既定の seed（#203）
    MaruWeights weights{};
    bool sliding_ignores_blockers = true;
    std::uint32_t enemy_blocker_miss_permille = 300; // 仮の値（#203）
    bool drops_ignore_restrictions = true;
    std::uint32_t nifu_miss_permille = 300; // 仮の値（#203）
    std::uint32_t budget_steps = 40;        // 仮の値（#203）
    std::uint32_t observe_step_cost = 1;
    std::uint32_t generate_step_cost = 1;
    std::uint32_t scoring_step_cost = 1;
    bool fruit_thought_enabled = true;
    std::uint32_t fruit_fire_permille = 250; // 仮の値（#203）
    std::uint32_t apple_cost = 14;           // 仮の値（#203）
    std::uint32_t pear_cost = 17;            // 仮の値（#203）
    std::uint32_t compare_cost = 11;         // 仮の値（#203）
    std::uint32_t compare_permille = 500;    // 仮の値（#203）
    std::uint32_t abundance_threshold = 4;   // 仮の値（#203）
    std::uint32_t max_attempts_per_turn = 4; // 仮の値（#203）
};

/*
{
  "責務": { "validate_maru_config": "設定値が範囲内かを検査し、外れていれば例外で知らせる" },
  "処理": [
    "版の名前が空でないかを確かめる",
    "千分率の値が 1000 以下かを確かめる",
    "再試行上限が 1 以上かを確かめる"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "版の名前が空、千分率が 1000 を超える、または再試行上限が 0" }
}
*/
void validate_maru_config(const MaruConfig& config);

} // namespace kadoka::shogi::obake_maru
