#pragma once

// {
//   責務: [合法手ごとの badness / risk / collapse / confidence を返す交換可能な悪手評価I/Fと、安全手選択helperを提供する],
//   依存: [kadoka_shogi_core（Move・Position・合法手生成）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::bad_move {

using shogi::Move;

// {
//   責務: [BadMoveScore: 1つの合法手に対する悪手評価（値域はすべて [0, 1]）],
//   処理: [1: badness は高いほど危険（0 は悪手の根拠なし、1 は重大悪手）] [2: risk と collapse は未計算なら nullopt] [3: confidence は評価自体の信頼度],
//   フィールド: [move: 評価対象の合法手] [badness: 手そのものの局所的な悪さ] [risk: 相手の応手で咎められる危険（未計算は nullopt）]
//              [collapse: 数手先の大崩壊の深刻度（未計算は nullopt）] [confidence: このスコア自体の信頼度（安全確率ではない）]
// }
struct BadMoveScore {
    Move move{};
    double badness = 0.0;
    std::optional<double> risk{};
    std::optional<double> collapse{};
    double confidence = 0.0;
};

// {
//   責務: [BadMoveEvaluation: 入力された合法手の列に対応する悪手評価の列],
//   処理: [1: 入力と同じ件数・同じ順序で評価を並べる],
//   フィールド: [moves: 入力の合法手と1対1に対応する評価の列]
// }
struct BadMoveEvaluation {
    std::vector<BadMoveScore> moves{};
};

// {
//   責務: [BadMoveEvaluator: 局面と合法手の列から悪手評価を返す共通インターフェース],
//   処理: [1: 入力の合法手だけを受け取る] [2: 入力と同じ順序で各合法手に1件ずつ評価を返す] [3: 局面は変更しない],
//   補足: [合法手生成は担当しない。同じ局面・同じ候補なら同じ結果を返す]
// }
class BadMoveEvaluator {
  public:
    // {
    //   責務: [~BadMoveEvaluator: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~BadMoveEvaluator() = default;

    // {
    //   責務: [name: 評価器の表示名を返す（ログと設定の記録に使う）],
    //   戻り値: [name: 評価器の名前],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;

    // {
    //   責務: [evaluate: 合法手ごとの悪手評価を求める],
    //   処理: [1: 局面を変更せず各合法手を評価する] [2: 入力順に1件ずつ結果を並べる],
    //   引数: [position: 評価の基準となる局面] [legal_moves: 評価対象の合法手（順序は出力順になる）],
    //   戻り値: [evaluation: 合法手ごとの評価。候補が空なら空の結果],
    //   副作用: [なし],
    //   エラー: [派生クラスが定義する]
    // }
    [[nodiscard]] virtual BadMoveEvaluation evaluate(const shogi::Position& position,
                                                     std::span<const Move> legal_moves) const = 0;
};

// {
//   責務: [same_move: 2つの指し手が同じ着手かを、着手の全フィールドで判定する],
//   処理: [1: 移動元（打ちの場合は無し）を比べる] [2: 行先・打つ駒・成りを比べる],
//   引数: [lhs: 比較する指し手] [rhs: 比較する指し手],
//   戻り値: [same: 同じ着手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool same_move(const Move& lhs, const Move& rhs) noexcept;

// {
//   責務: [validate_evaluation: 評価の列が契約を満たすか検査する],
//   処理: [1: 件数が入力の合法手と同じか確かめる] [2: 各位置の手が入力と同じ着手か確かめる（欠落・重複・未知を検出）]
//         [3: badness と confidence が有限かつ [0, 1] か確かめる] [4: risk と collapse が有りなら有限かつ [0, 1] か確かめる],
//   引数: [legal_moves: 入力した合法手の列] [evaluation: 検査する評価の列],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [契約違反があれば std::invalid_argument]
// }
void validate_evaluation(std::span<const Move> legal_moves, const BadMoveEvaluation& evaluation);

// {
//   責務: [SafetySelectionConfig: 安全手選択の閾値と、有効とみなす最小の信頼度を保持する],
//   フィールド: [unsafe_threshold: これ未満の badness を安全候補とする（[0, 1] の有限値）]
//              [min_confidence: これ以上の confidence の評価だけを有効とする（[0, 1] の有限値）]
// }
struct SafetySelectionConfig {
    double unsafe_threshold = 0.5;
    double min_confidence = 0.0;
};

