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

// 失敗局面のうち未見の評価用に分ける既定の割合。Issue #282 で未確定のための仮の値（0.2）。
inline constexpr double kDefaultHeldOutRatio = 0.2;

// 未見失敗の評価に必要な既定の最小対局数。Issue #282 で未確定のための仮の値（200）。
inline constexpr std::size_t kDefaultMinHeldOutGames = 200;

// 未見失敗での負け率の改善として必要な既定の最小差。Issue #282 で未確定のための仮の値（0.05）。
inline constexpr double kDefaultMinLossRateImprovement = 0.05;

// 一般局面の評価での許容する既定の最大低下量。Issue #282 で未確定のための仮の値（0.02）。
inline constexpr double kDefaultMaxBaselineDrop = 0.02;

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

/* {
  "責務": "FailureSplit: 失敗局面を重み作成に使う訓練用と、未見の評価用に分けた結果を表す",
  "フィールド": "train: 重み作成に使う失敗局面、held_out: 重みに使わず未見失敗の評価に使う失敗局面",
  "補足": "両方とも position_key の昇順ではなく、分割関数が決めた順（入力の順）で並ぶ。"
} */
struct FailureSplit {
    std::vector<FailureTally> train;
    std::vector<FailureTally> held_out;
};

/* {
  "責務": "split_held_out: 失敗局面を識別子のハッシュで訓練用と未見評価用に決定的に分ける",
  "処理": "1: 割合が0より大きく1未満かを検査する 2: 各局面の識別子を固定のハッシュで1万分率のバケットに写す 3: バケットが割合未満なら未見評価用、それ以外は訓練用へ入れる",
  "引数": "tallies: 失敗局面の一覧、held_out_ratio: 未見評価用に回す割合（0より大きく1未満）",
  "戻り値": "訓練用と未見評価用に分けた結果",
  "副作用": "なし",
  "エラー": "割合が非有限・0以下・1以上の場合、または識別子が空の局面がある場合は invalid_argument を送出する",
  "補足": "分割は識別子だけで決まるため、後から局面が増えても既存の局面の所属は変わらない。どちらかの側が空になっても拒否せず、空の評価用は昇格判定で拒否する。"
} */
FailureSplit split_held_out(std::span<const FailureTally> tallies, double held_out_ratio = kDefaultHeldOutRatio);

/* {
  "責務": "PromotionDecision: 対抗AIの候補をリーグへ送るかどうかの判定結果を表す",
  "値": "kKeepOutOfLeague: リーグに送らず候補のままにする、kEligibleForLeagueChallenge: リーグの挑戦に進める候補にする（昇格ではない）",
  "補足": "この判定は自動で昇格を決めない。kEligibleForLeagueChallenge でも、リーグ側の別の評価を経て初めて昇格する。"
} */
enum class PromotionDecision {
    kKeepOutOfLeague,
    kEligibleForLeagueChallenge,
};

/* {
  "責務": "CandidateEvaluation: 対抗AIの候補を未見失敗と一般局面で評価した集計の値を表す",
  "フィールド": "held_out_games: 未見失敗での対局数、held_out_loss_rate_before: 候補が無い現行Bestの未見失敗での負け率（0以上1以下）、held_out_loss_rate_after: 候補を使った時の未見失敗での負け率（0以上1以下）、baseline_score_delta: 一般局面での得点の変化量（有限）",
  "補足": "値は対局評価（依存: 対局評価）で得た値を呼び出し側が与える。この構造体は対局を行わない。"
} */
struct CandidateEvaluation {
    std::size_t held_out_games = 0;
    double held_out_loss_rate_before = 0.0;
    double held_out_loss_rate_after = 0.0;
    double baseline_score_delta = 0.0;
};

/* {
  "責務": "judge_promotion: 評価した候補を、未見失敗の改善と一般局面の低下の既定の条件で判定する",
  "処理": "1: 評価の値が有効かを検査する 2: 未見失敗の対局数が最小数以上かを確認する 3: 負け率が最小差以上改善したかを確認する 4: 一般局面の低下が許容量以内かを確認する 5: 全て満たす時だけリーグへ送る判定にする",
  "引数": "evaluation: 候補の評価の値、min_games: 必要な最小対局数（1以上）、min_improvement: 必要な負け率の最小改善（0以上1以下）、max_baseline_drop: 許容する一般局面の最大低下量（0以上）",
  "戻り値": "PromotionDecision の判定結果",
  "副作用": "なし",
  "エラー": "負け率が0未満・1超・非有限、一般局面の差が非有限、引数が範囲外の場合は invalid_argument を送出する",
  "補足": "この関数は昇格を決めず、リーグへ送るかどうかだけを返す。判定の既定値は Issue #282 で未確定の仮の値。"
} */
PromotionDecision judge_promotion(const CandidateEvaluation& evaluation,
                                  std::size_t min_games = kDefaultMinHeldOutGames,
                                  double min_improvement = kDefaultMinLossRateImprovement,
                                  double max_baseline_drop = kDefaultMaxBaselineDrop);

} // namespace kadoka::failure_ai
