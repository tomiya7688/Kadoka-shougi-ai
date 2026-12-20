#pragma once

// {
//   責務: [カニカニ銀の専門領域（Crab Territory）の特徴量・状態・攻撃モデルを、局面と手番側から決定的に計算する],
//   依存: [kadoka_shogi_core（局面・駒の配置・持ち駒）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

namespace kadoka::kanikani {

// 仮の値 #341: 専門領域の判定と攻撃モデルの重み。League での自動調整前の初期値
/*
{
  "責務": { "TerritoryThresholds": "専門領域の信頼度の境界値を保持する" },
  "フィールド": {
    "high": "この値以上は高信頼（専門の手を最大限使う）。仮の値 #341",
    "low": "この値未満は低信頼（汎用探索へ fallback する）。仮の値 #341",
    "stall_high": "攻撃停滞リスクがこの値以上ならRETREAT_OR_CONVERTとする。仮の値 #341",
    "entry_tolerance_cp": "専門手を選ぶ時の評価損の上限（centipawn）。League で調整する。仮の値 #341"
  },
  "補足": ["値は実測前の初期値で、変えた時は設定の hash も変える"]
}
*/
struct TerritoryThresholds {
    double high = 0.6;           // 仮の値 #341
    double low = 0.3;            // 仮の値 #341
    double stall_high = 0.6;     // 仮の値 #341
    int entry_tolerance_cp = 50; // 仮の値 #341
};

/*
{
  "責務": { "CrabFeatures": "手番側から見たカニカニ銀の構造の生の数値を保持する" },
  "フィールド": {
    "claws_at_post": "4六/6六（相対段6）に居る自分の銀の数（0〜2）",
    "silvers_advanced": "相対段7以下（相手陣寄り）へ進んだ自分の銀の数（0〜2）",
    "king_home": "玉が5九（相対段9）に居るか",
    "golds_home": "4九・6九に居る自分の金の数（0〜2）",
    "long_piece": "自分の飛・角（成りを含む）が盤上か持ち駒にあるか",
    "units_attacking": "相対段7以下にある自分の攻撃駒（銀・飛・角・桂）の数",
    "dual_claw_support": "前進した銀の周囲にある自分の駒の数（support edge の数）",
    "center_blocked": "相手の金・銀・歩が5筋の相対段4〜6にあるか（中央封鎖）",
    "front_count": "3・5・7筋のいずれかに攻撃駒がある筋の数（0〜3）",
    "defenders_near_king": "玉の周囲にある自分の駒の数",
    "opponent_defenders": "相手の金・銀・歩のうち相対段4〜6にある数（統合の強さ）",
    "opponent_units_home": "相手の攻撃駒（銀・飛・角・桂）のうち相対段6以上（自陣側）にある数",
    "attacker_in_enemy_zone": "自分の銀・飛・角・桂が相手陣（相対段3以内）にあるか",
    "resources_in_hand": "持ち駒の銀・飛・角・桂の合計"
  },
  "補足": ["相対段は手番側から見た段（先手は段そのまま、後手は10-段）"]
}
*/
struct CrabFeatures {
    int claws_at_post = 0;
    int silvers_advanced = 0;
    bool king_home = false;
    int golds_home = 0;
    bool long_piece = false;
    int units_attacking = 0;
    int dual_claw_support = 0;
    bool center_blocked = false;
    int front_count = 0;
    int defenders_near_king = 0;
    int opponent_defenders = 0;
    int opponent_units_home = 0;
    bool attacker_in_enemy_zone = false;
    int resources_in_hand = 0;
};

/*
{
  "責務": { "CrabState": "カニカニ銀の攻撃段階（仕様の11状態）を表す" },
  "値": {
    "SPAWNING": "カニカニ銀へ入れる序盤",
    "CLAW_FORMING": "二枚銀の前進中",
    "TWO_CLAWS": "二枚銀が攻撃位置へ揃った",
    "CENTERING": "飛角桂を中央攻撃へ統合中",
    "PINCHING": "複数の攻撃点で圧力をかけている",
    "BREAKTHROUGH": "攻撃駒が相手陣へ入った",
    "BLOCKED": "中央を厚く受けられ、他の前線が無い",
    "SIDE_ATTACK": "中央が封鎖され、3・7筋等へ攻撃点を変えた",
    "RETREAT_OR_CONVERT": "攻撃停滞の予測が高く、撤退または構造転換を選ぶ",
    "DESCENDANT": "カニカニ銀の系譜（kani_origin）を持つが構造が薄い",
    "OUTSIDE": "専門領域外（低信頼）"
  },
  "補足": ["状態は判定順（OUTSIDE → BREAKTHROUGH → RETREAT_OR_CONVERT → BLOCKED・SIDE_ATTACK → PINCHING → CENTERING → TWO_CLAWS → CLAW_FORMING → DESCENDANT → SPAWNING）で一意に決まる"]
}
*/
enum class CrabState : unsigned char {
    Spawning,
    ClawForming,
    TwoClaws,
    Centering,
    Pinching,
    Breakthrough,
    Blocked,
    SideAttack,
    RetreatOrConvert,
    Descendant,
    Outside,
};

/*
{
  "責務": { "CrabAnalysis": "1つの局面を手番側から見た専門領域の評価結果をまとめて保持する" },
  "フィールド": {
    "features": "生の特徴量",
    "affinity": "KaniKaniAffinity C(position) の値 [0,1]",
    "stall_risk": "AttackStallRisk [0,1]（攻撃が進展せず居玉だけが残る危険）",
    "king_exposure": "KingExposure [0,1]",
    "breakthrough_probability": "BreakthroughProbability の代理値 [0,1]",
    "initiative": "Initiative の代理値 [0,1]",
    "multi_front_pressure": "MultiFrontPressure [0,1]",
    "dual_claw": "DualClaw 協調の評価 [0,1]",
    "counterattack_risk": "CounterattackRisk [0,1]",
    "utility": "CrabAttackUtility（符号付き、範囲はおおむね [-3,4]）",
    "state": "判定された CrabState"
  },
  "補足": ["全ての値は決定的な式で計算し、乱数や時刻を使わない"]
}
*/
struct CrabAnalysis {
    CrabFeatures features{};
    double affinity = 0.0;
    double stall_risk = 0.0;
    double king_exposure = 0.0;
    double breakthrough_probability = 0.0;
    double initiative = 0.0;
    double multi_front_pressure = 0.0;
    double dual_claw = 0.0;
    double counterattack_risk = 0.0;
    double utility = 0.0;
    CrabState state = CrabState::Outside;
};

// {
//   責務: [extract_features: 手番側 color から見たカニカニ銀の生の特徴量を数える],
//   処理: [1: 盤上の駒を1マスずつ見て、自分と相手の駒を相対段で分類する] [2: 持ち駒の攻撃駒を数える] [3: 玉の周囲の駒を数える],
//   引数: [position: 局面（変更しない）] [color: 視点の手番側],
//   戻り値: [features: 生の特徴量],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] CrabFeatures extract_features(const shogi::Position& position, shogi::Color color);

// {
//   責務: [affinity_of: KaniKaniAffinity C(position) を [0,1] の重み付き和で求める],
//   処理: [1: 二枚銀の配置・玉の居玉・金の配置・飛角の有無を重み付けする] [2: 0〜1に丸める],
//   引数: [features: 生の特徴量],
//   戻り値: [affinity: 専門領域への所属度 [0,1]],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double affinity_of(const CrabFeatures& features);

// {
//   責務: [analyze_crab: 局面を color の視点で専門領域・攻撃モデル・状態に分析する],
//   処理: [1: 特徴量を数える] [2: 二枚銀の協調・多正面・玉の危険・停滞を式で求める] [3: CrabAttackUtility を求める] [4: 状態を判定順で決める],
//   引数: [position: 局面（変更しない）] [color: 視点の手番側] [kani_origin: カニカニ銀の系譜を持つか] [thresholds: 境界値],
//   戻り値: [analysis: 分析結果],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] CrabAnalysis analyze_crab(const shogi::Position& position, shogi::Color color, bool kani_origin,
                                        const TerritoryThresholds& thresholds);

