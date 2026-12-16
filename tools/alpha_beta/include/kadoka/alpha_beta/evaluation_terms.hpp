#pragma once

// {
//   責務: [選択式の評価項目（6項目）と、項目を重み付きで足し合わせる WeightedEvaluator、文字列 spec からの組み立てを提供する],
//   依存: [alpha_beta_search.hpp（Evaluator の境界）] [kadoka_shogi_core（合法手生成・利き判定）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::alpha_beta {

// USI の EvalTerms の既定値。従来の KingSafetyEvaluator（駒の価値＋玉安全点）と同じ値を返す。
inline constexpr std::string_view kDefaultEvalSpec = "material=1,king_safety=1";

// {
//   責務: [MaterialTerm: 駒の価値の差（MaterialEvaluator の計算を再利用）],
//   補足: [項目ID: material]
// }
class MaterialTerm final : public Evaluator {
  public:
    // {
    //   責務: [evaluate: 手番側の視点の駒の価値の差を返す],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の駒の価値の差],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;
};

// {
//   責務: [KingSafetyTerm: 玉の隣接8マスの味方の駒1枚につき +30 の玉安全点の差],
//   補足: [項目ID: king_safety。駒の価値は含まない（material と組み合わせる）]
// }
class KingSafetyTerm final : public Evaluator {
  public:
    // {
    //   責務: [evaluate: 手番側の玉安全点から相手側の玉安全点を引いた値を返す],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の玉安全点の差],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;
};

// {
//   責務: [MobilityTerm: 手番側の合法手数と相手側の合法手数の差],
//   補足: [項目ID: mobility。相手側の手数は手番を入れ替えた局面で数える。1手あたり1点。手番側が王手されている時だけ、相手側は玉を取る手を除いた疑似合法手の数で近似する]
// }
class MobilityTerm final : public Evaluator {
  public:
    // {
    //   責務: [evaluate: 手番側の合法手数から、手番を入れ替えた局面の合法手数を引いた値を返す],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の合法手数の差],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;
};

// {
//   責務: [PieceSquareTerm: 駒種と位置ごとの固定の表の値の差],
//   補足: [項目ID: piece_square。表は先手視点で、後手は盤を180度反転して引く。表の根拠は設計書を参照]
// }
class PieceSquareTerm final : public Evaluator {
  public:
    // {
    //   責務: [evaluate: 手番側の盤上の駒の表の値の合計から相手側の合計を引く],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の位置点の差],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;
};

// {
//   責務: [PawnAdvanceTerm: 歩の段数に応じたボーナスの差（敵陣に近いほど高い。1段につき5点）],
//   補足: [項目ID: pawn_advance。先手の初期段（7段）を0、後手の初期段（3段）を0とする。成った歩は数えない]
// }
class PawnAdvanceTerm final : public Evaluator {
  public:
    // {
    //   責務: [evaluate: 手番側の歩のボーナスの合計から相手側の合計を引く],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の歩の前進点の差],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;
};

// {
//   責務: [HangingPieceTerm: 取られても取り返せない駒（攻撃されていて味方の利きが無い駒）の価値の差],
//   補足: [項目ID: hanging_piece。既存の is_square_attacked を使う。玉は数えない。持ち駒は対象外]
// }
class HangingPieceTerm final : public Evaluator {
  public:
    // {
    //   責務: [evaluate: 相手側の浮き駒の価値の合計から手番側の浮き駒の価値の合計を引く],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の浮き駒の価値の差（相手の浮き駒が多いほど大きい）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;
};

// {
//   責務: [WeightedEvaluator: 項目と整数の重みの組を持ち、重み付き和を評価値として返す],
//   フィールド: [terms_: 項目と重みの組の列（追加順に評価する）]
// }
class WeightedEvaluator final : public Evaluator {
  public:
    // {
    //   責務: [add: 項目と重みの組を末尾に追加する],
    //   引数: [term: 追加する項目（所有権を受け取る。nullptr は不可）] [weight: 整数の重み],
    //   戻り値: [],
    //   副作用: [terms_ が増える],
    //   エラー: [term が nullptr なら invalid_argument]
    // }
    void add(std::unique_ptr<Evaluator> term, int weight);

    // {
    //   責務: [evaluate: 各項目の値に重みを掛けて足した値を返す],
    //   引数: [position: 評価する局面（変更しない）],
    //   戻り値: [score: 手番側の視点の重み付き和（項目が無ければ0）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    std::vector<std::pair<std::unique_ptr<Evaluator>, int>> terms_;
};

// {
//   責務: [make_evaluator_from_spec: "material=1,king_safety=2" の形の文字列から WeightedEvaluator を作る],
//   処理: [1: カンマで区切る] [2: 各要素を 名前=整数の重み に分ける] [3: 名前から項目を作る] [4: 空・未知の名前・重みが整数でない・重複はエラー],
//   引数: [spec: 項目ID=重み をカンマで並べた文字列（空白は許さない）],
//   戻り値: [evaluator: 作った評価関数],
//   副作用: [なし],
//   エラー: [不正な spec は理由つきの invalid_argument。重みは絶対値 100000 以下の整数（負の値も可、0 も可）]
// }
[[nodiscard]] std::unique_ptr<WeightedEvaluator> make_evaluator_from_spec(std::string_view spec);

} // namespace kadoka::alpha_beta
