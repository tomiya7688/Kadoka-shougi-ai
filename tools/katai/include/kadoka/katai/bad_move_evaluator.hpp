#pragma once

// {
//   責務: [#15 の BadMoveEvaluator 共通インターフェースと、かたいやつ用の決定的な1手先評価器を提供する],
//   依存: [kadoka_shogi_core（局面・合法手）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <span>
#include <string>
#include <vector>

namespace kadoka::katai {

using shogi::Move;
using shogi::PieceType;
using shogi::Position;

// {
//   責務: [BadMoveScore: 合法手1つ分の悪手評価（badness / risk / collapse / confidence、いずれも [0,1]）を保持する],
//   フィールド: [badness: 悪さ（大きいほど悪い）] [risk: 危険な応手の割合] [collapse: 崩壊の度合い]
//              [confidence: この評価の信頼度]
// }
struct BadMoveScore {
    double badness = 0.0;
    double risk = 0.0;
    double collapse = 0.0;
    double confidence = 0.0;
};

// {
//   責務: [BadMoveEvaluator: 合法手ごとに BadMoveScore を1件ずつ返す共通インターフェース（#15）],
//   処理: [1: 局面と合法手の列を受け取る] [2: 手ごとに評価を1件返す] [3: 返す値は呼び出し側で検証する]
// }
class BadMoveEvaluator {
  public:
    // {
    //   責務: [~BadMoveEvaluator: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~BadMoveEvaluator() = default;

    // {
    //   責務: [name: 評価器の表示名を返す（設定の記録に使う）],
    //   戻り値: [name: 表示名]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [evaluate: 合法手ごとの悪手評価を返す],
    //   処理: [1: 手ごとに評価を求める] [2: 入力と同じ順序で結果を返す],
    //   引数: [position: 手番側の局面] [moves: 評価する合法手の列],
    //   戻り値: [scores: moves と同じ長さ・同じ順序の評価列],
    //   副作用: [なし]
    // }
    [[nodiscard]] virtual std::vector<BadMoveScore> evaluate(const Position& position,
                                                             std::span<const Move> moves) const = 0;
};

// {
//   責務: [is_valid_score: 評価値が4成分ともに有限で [0,1] の範囲かを判定する],
//   処理: [1: 4成分それぞれが有限かを確かめる] [2: 0以上1以下かを確かめる],
//   引数: [score: 判定する評価],
//   戻り値: [valid: すべて満たせば true],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool is_valid_score(const BadMoveScore& score);

// {
//   責務: [piece_value: 駒種ごとの素材価値（歩=1）を返す],
//   処理: [1: 駒種を価値表で引く] [2: 成り駒は成る前の駒と同じ価値にする],
//   引数: [type: 駒種],
//   戻り値: [value: 素材価値。玉と空は 0],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double piece_value(PieceType type);

// {
//   責務: [material_balance: 指定した手番側の素材（盤上と持ち駒）から相手の素材を引いた値を返す],
//   処理: [1: 盤上の駒を手番側と相手側に分けて価値を合計する] [2: 持ち駒を同様に合計する] [3: 差を返す],
//   引数: [position: 局面] [color: 基準とする側],
//   戻り値: [balance: 基準側の素材差（大きいほど有利）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double material_balance(const Position& position, shogi::Color color);

// {
//   責務: [ShallowBadMoveEvaluator: 指した後の相手の1手応手だけを見て悪さを数える決定的な評価器（かたいやつの暫定（#200）評価）],
//   処理: [1: 合法手ごとに局面を進める] [2: 相手の合法応手を列挙する] [3: 自分の駒を取る応手の価値の最大を badness にする]
//         [4: 取る応手の割合を risk にする] [5: 取られた升の数を collapse にする] [6: 信頼度は暫定（#200）値を返す],
//   フィールド: [なし（状態を持たない）],
//   補足: [閾値と係数は仮値。#200 で実測後に定義する]
// }
class ShallowBadMoveEvaluator final : public BadMoveEvaluator {
  public:
    // {
    //   責務: [name: 評価器の表示名を返す],
    //   戻り値: [name: "shallow_bad_move"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [evaluate: 合法手ごとに1手先の悪さを評価する],
    //   処理: [1: 手ごとに after_move して応手を列挙する] [2: 取られる駒の価値と割合を数える] [3: 4成分を [0,1] に収める],
    //   引数: [position: 手番側の局面] [moves: 評価する合法手],
    //   戻り値: [scores: moves と同順の評価列],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::vector<BadMoveScore> evaluate(const Position& position,
                                                     std::span<const Move> moves) const override;
};

} // namespace kadoka::katai
