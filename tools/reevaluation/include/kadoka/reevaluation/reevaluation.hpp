#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::reevaluation {

/*
{
  "責務": "EvaluationStatus: 個別の再評価が有効なラベルを返したかを識別する",
  "値": ["completed: action または value を返し、有効なラベルとして使える", "failed: backend失敗などで有効なラベルを返さない"]
}
*/
enum class EvaluationStatus : std::uint8_t { completed, failed };

/*
{
  "責務": "AgreementState: 複数評価者の再ラベル付けが一致したかを表す",
  "値": ["agreed: 比較できる全項目が許容範囲内で一致", "disagreed: いずれかの項目が一致しない", "undetermined: 比較できる完了結果が2件未満"]
}
*/
enum class AgreementState : std::uint8_t { agreed, disagreed, undetermined };

/*
{
  "責務": "ReevaluationRequest: ゲームに依らず、1件の元サンプルを複数評価者へ依頼する契約を表す",
  "フィールド": {
    "game": "ゲーム識別子（例: shogi, tetris, mahjong）。空不可",
    "dataset_id": "元データ集合ID。空不可",
    "dataset_revision": "上書きされない元revision。空不可",
    "sample_id": "元サンプルID。空不可",
    "state_key": "ゲームごとの局面表現（不透明な文字列）。空不可",
    "observed_action": "元サンプルの着手ラベル（任意）",
    "observed_value": "元サンプルの評価ラベル（任意）",
    "evaluator_ids": "評価者ID。2件以上、互いに異なること"
  },
  "副作用": "なし"
}
*/
struct ReevaluationRequest {
    std::string game;
    std::string dataset_id;
    std::string dataset_revision;
    std::string sample_id;
    std::string state_key;
    std::optional<std::string> observed_action;
    std::optional<double> observed_value;
    std::vector<std::string> evaluator_ids;
};

/*
{
  "責務": "ReevaluationEvaluation: 1評価者の結果と失敗理由を保持する",
  "フィールド": {
    "evaluator_id": "評価者ID（requestのevaluator_idsのいずれか）",
    "status": "completed または failed",
    "action": "評価者の最善手（任意）",
    "value": "評価者の評価値（任意）",
    "error": "failedの理由。completedでは空"
  }
}
*/
struct ReevaluationEvaluation {
    std::string evaluator_id;
    EvaluationStatus status = EvaluationStatus::failed;
    std::optional<std::string> action;
    std::optional<double> value;
    std::string error;
};

/*
{
  "責務": "ReevaluationResult: requestの識別子と観測ラベルを保持したまま、評価者ごとの結果を束ねる",
  "フィールド": {
    "game": "requestから複写したゲーム識別子",
    "dataset_id": "requestから複写した元データ集合ID",
    "dataset_revision": "requestから複写した元revision",
    "sample_id": "requestから複写した元サンプルID",
    "observed_action": "requestから複写した元の着手ラベル",
    "observed_value": "requestから複写した元の評価ラベル",
    "evaluations": "評価者ごとの結果。requestの評価者だけを含み、重複しない"
  }
}
*/
struct ReevaluationResult {
    std::string game;
    std::string dataset_id;
    std::string dataset_revision;
    std::string sample_id;
    std::optional<std::string> observed_action;
    std::optional<double> observed_value;
    std::vector<ReevaluationEvaluation> evaluations;
};

/*
{
  "責務": "AgreementJudgement: 一致判定の結果と、判定に使った数値を保持する",
  "フィールド": {
    "state": "一致判定",
    "completed_count": "completedの件数",
    "action_disagreement": "完了した最善手の不一致度（比較不能なら0）",
    "value_range": "完了した評価値の最大と最小の差（比較不能なら0）",
    "matches_observed_action": "完了手が全て元の着手と一致すればtrue、一つでも違えばfalse、比較できなければnullopt"
  }
}
*/
struct AgreementJudgement {
    AgreementState state = AgreementState::undetermined;
    std::size_t completed_count = 0;
    double action_disagreement = 0.0;
    double value_range = 0.0;
    std::optional<bool> matches_observed_action;
};

/*
{
  "責務": "validate_request: 依頼の必須項目と評価者の一意性を検証する",
  "処理": [
    "1: 必須文字列が空でないことを確認する",
    "2: 評価者が2件以上で互いに異なることを確認する",
    "3: 観測値が有限であることを確認する"
  ],
  "引数": ["request: 検証する依頼"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "違反は std::invalid_argument"
}
*/
void validate_request(const ReevaluationRequest& request);

