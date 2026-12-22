#pragma once

/*
{
  "責務": {
    "mahiru_risk_policy": "局面文脈（優勢・互角・劣勢・終盤）に応じて結果分布からリスク方針を選び、強制結果を優先して着手を選ぶ純粋関数を提供する。リーグ対局の結果から方針の数値を選ぶ手動更新の入口も含む"
  },
  "依存": ["mahiru_distribution（結果分布と指標）"],
  "補足": [
    "局面の盤面・合法手・探索は含まない。候補ごとの分布と強制結果は呼び出し側が作る",
    "方針の数値は既定値を持つが、実行中には自動で変えない。変更はリーグ結果を見た上での手動更新に限る（Issue #308）",
    "既定値の数値はすべて仮の値 #308 で、主担当の承認を経て確定する"
  ]
}
*/

#include "kadoka/mahiru/distribution.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::mahiru {

/*
{
  "責務": { "GamePhase": "対局の局面段階を表す" }
}
*/
enum class GamePhase {
    Opening,
    Middle,
    Endgame,
};

/*
{
  "責務": { "RiskRegime": "選ばれたリスク方針の区分を表す（優勢・互角・劣勢・終盤）" }
}
*/
enum class RiskRegime {
    Winning,
    Even,
    Losing,
    Endgame,
};

/*
{
  "責務": { "ForcedResult": "探索で証明された強制結果を表す（勝ち・負け）" },
  "補足": ["引き分けの証明は結果分布の点分布（値0のみ）として表す"]
}
*/
enum class ForcedResult {
    Win,
    Loss,
};

/*
{
  "責務": { "SelectionReason": "着手が選ばれた理由の区分を表す" }
}
*/
enum class SelectionReason {
    ForcedWin,
    ForcedLossOnly,
    PolicyScore,
};

/*
{
  "責務": { "RiskContext": "着手選択の局面文脈を表す" },
  "フィールド": {
    "advantage": "手番側から見た現局面の評価 [-1, 1]。優勢・劣勢の区分に使う",
    "time_remaining_ratio": "残り時間の割合 [0, 1]。v1では trace に記録するだけで区分には使わない",
    "phase": "局面段階。Endgame なら終盤方針を使う",
    "uncertainty": "不確実性 [0, 1]。v1では trace に記録するだけで区分には使わない"
  }
}
*/
struct RiskContext {
    double advantage = 0.0;
    double time_remaining_ratio = 1.0;
    GamePhase phase = GamePhase::Middle;
    double uncertainty = 0.0;
};

/*
{
  "責務": { "RiskPolicyParams": "リスク方針の数値（区分の境界・CVaR の重み・尾部確率・下振れ水準）を表す" },
  "フィールド": {
    "version": "方針の版。数値を変えたら版も変える",
    "winning_advantage": "この値以上なら優勢（仮の値 #308）",
    "losing_advantage": "この値以下なら劣勢（仮の値 #308）",
    "tail_weight": "優勢の下側CVaR、劣勢の上側CVaRに与える重み [0, 1]（仮の値 #308）",
    "tail_alpha": "CVaR の尾部確率 (0, 1]（仮の値 #308）",
    "levels": "下振れ・上振れの水準"
  }
}
*/
struct RiskPolicyParams {
    std::string version = "mahiru_policy_v1";
    double winning_advantage = 0.25; // 仮の値 #308
    double losing_advantage = -0.25; // 仮の値 #308
    double tail_weight = 0.5;        // 仮の値 #308
    double tail_alpha = 0.2;         // 仮の値 #308
    DistributionLevels levels{};
};

/*
{
  "責務": { "RiskCandidate": "1つの候補手の結果分布と強制結果を表す" },
  "フィールド": {
    "distribution": "候補手の結果分布",
    "forced": "探索で証明された強制結果。無ければ empty",
    "forced_plies": "強制結果までの手数（ply）。勝ちは短いほど、負けは長いほど良い"
  }
}
*/
struct RiskCandidate {
    OutcomeDistribution distribution;
    std::optional<ForcedResult> forced;
    int forced_plies = 0;
};

/*
{
  "責務": { "RiskDecision": "着手選択の結果と理由を表す" },
  "フィールド": {
    "index": "選ばれた候補の添字",
    "regime": "使ったリスク方針の区分",
    "score": "選ばれた候補の点数 [-1, 1]。強制勝ちは 1、強制負けのみのときは -1",
    "reason": "選ばれた理由",
    "trace": "再現用の固定形式の記録（区分・理由・添字・点数・方針の版）"
  }
}
*/
struct RiskDecision {
    std::size_t index = 0;
    RiskRegime regime = RiskRegime::Even;
    double score = 0.0;
    SelectionReason reason = SelectionReason::PolicyScore;
    std::string trace;
};

/*
{
  "責務": { "default_risk_policy_params": "v1 の既定のリスク方針の数値を返す" },
  "処理": ["1: 既定値を組み立てる。数値はすべて仮の値 #308"],
  "引数": {},
  "戻り値": "既定の RiskPolicyParams"
}
*/
RiskPolicyParams default_risk_policy_params();

