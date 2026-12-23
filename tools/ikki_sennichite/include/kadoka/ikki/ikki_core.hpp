#pragma once

/*
{
  "責務": {
    "ikki_core": "Core の履歴・合法手・千日手判定から一揆千日の候補を作り、固定条件で着手を1つ決める入口を提供する"
  },
  "依存": ["kadoka_shogi_core（履歴・合法手・千日手判定・終局判定）", "ikki_policy（純粋関数）"],
  "補足": [
    "千日手の判定は adjudicate_repetition だけを使う（単一の正）。連続王手の反則は MoverLoses として罰する",
    "非千日手の局面の P(win)・P(loss) は呼び出し側の評価器が返す。学習による推定は後続単位（#356）",
    "取消・予算・Registry 登録・対局ループへの接続は後続単位（#356、#323、#16）"
  ]
}
*/

#include "kadoka/ikki/ikki_policy.hpp"
#include "kadoka/position.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/types.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::ikki {

/*
{
  "責務": { "WinLossEstimate": "評価器が返す手番側の P(win) と P(loss) を表す" },
  "フィールド": {
    "win": "手番側の P(win)（0 以上 1 以下）",
    "loss": "手番側の P(loss)（0 以上 1 以下）"
  }
}
*/
struct WinLossEstimate {
    double win = 0.0;
    double loss = 0.0;
};

/*
{
  "責務": { "IkkiDecisionRequest": "固定条件の着手決定に渡す入力（版・千日手の扱い・重み・評価器）を表す" },
  "フィールド": {
    "version": "一揆千日のバージョン表記。結果と trace に残す",
    "mode": "後手の千日手の扱い（Strict または Practical）",
    "config": "重みと閾値（すべて仮の値、#356）",
    "estimate": "局面と手番側の色から P(win)・P(loss) を返す。空であってはならない"
  }
}
*/
struct IkkiDecisionRequest {
    std::string version;
    SennichiteMode mode = SennichiteMode::Strict;
    IkkiConfig config{};
    std::function<WinLossEstimate(const shogi::Position&, shogi::Color)> estimate{};
};

/*
{
  "責務": { "IkkiStopReason": "着手決定が止まった理由を表す" },
  "補足": ["Completed は候補を評価して1つ選んだ。Terminal は終局の局面。NoCandidates は合法手が無い局面"]
}
*/
enum class IkkiStopReason {
    Completed,
    Terminal,
    NoCandidates,
};

/*
{
  "責務": { "IkkiTraceEntry": "評価した1候補の結果（手・千日手の状態・効用）を表す" },
  "フィールド": {
    "move": "USI 表記の手",
    "repetition": "千日手の状態（手番側の視点）",
    "utility": "目的に従う効用"
  }
}
*/
struct IkkiTraceEntry {
    std::string move;
    RepetitionOutcome repetition = RepetitionOutcome::None;
    double utility = 0.0;
};

/*
{
  "責務": { "IkkiDecision": "固定条件の着手決定の結果（着手・停止理由・目的・trace）を表す" },
  "フィールド": {
    "move": "選んだ着手。終局・候補なしでは empty",
    "stop_reason": "停止理由",
    "version": "一揆千日のバージョン表記",
    "objective": "手番側の目的（先手は WinSeeking、後手は RepetitionSeeking）",
    "trace": "評価した候補の一覧（合法手の生成順）"
  }
}
*/
struct IkkiDecision {
    std::optional<shogi::Move> move{};
    IkkiStopReason stop_reason = IkkiStopReason::Completed;
    std::string version;
    Objective objective = Objective::WinSeeking;
    std::vector<IkkiTraceEntry> trace;
};

/*
{
  "責務": {
    "map_repetition": "Core の千日手判定を、手番側の視点の RepetitionOutcome に変える"
  },
  "処理": [
    "1: None は None、Draw は Draw として返す",
    "2: 連続王手で負けた側が手番側なら MoverLoses、相手なら MoverWins にする"
  ],
  "引数": {
    "status": "Core の千日手判定の状態",
    "mover": "着手する側の色"
  },
  "戻り値": { "RepetitionOutcome": "手番側の視点の状態" }
}
*/
[[nodiscard]] RepetitionOutcome map_repetition(shogi::RepetitionStatus status, shogi::Color mover);

/*
{
  "責務": {
    "decide_fixed": "履歴の最後の局面で、一揆千日の着手を1つ決める（先後の目的を切り替え、千日手は Core の判定で数える）"
  },
  "処理": [
    "1: 入力（履歴・設定・評価器）を検査する",
    "2: 最後の局面が終局なら Terminal で止める",
    "3: 合法手を生成し、各手について履歴に子局面を足して千日手を判定する",
    "4: 千日手でない手だけ評価器で P(win)・P(loss) を求める",
    "5: 手番の先後から目的を決め、choose_ikki_move で1つ選ぶ"
  ],
  "引数": {
    "history": "初期局面から最後の局面までの履歴（最後が着手を決める局面）。Core の千日手判定の入力と同じ形",
    "request": "固定条件の入力"
  },
  "戻り値": { "IkkiDecision": "着手・停止理由・目的・trace" },
  "エラー": {
    "invalid_argument": "履歴が空、評価器が空、または設定が不正の場合",
    "Core の例外": "局面や手が不正な場合は Core の例外をそのまま送出"
  },
  "補足": [
    "履歴を省略すると千日手を数えられないため、呼び出し側は対局の全履歴を渡す",
    "同じ履歴・設定・評価器なら同じ着手になる"
  ]
}
*/
[[nodiscard]] IkkiDecision decide_fixed(const std::vector<shogi::Position>& history,
                                        const IkkiDecisionRequest& request);

} // namespace kadoka::ikki
