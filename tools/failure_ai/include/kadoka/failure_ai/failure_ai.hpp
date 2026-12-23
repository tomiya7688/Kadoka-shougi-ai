#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::failure_ai {

// 集計する失敗局面の既定の上限件数。Issue #282 で上限値は未確定のため、64 を採る。
inline constexpr std::size_t kDefaultMaxPositions = 64;

// 局面を失敗局面として採用する既定の最小失敗回数。#269 の失敗事例メモリ（別ブランチ）の kDefaultMinCount と同じ 2 を採る。
inline constexpr std::size_t kDefaultMinFailures = 2;

// 重みの合計が1からずれてよい許容誤差。
inline constexpr double kWeightSumTolerance = 1e-9;

/* {
  "責務": "FailureObservation: 現行Bestとの1局の結果から、局面の観測（負けた局面かどうかと特徴量）を表す",
  "フィールド": "position_key: 局面の識別子（空不可）、lost: 現行Bestがこの局面の後に負けたか、features: 局面の特徴量（有限かつ0以上、全観測で同じ長さ）"
} */
struct FailureObservation {
    std::string position_key;
    bool lost = false;
    std::vector<double> features;
};

/* {
  "責務": "FailureTally: 失敗局面1件の失敗回数と特徴量を表す",
  "フィールド": "position_key: 局面の識別子、failures: 失敗回数（1以上）、features: 局面の特徴量"
} */
struct FailureTally {
    std::string position_key;
    std::size_t failures = 0;
    std::vector<double> features;
};

/* {
  "責務": "FailureAiConfig: 対抗AIの設定（特徴量ごとの非負の重み、合計1）と、元になった集計の件数を表す",
  "フィールド": "feature_names: 特徴量の名前、weights: 特徴量ごとの重み（0以上1以下、合計1）、source_positions: 元にした失敗局面数、total_failures: 元にした失敗回数の合計"
} */
struct FailureAiConfig {
    std::vector<std::string> feature_names;
    std::vector<double> weights;
    std::size_t source_positions = 0;
    std::size_t total_failures = 0;
};

/* {
  "責務": "tally_failures: 観測から局面ごとの失敗回数を数え、最小失敗回数で絞り、失敗回数の多い順に上限件数まで返す",
  "処理": "1: 上限と最小失敗回数を検査する 2: 各観測の識別子と特徴量を検査する 3: 局面ごとに負け回数を数え、特徴量の食い違いを拒否する 4: 最小失敗回数未満を除く 5: 失敗回数の多い順（同数は識別子順）に並べ、上限件数で切る",
  "引数": "observations: 観測の一覧、max_positions: 返す失敗局面の上限件数（1以上）、min_failures: 採用する最小失敗回数（1以上）",
  "戻り値": "失敗局面の一覧（失敗回数の多い順）",
  "副作用": "なし",
  "エラー": "上限や最小失敗回数が0、識別子が空、特徴量が非有限・負・長さ不一致、同じ局面で特徴量が食い違う場合は invalid_argument を送出する",
  "補足": "負けなかった観測は失敗回数に含めないが、入力の検査は全観測に対して行う。"
} */
std::vector<FailureTally> tally_failures(std::span<const FailureObservation> observations,
                                         std::size_t max_positions = kDefaultMaxPositions,
                                         std::size_t min_failures = kDefaultMinFailures);

/* {
  "責務": "make_failure_ai_config: 失敗局面の特徴量を失敗回数で重み付けして足し合わせ、非負で合計1の重みを作る",
  "処理": "1: 入力の空と特徴量名を検査する 2: 各局面の特徴量の長さを検査する 3: 失敗回数で重み付けした和を特徴量ごとに求める 4: 和の合計で割って合計1にする 5: 設定を検査して返す",
  "引数": "tallies: 失敗局面の一覧、feature_names: 特徴量の名前（特徴量と同じ長さ）",
  "戻り値": "対抗AIの設定（重みは非負で合計1）",
  "副作用": "なし",
  "エラー": "局面の一覧が空、特徴量名が空または長さが合わない、重みの合計が0になる（特徴量が全て0）場合は invalid_argument を送出する",
  "補足": "重みは失敗回数に比例する寄与で決まるため、失敗の多い局面の特徴が大きい重みになる。"
} */
FailureAiConfig make_failure_ai_config(std::span<const FailureTally> tallies,
                                       const std::vector<std::string>& feature_names);

/* {
  "責務": "validate_failure_ai_config: 対抗AIの設定が使える範囲にあるかを検査する",
  "処理": "1: 空でないことと名前と重みの長さが一致することを検査する 2: 各重みが有限かつ0以上1以下かを検査する 3: 重みの合計が1に許容誤差の範囲で等しいかを検査する 4: 元の件数が1以上かを検査する",
  "引数": "config: 検査する設定",
  "戻り値": "なし（問題がなければ何もしない）",
  "副作用": "なし",
  "エラー": "重みが空、名前と長さが不一致、重みが非有限・負・1超、合計が1から外れる、元の件数が0の場合は invalid_argument を送出する",
  "補足": "Issue #282 の対抗AIの学習・対局評価・Core への接続は未実装（依存: 学習基盤 / 対局評価 / Core）。"
} */
void validate_failure_ai_config(const FailureAiConfig& config);

} // namespace kadoka::failure_ai
