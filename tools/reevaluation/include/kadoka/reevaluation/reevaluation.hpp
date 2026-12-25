#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::reevaluation {

/* {
  "責務": "ゲームと元データを一意に指す識別子を保持する",
  "フィールド": {
    "game": "ゲーム識別子（例: shogi）",
    "dataset_id": "元データ集合ID",
    "dataset_revision": "上書きされない元データのrevision",
    "sample_id": "元サンプルID"
  },
  "補足": "同じsample_idでもgameまたはdataset_revisionが異なれば別サンプルとして扱う"
} */
struct SampleKey {
    std::string game;
    std::string dataset_id;
    std::string dataset_revision;
    std::string sample_id;
};

/* {
  "責務": "ゲームごとの信頼度根拠を、ゲームに依存しない形で保持する",
  "フィールド": {
    "confidence": "0から1の信頼度",
    "uncertainty": "信頼度の補数（0から1）",
    "engine_disagreement": "評価器間の不一致（0から1）。未提供はnullopt",
    "evidence_count": "信頼度の計算に寄与した根拠の数（1以上）"
  },
  "補足": "confidenceとuncertaintyの和は1に対して1e-12以内でなければならない"
} */
struct ReevaluationEvidence {
    double confidence = 0.0;
    double uncertainty = 1.0;
    std::optional<double> engine_disagreement;
    std::size_t evidence_count = 0;
};

/* {
  "責務": "1サンプルの再評価依頼を保持する",
  "フィールド": {
    "key": "再評価対象の識別子",
    "evidence": "依頼時点の信頼度根拠",
    "priority": "再評価の優先度（0から1）",
    "evaluator_ids": "依頼する評価器ID。空や重複は不可"
  }
} */
struct ReevaluationRequest {
    SampleKey key;
    ReevaluationEvidence evidence;
    double priority = 0.0;
    std::vector<std::string> evaluator_ids;
};

/* {
  "責務": "再評価結果の全体状態を区別する",
  "値": {
    "completed": "全ての評価器が成功した",
    "partial": "一部の評価器が失敗し、残りは成功した",
    "failed": "全ての評価器が失敗した、または依頼自体が無効だった"
  }
} */
enum class ReevaluationStatus : std::uint8_t { completed, partial, failed };

/* {
  "責務": "再評価の結果と評価器ごとの成否を、元サンプルの識別子と共に保持する",
  "フィールド": {
    "key": "元サンプルの識別子（元データは変更しない）",
    "status": "全体の状態",
    "completed_evaluator_ids": "成功した評価器ID",
    "failed_evaluator_ids": "失敗した評価器ID",
    "error": "依頼全体の失敗理由。個別の失敗はfailed_evaluator_idsと合わせて記録する"
  }
} */
struct ReevaluationResult {
    SampleKey key;
    ReevaluationStatus status = ReevaluationStatus::failed;
    std::vector<std::string> completed_evaluator_ids;
    std::vector<std::string> failed_evaluator_ids;
    std::optional<std::string> error;
};

/* {
  "責務": "SampleKeyの必須項目が空でないことを検証する",
  "処理": [
    "1: game・dataset_id・dataset_revision・sample_idが空でないか確かめる"
  ],
  "引数": {"key": "検証する識別子"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "空の項目があればstd::invalid_argument"
} */
void validate_sample_key(const SampleKey& key);

/* {
  "責務": "信頼度根拠が範囲と整合性を満たすことを検証する",
  "処理": [
    "1: confidence・uncertaintyが有限な[0,1]内か確かめる",
    "2: confidenceとuncertaintyの和が1に対して1e-12以内か確かめる",
    "3: 提供されたengine_disagreementが有限な[0,1]内か確かめる",
    "4: evidence_countが1以上か確かめる"
  ],
  "引数": {"evidence": "検証する信頼度根拠"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外・非有限・整合しない値があればstd::invalid_argument"
} */
void validate_evidence(const ReevaluationEvidence& evidence);

