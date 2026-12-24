#pragma once

// {
//   責務: [decision_confidence_v1: 根候補の探索結果から「この手は変わりにくいか」を0..1で算出し、con停止の可否を判定する純粋関数を提供する],
//   依存: [標準ライブラリのみ（Core・探索・評価に依存しない）]
// }

#include <string>

namespace kadoka::merry_slime {

// {
//   責務: [kDecisionConfidenceVersion: decision_confidence の算出版。閾値・重みを変えたら必ず上げ、設定hashへ含める],
//   補足: [v1 の閾値・重みは Issue #16 の仮の値。実測後に定義する]
// }
inline constexpr const char* kDecisionConfidenceVersion = "decision_confidence_v1";

// {
//   責務: [DecisionConfidenceInput: 根候補の探索結果から取った、decision confidence の入力特徴],
//   フィールド: [completed_depth: 完了した最大の反復深化深さ（0以上）] [min_depth: confidence停止を許す最低深さ（1以上。仮の値は Issue #16）]
//   [best_second_gap_cp: 1位と2位の統合スコア差（cp相当、0以上の有限値）] [second_fully_completed: 2位も completed_depth まで完了しているか]
//   [stable_depths: best move が連続して変わらなかった完了深さの数（0以上）] [pv_prefix_stable_plies: 直近の完了深さ間で一致したPV接頭辞の手数（0以上）]
//   [score_volatility_cp: 直近の完了深さ間の根スコアの変動幅（cp相当、0以上の有限値）] [aspiration_failures: fail-high/fail-low の回数（0以上）]
//   [tactical_instability: 王手・詰み・千日手など不安定要因があるか]
// }
struct DecisionConfidenceInput {
    int completed_depth = 0;
    int min_depth = 4;
    double best_second_gap_cp = 0.0;
    bool second_fully_completed = false;
    int stable_depths = 0;
    int pv_prefix_stable_plies = 0;
    double score_volatility_cp = 0.0;
    int aspiration_failures = 0;
    bool tactical_instability = false;
};

// {
//   責務: [DecisionConfidenceResult: decision confidence の算出結果を保持する],
//   フィールド: [value: 0以上1以下の確度] [may_stop: con停止へ渡してよいか] [version: 算出版（kDecisionConfidenceVersion）]
//   [reason: may_stop が偽の場合の理由（停止可能なら "ok"）]
// }
struct DecisionConfidenceResult {
    double value = 0.0;
    bool may_stop = false;
    std::string version = kDecisionConfidenceVersion;
    std::string reason;
};

// {
//   責務: [evaluate_decision_confidence: 入力特徴から decision confidence と停止可否を算出する純粋関数],
//   処理: [1: 入力の範囲を検証する] [2: 2位が未完了、または最低深さ未満なら停止不可にする]
//   [3: gap・安定深さ・PV接頭辞・変動幅の各項を0..1へ正規化し重み付き和を取る] [4: 失敗回数・不安定要因を減点する]
//   [5: 値が停止閾値以上で、連続安定が2深さ以上、不安定要因が無い場合だけ停止可能にする],
//   引数: [input: 探索結果の特徴],
//   戻り値: [result: 確度・停止可否・版・理由],
//   副作用: [なし],
//   エラー: [std::invalid_argument: min_depth が1未満、completed_depth・件数が負、数値が有限でない場合]
// }
DecisionConfidenceResult evaluate_decision_confidence(const DecisionConfidenceInput& input);

} // namespace kadoka::merry_slime
