#pragma once

#include "kadoka/thompson/thompson_sampling.hpp"

#include <cstdint>

namespace kadoka::shogi::meta_adapt {

/*
{
  "責務": { "EpisodeTally": "少数対局の結果（勝ち・引き分け・負け）の局数を保持する" },
  "フィールド": {
    "wins": "勝ちの局数",
    "draws": "引き分けの局数（事後推定では 0.5 勝として数える）",
    "losses": "負けの局数"
  },
  "補足": [
    "持ち時間切れや千日手の扱いは呼び出し側の責務とし、本型は 3 区分の局数だけを保持する",
    "局数の上限は設けない。大量の対局を渡しても事後推定は正しく計算される"
  ]
}
*/
struct EpisodeTally {
    std::uint32_t wins{0};
    std::uint32_t draws{0};
    std::uint32_t losses{0};

    /*
    {
      "責務": { "total": "総局数を返す" },
      "戻り値": { "total": "wins + draws + losses" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::uint64_t total() const noexcept;
};

/*
{
  "責務": { "AdaptationLimits": "適応の強さと上限（ステップ数・更新量）を決める設定を保持する" },
  "フィールド": {
    "max_steps": "1 回の適応で踏むステップ数の上限。既定 5（#272）。ステップ数は局数と同じだが上限で止める",
    "max_step_size": "1 ステップの更新量の上限。既定 0.05（#272）。総更新量の上限は max_steps * max_step_size",
    "prior_strength": "適応の強さの信頼度を決める擬似局数。既定 8（#272）。信頼度は n / (n + prior_strength)",
    "prior": "勝率の事前分布。既定 Beta(1,1)（既存の ThompsonSelector と同じ）"
  },
  "補足": [
    "既定値の根拠: max_steps と max_step_size は少数対局の適応で極端に動かさない桁、prior_strength は 10 局前後で信頼度が半分を超える桁。いずれも確定は #272 の実対局評価で行う",
    "既存の類似実装に同じ値はないため、各値は本ファイルだけの既定である"
  ]
}
*/
struct AdaptationLimits {
    std::uint32_t max_steps{5};
    double max_step_size{0.05};
    double prior_strength{8.0};
    thompson::BetaPosterior prior{};
};

/*
{
  "責務": { "AdaptationPlan": "少数対局から決めた適応量（ステップ数・1 ステップの大きさ・向き）を保持する" },
  "フィールド": {
    "steps": "踏むステップ数。0 なら適応しない",
    "step_size": "1 ステップの更新量。0 以上 max_step_size 以下",
    "direction": "+1 は勝率が 0.5 より高い（適応を強める向き）、-1 は低い、0 は変えない",
    "posterior_mean": "適応の根拠にした勝率の事後平均",
    "confidence": "信頼度 n / (n + prior_strength)。範囲は [0,1)"
  },
  "補足": ["総更新量は total_update() で得る。上限は max_steps * max_step_size（#272）"]
}
*/
struct AdaptationPlan {
    std::uint32_t steps{0};
    double step_size{0.0};
    int direction{0};
    double posterior_mean{0.5};
    double confidence{0.0};