/*
{
  "責務": "make_result: requestに対する評価結果を、契約違反なしで束ねる",
  "処理": [
    "1: requestを検証する",
    "2: 各結果の評価者がrequestに含まれ、重複しないことを確認する",
    "3: completedは action か value のいずれかを持つことを確認する",
    "4: failedは理由を持つことを確認する",
    "5: requestの識別子と観測ラベルを複写して返す"
  ],
  "引数": ["request: 依頼", "evaluations: 評価者ごとの結果"],
  "戻り値": "ReevaluationResult",
  "副作用": "なし",
  "エラー": "契約違反は std::invalid_argument"
}
*/
[[nodiscard]] ReevaluationResult make_result(const ReevaluationRequest& request,
                                             std::vector<ReevaluationEvaluation> evaluations);

/*
{
  "責務": "judge_agreement: 完了した評価の最善手と評価値が、許容範囲内で一致するかを判定する",
  "処理": [
    "1: value_toleranceが0以上の有限値であることを検証する",
    "2: completedの件数が2未満ならundeterminedを返す",
    "3: 完了した手が2件以上なら全て同じかを比べ、不一致度を計算する",
    "4: 完了した評価値が2件以上なら最大と最小の差を計算する",
    "5: 比較できる項目が無ければundetermined、全項目が許容範囲内ならagreed、それ以外はdisagreed",
    "6: 元の着手と完了手の一致を判定する"
  ],
  "引数": ["result: 評価結果", "value_tolerance: 評価値の許容差（0以上）"],
  "戻り値": "AgreementJudgement",
  "副作用": "なし",
  "エラー": "value_toleranceが不正なら std::invalid_argument"
}
*/
[[nodiscard]] AgreementJudgement judge_agreement(const ReevaluationResult& result, double value_tolerance);

/*
{
  "責務": "ReevaluationSignals: 優先度計算に渡す、正規化済みの不確実性の根拠",
  "フィールド": {
    "uncertainty": "0から1の不確実性",
    "disagreement": "0から1の評価者間不一致（任意）",
    "source_weight": "0から1の出典重み（任意、未指定は1）"
  }
}
*/
struct ReevaluationSignals {
    double uncertainty = 0.0;
    std::optional<double> disagreement;
    std::optional<double> source_weight;
};

/*
{
  "責務": "ReevaluationPriorityCalculator: 再評価の優先度を0から1で返す差し替え境界",
  "処理": ["1: 不確実性の根拠から優先度を計算する"],
  "フィールド": []
}
*/
class ReevaluationPriorityCalculator {
  public:
    /*
    {
      "責務": "~ReevaluationPriorityCalculator: 派生計算器を基底型経由で安全に破棄する",
      "処理": [],
      "引数": [],
      "戻り値": []
    }
    */
    virtual ~ReevaluationPriorityCalculator() = default;

    /*
    {
      "責務": "priority: 不確実性の根拠から再評価の優先度を返す",
      "処理": ["1: 根拠を検証する", "2: 利用可能な根拠から0から1の優先度を計算する"],
      "引数": ["signals: 正規化済みの根拠"],
      "戻り値": "0から1の優先度",
      "エラー": "範囲外・非有限の根拠は std::invalid_argument"
    }
    */
    [[nodiscard]] virtual double priority(const ReevaluationSignals& signals) const = 0;
};

/*
{
  "責務": "PriorityWeights: 不確実性と評価者間不一致の相対重み",
  "フィールド": {
    "uncertainty": "不確実性の重み（0以上の有限値）",
    "disagreement": "不一致の重み（0以上の有限値）"
  },
  "補足": "両方0は不可。根拠が無い項の重みは平均から除外する"
}
*/
struct PriorityWeights {
    double uncertainty = 1.0;
    double disagreement = 1.0;
};

/*
{
  "責務": "WeightedPriorityCalculator: 利用可能な根拠の重み付き平均に出典重みを掛けるv1の優先度計算器",
  "フィールド": {"weights": "各根拠の相対重み"}
}
*/
class WeightedPriorityCalculator final : public ReevaluationPriorityCalculator {
  public:
    /*
    {
      "責務": "WeightedPriorityCalculator: 重みを検証して保持する",
      "処理": ["1: 重みが有限・非負で合計が正であることを検証する", "2: 重みを保持する"],
      "引数": ["weights: 相対重み"],
      "戻り値": [],
      "エラー": "不正な重みは std::invalid_argument"
    }
    */
    explicit WeightedPriorityCalculator(PriorityWeights weights);

    /*
    {
      "責務": "priority: 利用可能な根拠の重み付き平均に出典重みを掛けて返す",
      "処理": [
        "1: uncertaintyと任意項の範囲を検証する",
        "2: 利用可能な項だけで重み付き平均を取る",
        "3: 出典重み（未指定は1）を掛ける"
      ],
      "引数": ["signals: 正規化済みの根拠"],
      "戻り値": "0から1の優先度",
      "エラー": "範囲外・非有限は std::invalid_argument"
    }
    */
    [[nodiscard]] double priority(const ReevaluationSignals& signals) const override;

  private:
    PriorityWeights weights_;
};

} // namespace kadoka::reevaluation
