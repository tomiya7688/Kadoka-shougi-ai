#pragma once

// {
//   責務: [ML評価と手書き評価などの複数の評価値を、候補手1つ分のスコアへ統合する交換可能なFusionを提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::score_fusion {

// {
//   責務: [FusionInput: 1つの評価成分（ML・手書き等）の値と、統合時の重みと信頼度を保持する],
//   フィールド: [value: 評価値（有限値。無ければ欠損として扱う）] [scale: 正規化のための尺度（正の有限値。value/scaleで正規化する）]
//              [weight: 成分の重み（0以上の有限値）] [confidence: 信頼度（0以上1以下の有限値。重みに掛ける）]
// }
struct FusionInput {
    std::optional<double> value;
    double scale = 1.0;
    double weight = 1.0;
    double confidence = 1.0;
};

// {
//   責務: [ScoreFusion: 複数の成分の評価を1つのスコアへ統合する共通インターフェース],
//   処理: [1: 成分を検証する] [2: 欠損を除いて統合する] [3: 統合できなければnullopt]
// }
class ScoreFusion {
  public:
    // {
    //   責務: [~ScoreFusion: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~ScoreFusion() = default;

    // {
    //   責務: [name: 統合方式の表示名を返す],
    //   戻り値: [name: 方式の名前]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [fuse: 成分の評価を1つのスコアへ統合する],
    //   引数: [inputs: 成分の評価の列（欠損を含んでよい）],
    //   戻り値: [score: 統合したスコア。使える成分が無ければ nullopt],
    //   エラー: [尺度・重み・信頼度・評価値が不正ならinvalid_argument]
    // }
    [[nodiscard]] virtual std::optional<double> fuse(std::span<const FusionInput> inputs) const = 0;
};

// {
//   責務: [WeightedFusion: 正規化した評価の、重みと信頼度を掛けた加重平均を返す（参照実装）],
//   処理: [1: 欠損の成分を外す] [2: 各成分の値を尺度で割る] [3: 有効重み（重み×信頼度）で加重平均する],
//   フィールド: [なし（状態を持たない）]
// }
class WeightedFusion final : public ScoreFusion {
  public:
    // {
    //   責務: [name: 統合方式の表示名を返す],
    //   戻り値: [name: "weighted"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [fuse: 欠損を除いた有効重みの加重平均を返す],
    //   処理: [1: 各成分を検証する] [2: 欠損を外す] [3: 有効重みの合計が0なら nullopt を返す] [4: 加重平均を返す],
    //   引数: [inputs: 成分の評価の列],
    //   戻り値: [score: 加重平均。使える成分が無ければ nullopt],
    //   エラー: [尺度・重み・信頼度・評価値が不正ならinvalid_argument]
    // }
    [[nodiscard]] std::optional<double> fuse(std::span<const FusionInput> inputs) const override;
};

/* {
  "責務": "[MaxRiskFusion: 観測した成分の正規化値の最大を返し、他の成分の良さで危険を薄めない参照実装を提供する]",
  "処理": ["1: 成分を検証する", "2: 欠損と重み0の成分を外す", "3: 正規化値の最大を返す"],
  "フィールド": "[なし（状態を持たない）]",
  "補足": "[信頼度が低い危険の兆候も捨てないため、confidence は値に使わない]"
} */
class MaxRiskFusion final : public ScoreFusion {
  public:
    /* {
      "責務": "[name: 統合方式の表示名を返す]",
      "戻り値": "[max_risk]"
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": "[fuse: 観測した成分の正規化値の最大を返す]",
      "引数": {"inputs": "[成分の評価の列]"},
      "戻り値": "[最大値。使える成分が無ければ nullopt]",
      "副作用": "[なし]",
      "エラー": "[成分が不正ならinvalid_argument]"
    } */
    [[nodiscard]] std::optional<double> fuse(std::span<const FusionInput> inputs) const override;
};

/* {
  "責務": "[ConfidenceAwareFusion: 信頼度の低い評価を悲観値へ寄せてから、重みで加重平均する参照実装を提供する]",
  "処理": ["1: 成分を検証する", "2: 欠損を外す", "3: confidence*正規化値 + (1-confidence)*悲観値 を重みで平均する"],
  "フィールド": {"pessimistic_value_": "[信頼度0の評価を置き換える危険度（正規化値の単位の有限値）]"},
  "補足": "[WeightedFusion は成分が1つだと信頼度が打ち消されるため、根拠の薄い低い危険度がそのまま通る。それを防ぐ]"
} */
class ConfidenceAwareFusion final : public ScoreFusion {
  public:
    /* {
      "責務": "[ConfidenceAwareFusion: 悲観値を受け取り検査する]",
      "引数": {"pessimistic_value": "[信頼度0の評価を置き換える危険度。既定値は合成データで推定した仮の値（#199）]"},
      "副作用": "[なし]",
      "エラー": "[非有限ならinvalid_argument]"
    } */
    explicit ConfidenceAwareFusion(double pessimistic_value = 0.75); // #199 仮の値（合成データで推定。実測で更新する）

    /* {
      "責務": "[name: 統合方式の表示名を返す]",
      "戻り値": "[confidence_aware]"
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": "[fuse: 信頼度に応じて悲観値へ寄せた値の加重平均を返す]",
      "引数": {"inputs": "[成分の評価の列]"},
      "戻り値": "[加重平均。欠損を除く重みの合計が0なら nullopt]",
      "副作用": "[なし]",
      "エラー": "[成分が不正ならinvalid_argument]"
    } */
    [[nodiscard]] std::optional<double> fuse(std::span<const FusionInput> inputs) const override;

