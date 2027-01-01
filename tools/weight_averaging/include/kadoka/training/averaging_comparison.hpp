#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::training {

/* {
  "責務": "比較対象の候補を表す。SWA・EMA・通常の latest・best のいずれか",
  "値": {
    "swa": "等重み平均（SWA）の平均重み",
    "ema": "指数移動平均（EMA）の平均重み",
    "latest": "通常の最新 checkpoint",
    "best": "CheckpointManager が保存する best checkpoint"
  }
} */
enum class CandidateKind { swa, ema, latest, best };

/* {
  "責務": "候補同士で順位を付けられる指標を表す。各指標の向き（低いほど良いか高いほど良いか）を持つ",
  "値": {
    "validation_loss": "検証損失。低いほど良い",
    "league_rating": "league rating。高いほど良い",
    "old_generation_regression": "旧世代に対する回帰量。低いほど良い",
    "calibration_error": "校正誤差。低いほど良い"
  },
  "補足": "policy entropy は向きの仕様が無いため、ここには含めない（仕様不足で順位付けしない）"
} */
enum class ComparedMetric { validation_loss, league_rating, old_generation_regression, calibration_error };

/* {
  "責務": "1候補の評価値を保持する。未評価の指標は std::nullopt のままにする",
  "フィールド": {
    "kind": "候補の種類",
    "validation_loss": "検証損失（低いほど良い）",
    "league_rating": "league rating（高いほど良い）",
    "old_generation_regression": "旧世代に対する回帰量（低いほど良い）",
    "policy_entropy": "policy entropy。向きの仕様が無いため順位付けには使わず、記録と欠損検査だけに使う",
    "calibration_error": "校正誤差（低いほど良い）"
  },
  "補足": "league rating の評価 runner と評価結果の記録は未実装のため、この値は呼び出し側が与える（依存: league rating の評価 runner）"
} */
struct CandidateMetrics {
    CandidateKind kind;
    std::optional<double> validation_loss;
    std::optional<double> league_rating;
    std::optional<double> old_generation_regression;
    std::optional<double> policy_entropy;
    std::optional<double> calibration_error;
};

/* {
  "責務": "候補の評価指標のうち、未設定のものの名前を返す。比較に必要な5指標の欠損を見つけるために使う",
  "処理": [
    "1: 候補の値が有限であることを検査する",
    "2: validation_loss・league_rating・old_generation_regression・policy_entropy・calibration_error の順に未設定の名前を集める"
  ],
  "引数": {
    "candidate": "検査する候補の評価値"
  },
  "戻り値": "未設定の指標名の一覧。すべて設定済みなら空",
  "副作用": "なし（I/Oを行わない）",
  "エラー": "設定済みの値が非有限なら invalid_argument"
} */
std::vector<std::string> missing_metrics(const CandidateMetrics& candidate);

/* {
  "責務": "指定した指標で最も良い候補の種類を返す。比較の判定を純粋関数として行う",
  "処理": [
    "1: 全候補の値が有限であることと、候補の種類が重複しないことを検査する",
    "2: 指標を設定済みの候補だけを対象にし、向き（低いほど良い・高いほど良い）に従って最良値を探す",
    "3: 最良値を持つ候補が1つなら、その種類を返す。同値の候補が並ぶ場合は決められないため何も返さない"
  ],
  "引数": {
    "candidates": "比較する候補の一覧（種類は重複しないこと）",
    "metric": "判定する指標"
  },
  "戻り値": "最良の候補の種類。対象の候補がない場合や同順位の場合は std::nullopt",
  "副作用": "なし（I/Oを行わない）",
  "エラー": "値が非有限、または候補の種類が重複していれば invalid_argument"
} */
std::optional<CandidateKind> best_candidate(const std::vector<CandidateMetrics>& candidates, ComparedMetric metric);

} /* namespace kadoka::training */
