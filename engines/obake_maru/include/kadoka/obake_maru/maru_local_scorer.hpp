#pragma once

#include "kadoka/obake_maru/maru_candidate_generator.hpp"
#include "kadoka/obake_maru/maru_config.hpp"
#include "kadoka/obake_maru/maru_random.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruFeature": "まるの局所評価の特徴（Maru Brain の寄与の項目）を表す" },
  "補足": [
    "正しい駒価値を表す特徴は持たない",
    "特徴名は文字列 feature_name で安定した名前にする（発話文言とは独立）"
  ]
}
*/
enum class MaruFeature : std::uint8_t {
    CaptureBonus,
    PromotionBonus,
    ForwardBonus,
    AttackBonus,
    AbundanceBias,
    ScarcityBias,
    KingPressureBonus,
    SelfLossPenalty,
    KingDangerPenalty,
    CheckResponseBonus,
    MaruIntuition,
};

/*
{
  "責務": { "MaruReasonCode": "候補を選んだ主な理由を、安定した理由コードとして表す" },
  "補足": ["発話文はこのコードから presentation 側で作る。文言変更は着手へ影響しない"]
}
*/
enum class MaruReasonCode : std::uint8_t {
    Capture,
    Promotion,
    Forward,
    Attack,
    Abundance,
    Scarcity,
    KingPressure,
    SelfLoss,
    KingDanger,
    CheckResponse,
    Intuition,
    Fallback,
};

/*
{
  "責務": { "MaruFeatureContribution": "1 つの特徴が候補の得点へ寄与した値を表す" },
  "フィールド": {
    "feature": "寄与させた特徴",
    "value": "寄与の値（減点は負）"
  }
}
*/
struct MaruFeatureContribution {
    MaruFeature feature{MaruFeature::CaptureBonus};
    double value{0.0};
};

/*
{
  "責務": { "MaruScore": "1 候補の Maru Brain の評価結果（寄与一覧・合計・理由）を表す" },
  "フィールド": {
    "contributions": "全特徴の寄与。値が 0 の特徴も含む",
    "total": "寄与の合計（まるの得点）",
    "noise": "seed 由来のノイズ（maru_intuition の値）",
    "reason": "寄与の絶対値が最大の特徴に対応する理由コード",
    "reason_piece": "理由が駒の種類に依存するとき（たくさん・希少）の動かす駒の種類"
  }
}
*/
struct MaruScore {
    std::vector<MaruFeatureContribution> contributions{};
    double total{0.0};
    double noise{0.0};
    MaruReasonCode reason{MaruReasonCode::Fallback};
    PieceType reason_piece{PieceType::None};
};

/*
{
  "責務": { "MaruLocalScorer": "候補 1 件を、まるの素朴な局所知識で採点する（Maru Brain）" },
  "フィールド": { "config_": "係数と予算の判断に使う設定の写し" },
  "補足": [
    "学習で係数を更新しない",
    "駒種による価値（飛車は強い等）は知らない。取ったという出来事だけを喜ぶ",
    "探索は行わない（局所評価だけ）"
  ]
}
*/
class MaruLocalScorer {
  public:
    /*
    {
      "責務": { "MaruLocalScorer": "設定を写して採点器を作る" },
      "引数": { "config": "係数と知識の範囲を含む設定" }
    }
    */
    explicit MaruLocalScorer(MaruConfig config);

    /*
    {
      "責務": { "score": "候補 1 件の寄与・合計・理由を計算する" },
      "処理": [
        "取る・成る・前進・敵駒への接近・玉への接近・自駒の危険を判定する",
        "動かす駒と同種の駒の枚数（盤上と持ち駒）を数え、たくさん・希少を判定する",
        "seed 由来のノイズを 1 回引く",
        "寄与の絶対値が最大の特徴を理由にする"
      ],
      "引数": {
        "position": "観測した局面",
        "candidate": "採点する候補",
        "rng": "ノイズに使う乱数。候補 1 件につき 1 回引く"
      },
      "戻り値": { "score": "寄与一覧・合計・ノイズ・理由" },
      "副作用": { "rng": "1 回進む" },
      "補足": ["どの駒を取ったかは見ない。取った駒の種類による加点はない"]
    }
    */
    [[nodiscard]] MaruScore score(const Position& position, const MaruCandidate& candidate, MaruRandom& rng) const;

  private:
    MaruConfig config_;
};

/*
{
  "責務": { "feature_name": "特徴の安定した名前（JSON の名前）を返す" },
  "引数": { "feature": "名前を返す特徴" },
  "戻り値": { "name": "例 capture_bonus。文言とは独立" }
}
*/
[[nodiscard]] std::string feature_name(MaruFeature feature);

/*
{
  "責務": { "reason_name": "理由コードの安定した名前を返す" },
  "引数": { "reason": "名前を返す理由コード" },
  "戻り値": { "name": "例 capture。発話変換の入力になる" }
}
*/
[[nodiscard]] std::string reason_name(MaruReasonCode reason);

} // namespace kadoka::shogi::obake_maru