/* {
  "責務": "再評価依頼が契約を満たすことを検証する",
  "処理": [
    "1: SampleKeyを検証する",
    "2: 信頼度根拠を検証する",
    "3: priorityが有限な[0,1]内か確かめる",
    "4: evaluator_idsが1件以上で、空文字や重複がないか確かめる"
  ],
  "引数": {"request": "検証する依頼"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "契約違反があればstd::invalid_argument"
} */
void validate_request(const ReevaluationRequest& request);

/* {
  "責務": "信頼度根拠から再評価の優先度を計算する差し替え境界を提供する",
  "処理": [
    "1: 信頼度根拠を検証する",
    "2: 0から1の優先度を返す"
  ],
  "フィールド": {}
} */
class ReevaluationPriority {
  public:
    /* {
      "責務": "派生クラスを基底型経由で安全に破棄する",
      "処理": [],
      "引数": {},
      "戻り値": "なし"
    } */
    virtual ~ReevaluationPriority() = default;

    /* {
      "責務": "信頼度根拠から再評価の優先度を返す",
      "処理": ["1: 根拠を検証する", "2: 優先度を0から1で返す"],
      "引数": {"evidence": "優先度の元になる信頼度根拠"},
      "戻り値": "0から1の優先度",
      "エラー": "根拠が無効ならstd::invalid_argument"
    } */
    [[nodiscard]] virtual double priority(const ReevaluationEvidence& evidence) const = 0;
};

/* {
  "責務": "信頼度の補数と評価器間の不一致を重み付き平均して優先度を計算するv1実装",
  "フィールド": {
    "uncertainty_weight": "信頼度の補数に与える重み（0以上）",
    "disagreement_weight": "評価器間の不一致に与える重み（0以上）"
  },
  "補足": "不一致が未提供の場合は0として扱う。既定の0.5・0.5は、信頼度の集約で各根拠を等重みにする方針と揃えたもの"
} */
class WeightedReevaluationPriority final : public ReevaluationPriority {
  public:
    /* {
      "責務": "重みを検証して優先度計算器を作る",
      "処理": [
        "1: 両重みが有限かつ0以上か確かめる",
        "2: 両重みの和が有限で正か確かめる"
      ],
      "引数": {
        "uncertainty_weight": "信頼度の補数の重み",
        "disagreement_weight": "評価器間の不一致の重み"
      },
      "戻り値": "なし",
      "エラー": "無効な重みがあればstd::invalid_argument"
    } */
    explicit WeightedReevaluationPriority(double uncertainty_weight = 0.5, double disagreement_weight = 0.5);

    /* {
      "責務": "重み付き平均で0から1の優先度を計算する",
      "処理": [
        "1: 信頼度根拠を検証する",
        "2: 不一致の未提供を0として重み付き平均を計算する",
        "3: 0から1に収めて返す"
      ],
      "引数": {"evidence": "優先度の元になる信頼度根拠"},
      "戻り値": "0から1の優先度",
      "副作用": "なし",
      "エラー": "根拠が無効ならstd::invalid_argument"
    } */
    [[nodiscard]] double priority(const ReevaluationEvidence& evidence) const override;

  private:
    double uncertainty_weight_;
    double disagreement_weight_;
};

/* {
  "責務": "ゲーム固有の信頼度入力を共通のReevaluationEvidenceへ変換する境界を提供する",
  "処理": [
    "1: ゲーム固有の入力から信頼度を計算する",
    "2: 共通の根拠へ写し、検証して返す"
  ],
  "フィールド": {}
} */
template <typename Sample> class ConfidenceAdapter {
  public:
    /* {
      "責務": "派生クラスを基底型経由で安全に破棄する",
      "処理": [],
      "引数": {},
      "戻り値": "なし"
    } */
    virtual ~ConfidenceAdapter() = default;

    /* {
      "責務": "ゲーム固有の入力を共通の信頼度根拠へ変換する",
      "処理": ["1: 入力から信頼度を計算する", "2: 共通の根拠として返す"],
      "引数": {"sample": "ゲーム固有の信頼度入力"},
      "戻り値": "共通の信頼度根拠",
      "副作用": "なし",
      "エラー": "入力が無効ならstd::invalid_argument"
    } */
    [[nodiscard]] virtual ReevaluationEvidence adapt(const Sample& sample) const = 0;
};

} /* namespace kadoka::reevaluation */
