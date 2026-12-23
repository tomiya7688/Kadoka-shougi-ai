#pragma once

/*
{
  "責務": [
    "十字架のロザリオ（#388）の保険評価（事故後の復旧価値・分散・補償・保険料・補償外の尾部・InsuredScore）を、探索に依存しない純関数と値の構造として提供する"
  ],
  "依存": [
    "標準ライブラリのみ"
  ]
}
*/

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::rosario {

/*
{
  "責務": {
    "AccidentType": "候補手の後に起こりうる事故の種類（v0の8種）"
  },
  "補足": [
    "列挙値の順序は変えない（テストと telemetry が添字として使う）"
  ]
}
*/
enum class AccidentType {
    TacticalRefutation,
    MajorPieceLoss,
    KingAttack,
    FailedAttack,
    FailedSacrifice,
    PromotionFailure,
    StructureCollapse,
    SearchUncertainty,
};

/*
{
  "責務": {
    "RecoveryKind": "事故後に残る復旧手段の種類（救済資源の種類）。同じ種類の経路は1つの資源として数える"
  },
  "補足": [
    "列挙値の順序は変えない（RecoveryDiversity は種類ごとの確率で測る）"
  ]
}
*/
enum class RecoveryKind {
    KingEscape,
    Counterplay,
    Compensation,
    Simplification,
    MaterialRecovery,
    KingShelter,
    PieceRetreat,
    AlternativePlan,
};

// 復旧手段の種類の数（RecoveryKind の要素数）
inline constexpr std::size_t kRecoveryKindCount = 8;

/*
{
  "責務": {
    "InsuranceConfig": "保険評価の設定値（重み・集約の尾部・生存の下限・成立の閾値）を持つ"
  },
  "フィールド": {
    "lambda": "補償の重み（0以上）。仮の値（#388）",
    "premium_weight": "保険料の重み（0以上）。仮の値（#388）",
    "uninsured_weight": "補償外の尾部の重み（0以上）。仮の値（#388）",
    "cvar_alpha": "補償の集約で最も悪い側の質量の割合（(0,1]）。仮の値（#388）",
    "viable_probability": "復旧が成立したとみなす最小の復旧確率（(0,1]）。仮の値（#388）",
    "survival_floor": "生存の下限。これより低い復旧後の値の経路は無かったものとする（[-1,1]）。仮の値（#388）"
  },
  "補足": [
    "既定値はすべて実測前の仮の値であり、Issue #388 の採用条件（実測後に閾値を定義する）で確定する"
  ]
}
*/
struct InsuranceConfig {
    double lambda = 1.0;             // 補償の重み #388 仮の値
    double premium_weight = 1.0;     // 保険料の重み #388 仮の値
    double uninsured_weight = 1.0;   // 補償外の尾部の重み #388 仮の値
    double cvar_alpha = 0.2;         // 補償の尾部の割合 #388 仮の値
    double viable_probability = 0.3; // 復旧成立の最小確率 #388 仮の値
    double survival_floor = -0.5;    // 生存の下限 #388 仮の値
};

/*
{
  "責務": {
    "RecoveryRoute": "事故後の復旧経路1本（手段の種類・成功確率・復旧後の値・推定の信頼度）を表す"
  },
  "フィールド": {
    "kind": "復旧手段の種類",
    "probability": "復旧に成功する確率（[0,1]）",
    "recovered_value": "復旧後の値（手番側から見て高いほど良い、[-1,1]）",
    "confidence": "この経路の推定の信頼度（[0,1]）。低いほど補償を割り引く"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "範囲外・非有限の値を検査で拒否する（検査は評価時に行う）"
  }
}
*/
struct RecoveryRoute {
    RecoveryKind kind = RecoveryKind::KingEscape;
    double probability = 0.0;
    double recovered_value = 0.0;
    double confidence = 0.0;
};

/*
{
  "責務": {
    "AccidentCase": "候補手の1つの事故シナリオ（種類・発生の重み・事故直後の値・復旧経路の列）を表す"
  },
  "フィールド": {
    "type": "事故の種類",
    "weight": "事故の発生の重み（[0,1]。全事故の重みの和は1以下）",
    "crash_value": "事故直後の値（[-1,1]）",
    "routes": "復旧経路の列（空でもよい）"
  }
}
*/
struct AccidentCase {
    AccidentType type = AccidentType::SearchUncertainty;
    double weight = 0.0;
    double crash_value = 0.0;
    std::vector<RecoveryRoute> routes{};
};

/*
{
  "責務": {
    "AccidentEvaluation": "1つの事故シナリオの保険評価の結果（復旧確率・多様性・補償・補償外判定）を表す"
  },
  "フィールド": {
    "type": "事故の種類",
    "weight": "事故の発生の重み",
    "crash_value": "事故直後の値",
    "recovered_value": "復旧後の値（成功確率で重み付けした代表経路の平均。復旧手段が無ければ crash_value）",
    "recovery_probability": "少なくとも1つの復旧手段が成功する確率（RecoveryProbability）",
    "diversity": "復旧手段の多様性（RecoveryDiversity、[0,1)）",
    "confidence": "復旧の推定の信頼度（成功確率で重み付けした平均）",
    "coverage": "この事故の補償（Coverage、[0,1]）",
    "uninsured": "復旧成立の確率が閾値に届かず、補償外の尾部に入るか",
    "dropped_routes": "生存の下限を下回ったため除いた経路の数"
  }
}
*/
struct AccidentEvaluation {
    AccidentType type = AccidentType::SearchUncertainty;
    double weight = 0.0;
    double crash_value = 0.0;
    double recovered_value = 0.0;
    double recovery_probability = 0.0;
    double diversity = 0.0;
    double confidence = 0.0;
    double coverage = 0.0;
    bool uninsured = false;
    std::size_t dropped_routes = 0;
};

/*
{
  "責務": {
    "Premium": "候補手の保険料の内訳（即時の価値の犠牲・手番の損・受け駒のコスト・機会損失）を表す"
  },
  "フィールド": {
    "immediate_sacrifice": "即時の価値の犠牲（0以上）",
    "tempo_cost": "手番の損（0以上）",
    "passive_piece_cost": "駒を遊ばせるコスト（0以上）",
    "opportunity_cost": "機会損失（0以上）"
  }
}
*/
struct Premium {
    double immediate_sacrifice = 0.0;
    double tempo_cost = 0.0;
    double passive_piece_cost = 0.0;
    double opportunity_cost = 0.0;
};

/*
{
  "責務": {
    "InsurancePolicy": "候補手1つの保険契約（通常評価・保険料・補償・補償外の尾部・InsuredScore と事故ごとの内訳）を表す（telemetry 用）"
  },
  "フィールド": {
    "primary_value": "通常評価（PrimaryValue）",
    "premium": "保険料の合計（InsurancePremium）",
    "coverage": "事故の集約による補償（InsuranceCoverage、尾部の平均）",
    "uninsured_tail": "復旧成立しない事故の重みの合計（UninsuredTail）",
    "insured_score": "保険を含めた評価（InsuredScore）",
    "accidents": "事故ごとの評価"
  }
}
*/
struct InsurancePolicy {
    double primary_value = 0.0;
    double premium = 0.0;
    double coverage = 0.0;
    double uninsured_tail = 0.0;
    double insured_score = 0.0;
    std::vector<AccidentEvaluation> accidents{};
};

/*
{
  "責務": {
    "recovery_gain": "事故後の復旧幅（RecoveryGain）を復旧後の値から事故直後の値を引いて求める"
  },
  "処理": [
    "1: 両方の値が [-1,1] の有限値かを確かめる",
    "2: 復旧後の値から事故直後の値を引く"
  ],
  "引数": {
    "crash_value": "事故直後の値",
    "recovered_value": "復旧後の値"
  },
  "戻り値": {
    "gain": "復旧幅（[-2,2]）"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "値が範囲外または非有限"
  },
  "補足": [
    "復旧幅だけでは大事故ほど得になる報酬の悪用が起きるため、補償は復旧後の値で測り、この値を補償に使わない"
  ]
}
*/
[[nodiscard]] double recovery_gain(double crash_value, double recovered_value);

/*
{
  "責務": {
    "recovery_probability": "復旧手段の種類ごとの成功確率から、少なくとも1つ成功する確率を独立性の仮定（#388）で求める"
  },
  "処理": [
    "1: 各確率が [0,1] の有限値かを確かめる",
    "2: 1 から各確率の補数の積を引く"
  ],
  "引数": {
    "kind_probabilities": "復旧手段の種類ごとの成功確率（同じ種類は代表1つだけを渡す）"
  },
  "戻り値": {
    "probability": "少なくとも1つ成功する確率（[0,1]）。空なら 0"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "確率が範囲外または非有限"
  }
}
*/
[[nodiscard]] double recovery_probability(std::span<const double> kind_probabilities);

/*
{
  "責務": {
    "recovery_diversity": "復旧手段の種類の分散を Gini-Simpson 指数（1 - Σs²）で求める"
  },
  "処理": [
    "1: 各確率が [0,1] の有限値かを確かめる",
    "2: 合計が 0 なら 0 を返す",
    "3: 合計で割った各種類の割合 s を求める",
    "4: 1 から Σs² を引く"
  ],
  "引数": {
    "kind_probabilities": "復旧手段の種類ごとの成功確率"
  },
  "戻り値": {
    "diversity": "多様性（[0,1)）。経路が1種類だけなら 0"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "確率が範囲外または非有限"
  },
  "補足": [
    "保険の経路が1本だけなら脆いという設計（#388 の RecoveryDiversity）を、種類の割合で表す"
  ]
}
*/
[[nodiscard]] double recovery_diversity(std::span<const double> kind_probabilities);

/*
{
  "責務": {
    "tail_weighted_mean": "値の列を重み付きで並べ、悪い側の質量 alpha の平均（CVaR 型の下側平均）を求める"
  },
  "処理": [
    "1: 値と重みの件数が同じか、値が有限か、重みが非負の有限値かを確かめる",
    "2: 重みの合計 W が 0 なら 0 を返す",
    "3: 値の小さい順（同値は添字の順）に並べる",
    "4: 質量 alpha * W を小さい値から順に埋める",
    "5: 埋めた値の重み付き和を質量で割って返す"
  ],
  "引数": {
    "values": "事故ごとの値",
    "weights": "事故ごとの重み",
    "alpha": "悪い側の質量の割合（(0,1]）。1 なら重み付き平均"
  },
  "戻り値": {
    "mean": "悪い側の平均"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "件数の不一致・非有限・負の重み・alpha が (0,1] の外"
  }
}
*/
[[nodiscard]] double tail_weighted_mean(std::span<const double> values, std::span<const double> weights, double alpha);

/*
{
  "責務": {
    "insurance_premium": "保険料の4項目を合計する"
  },
  "処理": [
    "1: 各項目が 0 以上の有限値かを確かめる",
    "2: 4項目を合計する"
  ],
  "引数": {
    "premium": "保険料の内訳"
  },
  "戻り値": {
    "total": "保険料の合計（0以上）"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "負の値または非有限の値がある"
  }
}
*/
[[nodiscard]] double insurance_premium(const Premium& premium);

/*
{
  "責務": {
    "evaluate_accident": "1つの事故シナリオの復旧確率・多様性・補償・補償外判定を求める"
  },
  "処理": [
    "1: 設定と事故の値を検査する",
    "2: 生存の下限を下回る経路を除き、除いた数を数える",
    "3: 復旧手段の種類ごとに成功確率が最大の経路を代表にする（同じ資源を二重に数えない）",
    "4: 代表の確率から復旧確率と多様性を求める",
    "5: 成功確率で重み付けして復旧後の値と信頼度を求める（代表が無ければ事故直後の値と 0）",
    "6: 補償を 確率 * 正規化した復旧後の値 * 多様性 * 信頼度 とし [0,1] に収める",
    "7: 復旧確率が viable_probability 未満なら補償外とする"
  ],
  "引数": {
    "accident": "事故シナリオ",
    "config": "保険評価の設定"
  },
  "戻り値": {
    "evaluation": "事故ごとの評価"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "設定・事故の値のいずれかが範囲外または非有限"
  },
  "補足": [
    "補償は復旧後の値で測り、事故直後の値や復旧幅を使わない（大事故による報酬の悪用を防ぐ）",
    "経路が1本だけなら多様性が 0 になり補償も 0 になる。補償外にはならない"
  ]
}
*/
[[nodiscard]] AccidentEvaluation evaluate_accident(const AccidentCase& accident, const InsuranceConfig& config);

/*
{
  "責務": {
    "build_insurance_policy": "候補手1つの保険契約を、事故集合・保険料・通常評価から組み立てる"
  },
  "処理": [
    "1: 設定を検査し、事故の重みの合計が 1 以下かを確かめる",
    "2: 各事故を evaluate_accident で評価する",
    "3: 補償を、事故の補償の重み付き尾部平均（tail_weighted_mean）として求める",
    "4: 補償外の尾部を、補償外の事故の重みの合計として求める",
    "5: 保険料を合計する",
    "6: insured_score で保険を含めた評価を求める"
  ],
  "引数": {
    "primary_value": "通常評価（有限）",
    "premium": "保険料の内訳",
    "accidents": "事故シナリオの列",
    "config": "保険評価の設定"
  },
  "戻り値": {
    "policy": "候補手1つの保険契約（telemetry 用の内訳を含む）"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "設定・通常評価・保険料・事故のいずれかが範囲外または非有限、または事故の重みの合計が 1 を超える"
  }
}
*/
[[nodiscard]] InsurancePolicy build_insurance_policy(double primary_value, const Premium& premium,
                                                     std::span<const AccidentCase> accidents,
                                                     const InsuranceConfig& config);

/*
{
  "責務": {
    "insured_score": "通常評価に補償を加え、保険料と補償外の尾部を引いて InsuredScore を求める"
  },
  "処理": [
    "1: 設定の重みが 0 以上の有限値かを確かめる",
    "2: primary + lambda * coverage - premium_weight * premium - uninsured_weight * uninsured_tail を求める"
  ],
  "引数": {
    "primary_value": "通常評価",
    "coverage": "補償（InsuranceCoverage）",
    "premium": "保険料（InsurancePremium）",
    "uninsured_tail": "補償外の尾部（UninsuredTail）",
    "config": "保険評価の設定"
  },
  "戻り値": {
    "score": "InsuredScore（範囲は正規化しない）"
  },
  "副作用": [],
  "エラー": {
    "invalid_argument": "重みが負または非有限、または入力が非有限"
  }
}
*/
[[nodiscard]] double insured_score(double primary_value, double coverage, double premium, double uninsured_tail,
                                   const InsuranceConfig& config);

} // namespace kadoka::rosario
