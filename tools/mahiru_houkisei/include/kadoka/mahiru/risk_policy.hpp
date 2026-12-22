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
  "責務": { "PolicyStep": "近傍候補を作るときの各数値の刻み幅を表す" },
  "フィールド": {
    "boundary": "優勢・劣勢の境界の刻み幅（仮の値 #308）",
    "tail_weight": "CVaR の重みの刻み幅（仮の値 #308）",
    "tail_alpha": "CVaR の尾部確率の刻み幅（仮の値 #308）"
  }
}
*/
struct PolicyStep {
    double boundary = 0.05;   // 仮の値 #308
    double tail_weight = 0.1; // 仮の値 #308
    double tail_alpha = 0.05; // 仮の値 #308
};

/*
{
  "責務": { "PolicyChoice": "リーグ結果から選んだ方針と採用の判断を表す" },
  "フィールド": {
    "index": "判断に使った候補の添字（候補列の添字）",
    "adopted": "現在の方針を更新するなら true。残すなら false",
    "params": "次に使う方針の数値（残す場合は現在の方針と同じ）",
    "win_rate": "判断に使った候補の勝率（引き分けは0.5）",
    "lower_bound": "判断に使った候補の 95% Wilson 信頼区間の下限",
    "trace": "判断の記録（固定形式）"
  }
}
*/
struct PolicyChoice {
    std::size_t index = 0;
    bool adopted = false;
    RiskPolicyParams params;
    double win_rate = 0.0;
    double lower_bound = 0.0;
    std::string trace;
};

/*
{
  "責務": { "make_policy_candidates": "現在の方針から、各数値を1つずつ刻み幅だけ動かした近傍候補を決定的に作る" },
  "処理": [
    "1: 基準の方針を検証する",
    "2: 区分の境界（優勢・劣勢）、CVaR の重み、alpha をそれぞれ +刻み と -刻み で動かす",
    "3: 値が仕様の範囲外になる候補と、基準と同じ候補は作らない",
    "4: 版を 基準の版 + \".c\" + 連番 にして返す"
  ],
  "引数": {
    "base": "現在の方針",
    "step": "各数値の刻み幅"
  },
  "戻り値": "近傍候補の列（最大8件）。基準の検証に失敗した場合は std::invalid_argument"
}
*/
std::vector<RiskPolicyParams> make_policy_candidates(const RiskPolicyParams& base, const PolicyStep& step);

/*
{
  "責務": { "wilson_lower_bound": "勝ち・引き分け・負けから勝率（引き分けは0.5）の Wilson 信頼区間の下限を求める" },
  "処理": [
    "1: 対局数 n = wins + draws + losses と勝率 p = (wins + 0.5 * draws) / n を求める",
    "2: 95% の Wilson 下限（z = 1.96）を求め、[0, 1] に収める"
  ],
  "引数": {
    "wins": "勝ち数",
    "draws": "引き分け数",
    "losses": "負け数"
  },
  "戻り値": "信頼区間の下限 [0, 1]。対局数が0なら std::invalid_argument"
}
*/
double wilson_lower_bound(std::size_t wins, std::size_t draws, std::size_t losses);

/*
{
  "責務": { "tune_policy_from_league": "候補のリーグ結果から、信頼区間の下限が閾値を超える候補だけを採用して方針を更新する" },
  "処理": [
    "1: 基準の方針と候補の方針を検証し、閾値が [0, 1) にあることを確認する",
    "2: 対局数が min_games 未満の候補は外す",
    "3: 残る候補の Wilson 下限を求め、下限が最大のもの（同点は添字の小さい方）を選ぶ",
    "4: その下限が閾値を超えたら採用し、params を候補の数値にする。超えなければ基準を残す",
    "5: 判断を固定形式の trace に記録する"
  ],
  "引数": {
    "base": "現在の方針",
    "candidates": "候補ごとのリーグ結果（params は候補の数値）",
    "min_games": "判断に必要な最小対局数（既定 50、仮の値 #308）",
    "lower_bound_threshold": "採用に必要な下限の閾値（既定 0.5、仮の値 #308）"
  },
  "戻り値": "PolicyChoice。候補が空、閾値が不正、または検証に失敗した場合は std::invalid_argument"
}
*/
PolicyChoice tune_policy_from_league(const RiskPolicyParams& base, std::span<const LeagueArmResult> candidates,
                                     std::size_t min_games, double lower_bound_threshold);

} // namespace kadoka::mahiru