// {
//   責務: [select_safe_move: 悪手評価から、最も安全な手を決定的に選ぶ],
//   処理: [1: 設定と評価の値域を検査する] [2: confidence >= min_confidence の評価を有効とする]
//         [3: badness < unsafe_threshold の有効な手があれば、その中で badness 最小の手を選ぶ]
//         [4: 無ければ有効な手の中で badness 最小（least-bad）の手を選ぶ] [5: 同点は入力順で先の手を選ぶ],
//   引数: [evaluation: 悪手評価の列] [config: 選択の設定],
//   戻り値: [move: 選んだ手。有効な評価が無ければ nullopt],
//   副作用: [なし],
//   エラー: [設定・評価の値が非有限または範囲外なら std::invalid_argument]
// }
[[nodiscard]] std::optional<Move> select_safe_move(const BadMoveEvaluation& evaluation,
                                                   const SafetySelectionConfig& config);

// {
//   責務: [RuleBasedMoveFeatures: 参照評価器が1つの合法手から観測した特徴を、合成前の値のまま保持する],
//   フィールド: [move: 評価対象の合法手] [material_loss: 相手の次の取りで失う自駒の最大価値]
//              [king_exposure: 自玉周辺の守備駒の減少数と、相手が利く升の増加数の和]
//              [hanging_increase: 相手から取られ得る自駒の価値総量の増加分（減った場合は 0）],
//   補足: [犠牲が正当かどうかは判定しない]
// }
struct RuleBasedMoveFeatures {
    Move move{};
    double material_loss = 0.0;
    double king_exposure = 0.0;
    double hanging_increase = 0.0;
};

// {
//   責務: [RuleBasedBadMoveEvaluator: 即時駒損・玉の露出・取られ得る駒の増加から badness を求める決定的な参照実装],
//   処理: [1: 3つの特徴を合法手ごとに観測する] [2: 駒の価値の特徴は full_loss_value、玉の露出は full_exposure_count で割る]
//         [3: 正規化した3値の最大を [0, 1] に丸めて badness とする] [4: confidence は 1、risk と collapse は未計算（nullopt）],
//   フィールド: [full_loss_value_: 駒の価値の特徴が 1 になる値（正の有限値）]
//              [full_exposure_count_: 玉の露出が 1 になる数（正の有限値）]
// }
class RuleBasedBadMoveEvaluator final : public BadMoveEvaluator {
  public:
    // {
    //   責務: [RuleBasedBadMoveEvaluator: 特徴を正規化する上限値を指定して作る],
    //   処理: [1: 2つの上限値が正の有限値か確かめる],
    //   引数: [full_loss_value: 駒の価値の特徴が 1 になる値（既定は飛車相当の 10）]
    //         [full_exposure_count: 玉の露出が 1 になる数（既定は玉の隣接升数の 8）],
    //   戻り値: [evaluator: 作った評価器],
    //   副作用: [なし],
    //   エラー: [std::invalid_argument: 値が正の有限値でない場合]
    // }
    explicit RuleBasedBadMoveEvaluator(double full_loss_value = 10.0, // 仮の値。Issue #198 で学習評価へ置き換える
                                       double full_exposure_count = 8.0); // 仮の値。Issue #198 で学習評価へ置き換える

    // {
    //   責務: [name: 評価器の表示名を返す],
    //   戻り値: [name: "rule_based_material_loss"],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string_view name() const noexcept override;

    // {
    //   責務: [evaluate: 各合法手の特徴を観測して悪手評価を求める],
    //   処理: [1: observe で特徴を得る] [2: 正規化した特徴の最大を badness とする] [3: 入力順に評価を並べる],
    //   引数: [position: 評価の基準となる局面（変更しない）] [legal_moves: 評価対象の合法手],
    //   戻り値: [evaluation: 合法手ごとの評価],
    //   副作用: [なし],
    //   エラー: [着手が盤外などで不正な場合は shogi 側の std::invalid_argument を送出する]
    // }
    [[nodiscard]] BadMoveEvaluation evaluate(const shogi::Position& position,
                                             std::span<const Move> legal_moves) const override;

    // {
    //   責務: [observe: 各合法手の特徴を合成せずに返す（評価の根拠の確認と教師データの材料に使う）],
    //   処理: [1: 着手前の特徴を1回求める] [2: 各合法手の着手後の局面を作り、着手前との差を求める] [3: 入力順に並べる],
    //   引数: [position: 評価の基準となる局面（変更しない）] [legal_moves: 評価対象の合法手],
    //   戻り値: [features: 合法手ごとの特徴。候補が空なら空],
    //   副作用: [なし],
    //   エラー: [着手が盤外などで不正な場合は shogi 側の std::invalid_argument を送出する]
    // }
    [[nodiscard]] std::vector<RuleBasedMoveFeatures> observe(const shogi::Position& position,
                                                             std::span<const Move> legal_moves) const;

  private:
    double full_loss_value_;
    double full_exposure_count_;
};

} // namespace kadoka::bad_move