/*
{
  "責務": { "validate_risk_policy_params": "リスク方針の数値が仕様の範囲にあるかを検査する" },
  "処理": [
    "1: 有限性と範囲（重み [0, 1]、尾部確率 (0, 1]、区分境界 [-1, 1]）を確認する",
    "2: 優勢の境界が劣勢の境界より大きいことを確認する"
  ],
  "引数": { "params": "検査するリスク方針" },
  "戻り値": "なし。不正なら std::invalid_argument"
}
*/
void validate_risk_policy_params(const RiskPolicyParams& params);

/*
{
  "責務": { "choose_regime": "局面文脈からリスク方針の区分を決める" },
  "処理": [
    "1: 文脈と方針を検証する",
    "2: 終盤なら Endgame を返す",
    "3: 優勢の境界以上なら Winning、劣勢の境界以下なら Losing、それ以外は Even を返す"
  ],
  "引数": {
    "context": "局面文脈",
    "params": "リスク方針"
  },
  "戻り値": "リスク方針の区分"
}
*/
RiskRegime choose_regime(const RiskContext& context, const RiskPolicyParams& params);

/*
{
  "責務": { "score_candidate": "区分に応じて1つの結果分布の点数を計算する" },
  "処理": [
    "1: 指標を計算する",
    "2: Winning は平均と下側CVaR、Even は勝率、Losing は平均と上側CVaR、Endgame は平均で点数を作る"
  ],
  "引数": {
    "distribution": "結果分布",
    "regime": "リスク方針の区分",
    "params": "リスク方針"
  },
  "戻り値": "点数 [-1, 1]（Even は勝率 [0, 1]）"
}
*/
double score_candidate(const OutcomeDistribution& distribution, RiskRegime regime, const RiskPolicyParams& params);

/*
{
  "責務": { "select_risk_move": "強制結果を優先し、残りを区分の点数で比べて候補手を1つ選ぶ" },
  "処理": [
    "1: 候補の空・文脈・方針・各分布を検証する",
    "2: 強制勝ちがあれば手数の最も短いものを選ぶ",
    "3: 強制負けしかなければ手数の最も長いものを選ぶ",
    "4: それ以外は強制負けを除き、点数が最大の候補を選ぶ。同点は添字の小さい方を選ぶ",
    "5: 区分・理由・添字・点数・版を trace に記録する"
  ],
  "引数": {
    "candidates": "候補手の列",
    "context": "局面文脈",
    "params": "リスク方針"
  },
  "戻り値": "RiskDecision。候補が空や不正な入力なら std::invalid_argument"
}
*/
RiskDecision select_risk_move(std::span<const RiskCandidate> candidates, const RiskContext& context,
                              const RiskPolicyParams& params);

/*
{
  "責務": { "LeagueArmResult": "リーグ対局で1つのリスク方針を試した勝敗を表す" },
  "フィールド": {
    "params": "試した方針の数値",
    "wins": "勝ち数",
    "draws": "引き分け数",
    "losses": "負け数"
  }
}
*/
struct LeagueArmResult {
    RiskPolicyParams params;
    std::size_t wins = 0;
    std::size_t draws = 0;
    std::size_t losses = 0;
};

/*
{
  "責務": { "PolicyChoice": "リーグ結果から選んだ方針と採用の判断を表す" },
  "フィールド": {
    "index": "選ばれた方針の添字（0 は基準の方針）",
    "adopted": "基準から変えるなら true。変えない場合は false",
    "win_rate": "選ばれた方針の勝率（引き分けは0.5）",
    "trace": "判断の記録"
  }
}
*/
struct PolicyChoice {
    std::size_t index = 0;
    bool adopted = false;
    double win_rate = 0.0;
    std::string trace;
};

/*
{
  "責務": { "choose_policy_from_league": "リーグ対局の結果から、基準を上回る方針を手動更新用に選ぶ" },
  "処理": [
    "1: 添字 0 を基準とし、各方針の勝率（引き分け0.5）を求める",
    "2: 対局数が min_games 未満の方針は候補から外す",
    "3: 候補の中で勝率が最大のものを選ぶ（同点は添字の小さい方）",
    "4: 基準との差が min_gain 未満なら基準（添字 0）を残す。数値は変更しない"
  ],
  "引数": {
    "arms": "基準を先頭にした方針ごとのリーグ結果",
    "min_games": "判断に必要な最小対局数（仮の値 #308）",
    "min_gain": "基準から変えるのに必要な勝率の差（仮の値 #308）"
  },
  "戻り値": "PolicyChoice。arms が空、または基準の対局数不足なら std::invalid_argument"
}
*/
PolicyChoice choose_policy_from_league(std::span<const LeagueArmResult> arms, std::size_t min_games, double min_gain);

} // namespace kadoka::mahiru