// {
//   責務: [territory_is_low: 専門領域の信頼度が低く、汎用探索へ fallback すべきかを判定する],
//   引数: [affinity: 専門領域への所属度] [thresholds: 境界値],
//   戻り値: [low: affinity が low 未満なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool territory_is_low(double affinity, const TerritoryThresholds& thresholds);

// {
//   責務: [state_name: CrabState を固定の英字名にする（info と telemetry 用）],
//   引数: [state: 状態],
//   戻り値: [name: 英字名（例: "TWO_CLAWS"）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] const char* state_name(CrabState state) noexcept;

// {
//   責務: [specialist_elo_delta: territory 内の専門AIと汎用基準のレーティング差を求める],
//   引数: [rating_specialist: 専門AIのレーティング] [rating_general_baseline: 汎用基準のレーティング],
//   戻り値: [delta: Rating_specialist - Rating_general_baseline],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double specialist_elo_delta(double rating_specialist, double rating_general_baseline);

// {
//   責務: [PromotionEvidence: 昇格判定に必要な集計値を保持する],
//   フィールド: [elo_delta_in_territory: territory 内の Specialist Elo Delta] [branch_coverage: 検査した定石枝の割合 [0,1]] [known_refutations_unhandled: 未対応の既知の反駁の数] [outside_fallback_safe: territory 外で汎用 fallback が安全だったか] [fixed_compute_and_time: 固定 compute と固定 time control で測ったか]
// }
struct PromotionEvidence {
    double elo_delta_in_territory = 0.0;
    double branch_coverage = 0.0;
    int known_refutations_unhandled = 0;
    bool outside_fallback_safe = false;
    bool fixed_compute_and_time = false;
};

// 仮の値 #341: 昇格の最低限の枝検査割合。実測後に定義し直す
inline constexpr double kMinBranchCoverage = 0.9; // 仮の値 #341

// {
//   責務: [promotion_gate_passes: 専門AIの昇格条件（territory 内の正の Elo Delta・既知の反駁なし・枝検査・fallback の安全性・固定条件）を満たすかを判定する],
//   引数: [evidence: 集計値],
//   戻り値: [passes: 全条件を満たせば true],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool promotion_gate_passes(const PromotionEvidence& evidence);

} // namespace kadoka::kanikani
