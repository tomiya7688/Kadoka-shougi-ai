#pragma once

/*
{
  "責務": "酒酔いアメーバの個体数（盤上の自駒・持ち駒・相手の駒）を数え、個体数を主目的とする評価関数と捕獲候補の分析を提供する",
  "依存": ["kadoka_shogi_core（合法手・局面遷移）", "kadoka_shogi_alpha_beta（Evaluator の境界と MaterialEvaluator）"]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::amoeba {

/*
{
  "責務": { "PopulationCount": "1局面における自軍・相手の個体数を board と hand に分けて保持する" },
  "フィールド": {
    "own_board": "自軍の盤上の駒数（玉は含めない）",
    "own_hand": "自軍の持ち駒の総数",
    "own_total": "own_board と own_hand の和（盤上と持ち駒の二重計上はしない）",
    "enemy_board": "相手の盤上の駒数（玉は含めない）",
    "enemy_hand": "相手の持ち駒の総数",
    "enemy_total": "enemy_board と enemy_hand の和",
    "delta": "own_total から enemy_total を引いた個体数の差"
  },
  "補足": ["玉は捕獲できない個体のため数えない", "成駒は1個体として数える"]
}
*/
struct PopulationCount {
    int own_board = 0;
    int own_hand = 0;
    int own_total = 0;
    int enemy_board = 0;
    int enemy_hand = 0;
    int enemy_total = 0;
    int delta = 0;
};

/*
{
  "責務": { "count_population": "指定した色を自軍として1局面の個体数を数える" },
  "処理": [
    "盤上の駒を走査し、玉以外を自軍と相手軍に分けて数える",
    "持ち駒の配列の総和を自軍と相手軍それぞれに足す",
    "盤上と持ち駒の和を total とし、差 delta を求める"
  ],
  "引数": {
    "position": "数える局面（変更しない）",
    "own": "自軍とみなす色"
  },
  "戻り値": { "count": "個体数の内訳" },
  "副作用": { "局面": "変更しない" },
  "補足": ["打った駒は持ち駒から盤上へ移るだけなので、total は変わらない"]
}
*/
[[nodiscard]] PopulationCount count_population(const shogi::Position& position, shogi::Color own);

/*
{
  "責務": { "PopulationWeights": "個体数評価の重みを保持する" },
  "フィールド": {
    "population": "自軍と相手軍の個体数の差1つあたりの重み（個体数を主目的とするため大きい）。暫定値 #325",
    "material_percent": "駒の価値（MaterialEvaluator）の寄与を百分率で表す。0 で個体数のみ、既定は小さな補正。暫定値 #325"
  },
  "補足": ["population は正、material_percent は 0 から 100 の範囲でなければならない"]
}
*/
struct PopulationWeights {
    int population = 1000;     // 暫定値 #325
    int material_percent = 10; // 暫定値 #325
};

/*
{
  "責務": { "PopulationEvaluator": "手番側の個体数の差を主目的とし、駒価値を小さく加えて局面を評価する" },
  "処理": [
    "手番側を自軍として個体数の差 delta を求める",
    "delta に population 重みを掛ける",
    "MaterialEvaluator の値に material_percent / 100 を掛けて加える"
  ],
  "フィールド": {
    "weights_": "重み（構築時に固定）",
    "material_": "駒価値の評価関数（対照群と同じ値）"
  },
  "補足": [
    "評価値は手番側の視点。詰みの値（kMateScore）より十分小さい範囲に収まる",
    "終局の勝敗は評価関数に入れず、探索側の Core 判定に任せる"
  ]
}
*/
class PopulationEvaluator final : public alpha_beta::Evaluator {
  public:
    /*
    {
      "責務": { "PopulationEvaluator": "重みを検査して評価関数を作る" },
      "引数": { "weights": "個体数評価の重み" },
      "戻り値": { "evaluator": "作った評価関数" },
      "エラー": { "std::invalid_argument": "population が負、または material_percent が 0 から 100 の範囲外" }
    }
    */
    explicit PopulationEvaluator(PopulationWeights weights = {});

    /*
    {
      "責務": { "evaluate": "手番側の視点の個体数評価値を返す" },
      "引数": { "position": "評価する局面（変更しない）" },
      "戻り値": { "score": "手番側の個体数の差に重みを掛けた値に、駒価値の小さな補正を加えた値" },
      "副作用": { "局面": "変更しない" },
      "エラー": { "なし": "例外を投げない" }
    }
    */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

    /*
    {
      "責務": { "weights": "保持している重みを返す" },
      "戻り値": { "weights": "構築時の重み" }
    }
    */
    [[nodiscard]] const PopulationWeights& weights() const noexcept;

  private:
    PopulationWeights weights_;
    alpha_beta::MaterialEvaluator material_;
};

/*
{
  "責務": { "CaptureInfo": "合法な捕獲手1つと、その捕獲後に相手が取り返せるかを保持する" },
  "フィールド": {
    "move": "捕獲する指し手",
    "captured": "取られる駒の種類",
    "recapturable": "捕獲後の相手の合法手に同じ升への指し手があれば true"
  }
}
*/
struct CaptureInfo {
    shogi::Move move{};
    shogi::PieceType captured = shogi::PieceType::None;
    bool recapturable = false;
};

/*
{
  "責務": { "analyze_captures": "手番側の合法な捕獲手を列挙し、取り返しの有無を調べる" },
  "処理": [
    "合法手を生成し、移動先に相手の駒がある手を捕獲とみなす",
    "捕獲後の局面で相手の合法手に同じ升への手があるかを調べる"
  ],
  "引数": { "position": "分析する局面（変更しない）" },
  "戻り値": { "captures": "捕獲手の一覧。捕獲が無ければ空" },
  "副作用": { "局面": "変更しない" },
  "補足": ["取り返しの判定は1手先のみ。深い連鎖は探索の延長で扱う"]
}
*/
[[nodiscard]] std::vector<CaptureInfo> analyze_captures(const shogi::Position& position);

} // namespace kadoka::amoeba
