#pragma once

/* {
  "責務": "かたいやつの候補手ごとの badness / risk / collapse / confidence を、欠損を0扱いせずに統合し、重大危険の除外を先に行って順位を返す Score Fusion を提供する",
  "依存": ["標準ライブラリのみ"]
} */

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::score_fusion {

/* {
  "責務": "CandidateDanger: 候補手1つ分の危険評価を保持する（値域はすべて [0, 1]、高いほど危険）",
  "フィールド": {
    "badness": "手そのものの局所的な悪さ（必須）",
    "risk": "相手の応手で咎められる危険（未計算は nullopt。0扱いしない）",
    "collapse": "数手先の大崩壊の深刻度（未計算は nullopt。0扱いしない）",
    "confidence": "この評価全体の信頼度。低いほど悪い側（1.0）へ寄せて扱う"
  },
  "補足": "bad_move_evaluator の BadMoveScore と値域・意味を揃えた、依存を持たない独立の型"
} */
struct CandidateDanger {
    /* badness: 手そのものの悪さ（[0, 1]、1が重大悪手）。必須項目 */
    double badness = 0.0;
    /* risk: 相手の応手で咎められる危険（[0, 1]）。未計算は nullopt */
    std::optional<double> risk{};
    /* collapse: 数手先の大崩壊の深刻度（[0, 1]）。未計算は nullopt */
    std::optional<double> collapse{};
    /* confidence: 評価全体の信頼度（[0, 1]）。低いほど悪い側へ寄せる */
    double confidence = 1.0;
};

/* {
  "責務": "HeadWeights: 加重方式で使う各 head の重みを保持する（0以上の有限値）",
  "フィールド": {
    "badness": "badness の重み（既定 1.0。既存の FusionInput の既定重みに合わせる）",
    "risk": "risk の重み（既定 1.0）",
    "collapse": "collapse の重み（既定 1.0）"
  },
  "補足": "重みは Auto Tuning の対象にできる。既定値は #199 で採用した値であり、実測後に変える"
} */
struct HeadWeights {
    /* badness: 手そのものの悪さの重み（既定 1.0） #199 */
    double badness = 1.0;
    /* risk: 危険の重み（既定 1.0） #199 */
    double risk = 1.0;
    /* collapse: 大崩壊の重み（既定 1.0） #199 */
    double collapse = 1.0;
};

/* {
  "責務": "CatastropheGateConfig: 重大危険の除外（gate）と信頼度の閾値を保持する（値域はすべて [0, 1]）",
  "フィールド": {
    "risk_gate": "risk がこの値以上なら重大危険として除外する（既定 0.5。#199 で採用。既存の unsafe_threshold と同じ桁）",
    "collapse_gate": "collapse がこの値以上なら重大危険として除外する（既定 0.5。#199 で採用）",
    "min_confidence": "confidence がこれ未満なら低信頼度として後ろへ回す（既定 0.0。#199 で採用。既存の SafetySelectionConfig と同じ既定）"
  },
  "補足": "gate の既定値は実測前の値であり、Issue の採用条件（同一条件の未学習評価）で決める"
} */
struct CatastropheGateConfig {
    /* risk_gate: risk の重大危険閾値（[0, 1]、既定 0.5 #199） */
    double risk_gate = 0.5;
    /* collapse_gate: collapse の重大危険閾値（[0, 1]、既定 0.5 #199） */
    double collapse_gate = 0.5;
    /* min_confidence: 順位付けに必要な最小信頼度（[0, 1]、既定 0.0 #199） */
    double min_confidence = 0.0;
};

/* {
  "責務": "CandidateFusion: 候補手の危険評価の列から、最も安全な候補が先頭となる順位を返す共通インターフェース",
  "処理": ["1: 全候補を検証する", "2: 方式に従って候補を並べる", "3: 同点は入力の添字が小さい方を先にする"],
  "補足": "同じ入力なら必ず同じ順位を返す（決定的）。順位は入力の添字の列で表す"
} */
class CandidateFusion {
  public:
    /* {
      "責務": "~CandidateFusion: 派生クラスを基底ポインタ経由で安全に破棄する",
      "副作用": "なし"
    } */
    virtual ~CandidateFusion() = default;

    /* {
      "責務": "name: 統合方式の表示名を返す",
      "戻り値": "方式の名前"
    } */
    [[nodiscard]] virtual std::string name() const = 0;

    /* {
      "責務": "rank: 候補の危険評価を安全な順に並べ、入力の添字の列を返す",
      "引数": {"candidates": "候補手ごとの危険評価の列（欠損を含んでよい）"},
      "戻り値": "安全な候補から順に並べた入力の添字の列（全候補を1回ずつ含む）",
      "エラー": "値域外・非有限の値、不正な設定があれば invalid_argument"
    } */
    [[nodiscard]] virtual std::vector<std::size_t> rank(std::span<const CandidateDanger> candidates) const = 0;
};

/* {
  "責務": "WeightedCandidateFusion: 観測されている head の重み付き平均で危険を統合し、低い順に並べる参照実装",
  "処理": ["1: 各 head を confidence で悪い側（1.0）へ寄せる", "2: 欠損の head を外し、観測 head の重みで再正規化する", "3: 統合値の小さい順に並べる", "4: 統合できない候補は末尾に入力順で並べる"],
  "フィールド": {"weights": "各 head の重み"},
  "補足": "欠損 head は0扱いせず外す。全観測 head の重みが0の候補は統合できず末尾になる。重大危険の除外は行わない（CatastropheFirstFusion の役目）"
} */
class WeightedCandidateFusion final : public CandidateFusion {
  public:
    /* {
      "責務": "WeightedCandidateFusion: 重みを検証して保持する",
      "引数": {"weights": "各 head の重み（0以上の有限値）"},
      "エラー": "重みが負または非有限なら invalid_argument"
    } */
    explicit WeightedCandidateFusion(HeadWeights weights = {});

    /* {
      "責務": "name: 統合方式の表示名を返す",
      "戻り値": "\"candidate_weighted\""
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": "rank: 観測 head の重み付き平均の小さい順に候補を並べる",
      "処理": ["1: 全候補を検証する", "2: 各候補の統合値を求める", "3: 統合値の小さい順、同点は入力順に並べる"],
      "引数": {"candidates": "候補手ごとの危険評価の列"},
      "戻り値": "安全な候補から順に並べた入力の添字の列",
      "エラー": "値域外・非有限の値があれば invalid_argument"
    } */
    [[nodiscard]] std::vector<std::size_t> rank(std::span<const CandidateDanger> candidates) const override;

    /* {
      "責務": "fuse: 1候補の統合値を返す（小さいほど安全）",
      "処理": ["1: 各観測 head を confidence で 1.0 側へ寄せる", "2: 観測 head の重みで加重平均する"],
      "引数": {"candidate": "危険評価1件"},
      "戻り値": "統合値 [0, 1]。統合できなければ nullopt",
      "エラー": "値域外・非有限の値があれば invalid_argument"
    } */
    [[nodiscard]] std::optional<double> fuse(const CandidateDanger& candidate) const;

  private:
    /* weights_: 各 head の重み（0以上の有限値）。構築時に検証済み */
    HeadWeights weights_{};
};

/* {
  "責務": "CatastropheFirstFusion: 重大危険の候補を先に除外し、残りを confidence 補正した badness の小さい順に並べる（安全側の既定方式）",
  "処理": [
    "1: 全 gate head が揃っていて confidence が閾値以上で、重大危険でない候補を先頭へ回す。badness を confidence で補正した値の小さい順",
    "2: gate head が欠損している候補は、欠損を安全扱いせず1の次に回す。補正 badness の小さい順",
    "3: confidence が閾値未満の候補は、欠損の候補の次に回す。補正 badness の小さい順",
    "4: 重大危険（観測された risk か collapse が閾値以上）の候補を最後へ回す。重大度（risk と collapse の大きい方）の小さい順",
    "5: 同点は入力の添字が小さい方を先にする"
  ],
  "フィールド": {"config": "重大危険の閾値と信頼度の閾値"},
  "補足": "負けを避けることを優先する。平均的に良いという理由だけで重大危険の候補を復活させない"
} */
class CatastropheFirstFusion final : public CandidateFusion {
  public:
    /* {
      "責務": "CatastropheFirstFusion: 閾値を検証して保持する",
      "引数": {"config": "gate と信頼度の閾値（すべて [0, 1] の有限値）"},
      "エラー": "閾値が範囲外または非有限なら invalid_argument"
    } */
    explicit CatastropheFirstFusion(CatastropheGateConfig config = {});

    /* {
      "責務": "name: 統合方式の表示名を返す",
      "戻り値": "\"catastrophe_first\""
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": "rank: 重大危険の除外を先に行い、残りを補正 badness の小さい順に並べる",
      "処理": ["1: 全候補を検証する", "2: 候補ごとに階層を決める", "3: 階層・主キー・入力順の順に並べる"],
      "引数": {"candidates": "候補手ごとの危険評価の列"},
      "戻り値": "安全な候補から順に並べた入力の添字の列",
      "エラー": "値域外・非有限の値があれば invalid_argument"
    } */
    [[nodiscard]] std::vector<std::size_t> rank(std::span<const CandidateDanger> candidates) const override;

  private:
    /* config_: 重大危険と信頼度の閾値。構築時に検証済み */
    CatastropheGateConfig config_{};
};

} // namespace kadoka::score_fusion