  private:
    double pessimistic_value_;
};

/* {
  "責務": "[CandidateHeads: 1候補手分の危険評価（badnessの成分の列・任意のrisk・任意のcollapse）を保持する]",
  "フィールド": {
    "badness": "[危険度の成分の列（複数可。空なら未評価として扱う）]",
    "risk": "[相手に咎められる大きな崩れの危険。valueが欠損なら未観測であり、0として扱わない]",
    "collapse": "[崩壊予測。valueが欠損なら未観測であり、0として扱わない]"
  },
  "補足": "[risk と collapse は値が高いほど危険とする。gate では value / scale だけを使い、weight と confidence は badness の統合でだけ使う]"
} */
struct CandidateHeads {
    std::vector<FusionInput> badness;
    FusionInput risk;
    FusionInput collapse;
};

/* {
  "責務": "[danger_inputs: badness・risk・collapse を1つの成分の列にし、任意の ScoreFusion で最終危険度へ統合できるようにする]",
  "処理": ["1: badness の成分を並べる", "2: risk、collapse の順に追加する（欠損は欠損のまま）"],
  "引数": {"candidate": "[候補手の危険評価]"},
  "戻り値": "[成分の列]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::vector<FusionInput> danger_inputs(const CandidateHeads& candidate);

/* {
  "責務": "[CatastropheGate: 崩壊の兆候が閾値以上の候補を除外するための閾値を保持する]",
  "フィールド": {
    "risk_limit": "[riskの正規化値（value / scale）がこの値以上なら除外する（有限値）]",
    "collapse_limit": "[collapseの正規化値（value / scale）がこの値以上なら除外する（有限値）]",
    "min_confidence": "[risk・collapse の confidence がこの値未満なら観測済みと扱わない（0以上1以下。0なら無効）]"
  },
  "補足": "[閾値は呼び出し側が与える。既定値は持たない（実測後に定める）]"
} */
struct CatastropheGate {
    double risk_limit;
    double collapse_limit;
    double min_confidence = 0.0;
};

/* {
  "責務": "[RankState: 候補手の順位付けでの扱いの区分を表す（順に上位から並ぶ）]",
  "値": {
    "Ranked": "[ゲートを通過し、risk・collapse・badnessが全て観測済み]",
    "Unobserved": "[除外されず、risk・collapse・badnessのいずれかが欠損、または risk・collapse が低信頼度（安全とは扱わない）]",
    "Excluded": "[崩壊の兆候が閾値以上でゲートにより除外された]"
  }
} */
enum class RankState : std::uint8_t {
    Ranked,
    Unobserved,
    Excluded,
};

/* {
  "責務": "[RankedCandidate: 順位付けの1件（元の添字・区分・統合したbadness）を表す]",
  "フィールド": {
    "index": "[入力candidatesの添字]",
    "state": "[RankState の区分]",
    "score": "[統合したbadness（小さいほど安全）。除外と統合不能の候補は nullopt]"
  }
} */
struct RankedCandidate {
    std::size_t index;
    RankState state;
    std::optional<double> score;
};

/* {
  "責務": "[CatastropheFirstRanker: 崩壊の兆候が閾値以上の候補を先に除外し、残りを統合badnessで順位付けする参照実装を提供する]",
  "処理": [
    "1: 全候補の成分を検証する",
    "2: risk または collapse が閾値以上の候補を Excluded にする（平均で復活させない）",
    "3: 残りの badness を ScoreFusion で統合する",
    "4: risk・collapse・badness が全て揃うものを Ranked、欠損のあるものを Unobserved にする",
    "5: Ranked・Unobserved・Excluded の順に並べ、同じ区分ではscoreの小さい順に並べ、同点は添字の小さい順にする"
  ],
  "フィールド": {
    "badness_fusion_": "[badness の統合方式（ScoreFusion。nullでない）]",
    "gate_": "[崩壊ゲートの閾値]"
  },
  "副作用": "[なし（純粋な計算）]",
  "エラー": "[成分や閾値が不正、または badness_fusion が null なら invalid_argument]"
} */
class CatastropheFirstRanker final {
  public:
    /* {
      "責務": "[CatastropheFirstRanker: 統合方式と閾値を受け取り、閾値の妥当性を検査する]",
      "引数": {
        "badness_fusion": "[badness の統合方式（nullでないこと）]",
        "gate": "[崩壊ゲートの閾値（両方とも有限値であること）]"
      },
      "副作用": "[なし]",
      "エラー": "[badness_fusion が null、または閾値が非有限ならinvalid_argument]"
    } */
    CatastropheFirstRanker(std::shared_ptr<const ScoreFusion> badness_fusion, CatastropheGate gate);

    /* {
      "責務": "[rank: 候補手の列を、ゲート・欠損の区分とbadnessの順に並べる]",
      "処理": [
        "1: 全候補の成分を検証する",
        "2: ゲートで除外する",
        "3: 残りのbadnessを統合する",
        "4: 区分を決めて並べる（同点は添字順）"
      ],
      "引数": {
        "candidates": "[候補手ごとの危険評価の列]"
      },
      "戻り値": "[RankedCandidate の列。Ranked・Unobserved・Excludedの順で、同じ区分内はscoreの小さい順、同点は添字の小さい順]",
      "副作用": "[なし]",
      "エラー": "[成分が不正ならinvalid_argument]"
    } */
    [[nodiscard]] std::vector<RankedCandidate> rank(std::span<const CandidateHeads> candidates) const;

  private:
    std::shared_ptr<const ScoreFusion> badness_fusion_;
    CatastropheGate gate_;
};

} // namespace kadoka::score_fusion