    /*
    {
      "責務": { "total_update": "総更新量（符号付き）を返す" },
      "処理": ["steps * step_size * direction を返す"],
      "戻り値": { "value": "符号付きの総更新量。絶対値は max_steps * max_step_size 以下" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] double total_update() const noexcept;
};

/*
{
  "責務": { "ImprovementRule": "適応前後の比較で改善と判定する条件を保持する" },
  "フィールド": {
    "min_eval_episodes": "適応後の評価に必要な最少局数。既定 10（#272）",
    "min_gain": "事後平均の改善の最小幅。既定 0.05（#272）",
    "prior": "勝率の事前分布。既定 Beta(1,1)"
  },
  "補足": ["条件を満たさない適応は採用せず、適応前のパラメータへ戻す（安全側の既定値）"]
}
*/
struct ImprovementRule {
    std::uint64_t min_eval_episodes{10};
    double min_gain{0.05};
    thompson::BetaPosterior prior{};
};

/*
{
  "責務": { "JudgeReason": "適応前後の比較の判定理由を表す" },
  "補足": [
    "kAccepted: 改善と判定し適応を採用する",
    "kTooFewEpisodes: 適応後の局数が min_eval_episodes に届かない",
    "kNoGain: 事後平均の改善が min_gain に届かない"
  ]
}
*/
enum class JudgeReason {
    kAccepted,
    kTooFewEpisodes,
    kNoGain,
};

/*
{
  "責務": { "ImprovementVerdict": "適応前後の比較の結果（採用の可否・改善幅・理由）を保持する" },
  "フィールド": {
    "accepted": "true なら適応を採用する。false なら適応前へ戻す",
    "gain": "適応後の事後平均から適応前の事後平均を引いた値",
    "reason": "判定理由"
  }
}
*/
struct ImprovementVerdict {
    bool accepted{false};
    double gain{0.0};
    JudgeReason reason{JudgeReason::kNoGain};
};

/*
{
  "責務": { "posterior_of": "局数と事前分布から勝率の Beta 事後分布を求める" },
  "処理": [
    "α = prior.α + wins + 0.5 * draws、β = prior.β + losses + 0.5 * draws とする",
    "trials に総局数を入れる"
  ],
  "引数": {
    "tally": "少数対局の局数",
    "prior": "事前分布。α・β が 1 以上の有限値であること"
  },
  "戻り値": { "posterior": "勝率の事後分布" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "prior の α・β が 1 未満、または非有限のとき" },
  "補足": ["引き分けは ThompsonSelector::update と同じく 0.5 勝として数える"]
}
*/
[[nodiscard]] thompson::BetaPosterior posterior_of(const EpisodeTally& tally, const thompson::BetaPosterior& prior);

/*
{
  "責務": { "confidence_of": "局数から適応の信頼度を求める" },
  "処理": ["episodes / (episodes + prior_strength) を返す。局数 0 は 0"],
  "引数": {
    "episodes": "少数対局の総局数",
    "prior_strength": "擬似局数。0 より大きく有限であること"
  },
  "戻り値": { "confidence": "[0,1) の信頼度" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "prior_strength が 0 以下、または非有限のとき" }
}
*/
[[nodiscard]] double confidence_of(std::uint64_t episodes, double prior_strength);

/*
{
  "責務": { "plan_adaptation": "少数対局の結果から適応の向き・強さ・ステップ数を決める" },
  "処理": [
    "事後分布と事後平均を求め、向きを平均が 0.5 より高いかで決める",
    "信頼度 n / (n + prior_strength) と、平均の 0.5 からの離れ（2 倍して [0,1] に収める）を掛けて強さとする",
    "step_size = max_step_size * 強さ、steps = min(max_steps, 総局数) とする",
    "局数 0 のときは steps と step_size を 0 にして適応しない"
  ],
  "引数": {
    "tally": "少数対局の局数",
    "limits": "適応の強さと上限の設定"
  },
  "戻り値": { "plan": "適応量の計画" },
  "副作用": { "状態": "なし" },
  "エラー": {
    "std::invalid_argument": "max_step_size が負または非有限、prior_strength が 0 以下または非有限、prior の α・β が 1 未満のとき"
  },
  "補足": ["乱数を使わないため、同じ入力なら同じ計画になる"]
}
*/
[[nodiscard]] AdaptationPlan plan_adaptation(const EpisodeTally& tally, const AdaptationLimits& limits);

/*
{
  "責務": { "judge_improvement": "適応前後の局数を比べて、適応を採用するかを判定する" },
  "処理": [
    "適応後の総局数が min_eval_episodes 未満なら kTooFewEpisodes で不採用",
    "事後平均の差（適応後 - 適応前）が min_gain 未満なら kNoGain で不採用",
    "それ以外は kAccepted で採用"
  ],
  "引数": {
    "before": "適応前に同じ評価条件で得た局数",
    "after": "適応後に得た局数",
    "rule": "改善の判定条件"
  },
  "戻り値": { "verdict": "採否・改善幅・理由" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "min_gain が負または非有限、prior の α・β が 1 未満のとき" },
  "補足": ["不採用は適応前のパラメータへ戻す判断に使う。内側ループや対局の実行は行わない（依存: 対局評価 / 学習基盤、未実装）"]
}
*/
[[nodiscard]] ImprovementVerdict judge_improvement(const EpisodeTally& before, const EpisodeTally& after,
                                                   const ImprovementRule& rule);

} // namespace kadoka::shogi::meta_adapt
