#pragma once

/*
{
  "責務": "RandomAvoidの評価軸variant（Material・KingSafety・Tactical・Mobility・Balanced）を悪手評価器として提供する",
  "依存": ["kadoka_shogi_bad_move_evaluator", "kadoka_shogi_core（合法手・王手判定）"]
}
*/

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace kadoka::random_avoid {

/* 特徴量と評価式の版。式や定数を変えたら上げる（provenance に残す） */
inline constexpr std::string_view kFeatureSetVersion = "random_avoid_features_v1";

/*
{
  "責務": "1手を指した結果の、評価軸ごとの特徴量（すべて [0, 1]）を保持する",
  "フィールド": {
    "material": "相手の1回の取りで失う駒の最大価値の割合",
    "king": "相手の1手詰めがあれば1、王手があれば0.5、無ければ0",
    "tactical": "取り返しまで読んだ駒の損得（自分の取りを差し引く）の割合",
    "mobility": "指す前より自分の擬似合法手が減った割合",
    "capture": "この手で取った駒の価値の割合",
    "check": "王手なら1、そうでなければ0",
    "replies": "相手の合法手数を100で割った値（上限1）"
  }
}
*/
struct MoveFeatures {
    double material = 0.0;
    double king = 0.0;
    double tactical = 0.0;
    double mobility = 0.0;
    double capture = 0.0;
    double check = 0.0;
    double replies = 0.0;
};

/*
{
  "責務": "評価軸の重み（material・king・tactical・mobility の順。非負で合計が正）",
  "フィールド": {
    "material": "駒損の重み",
    "king": "玉の危険の重み",
    "tactical": "短期戦術損の重み",
    "mobility": "活動性低下の重み"
  }
}
*/
struct VariantWeights {
    double material = 0.0;
    double king = 0.0;
    double tactical = 0.0;
    double mobility = 0.0;
};

/*
{
  "責務": "基準variantの種類を表す",
  "フィールド": {
    "material": "駒損だけ",
    "king_safety": "玉の危険だけ",
    "tactical": "短期戦術損だけ",
    "mobility": "活動性低下だけ",
    "balanced": "4軸の固定重み混合"
  }
}
*/
enum class EvaluatorVariant { material, king_safety, tactical, mobility, balanced };

/*
{
  "責務": "variant_name: variantの表示名を返す",
  "引数": { "variant": "variant" },
  "戻り値": { "name": "material・king_safety・tactical・mobility・balanced" }
}
*/
[[nodiscard]] std::string_view variant_name(EvaluatorVariant variant) noexcept;

/*
{
  "責務": "parse_variant: 表示名からvariantを返す",
  "引数": { "name": "表示名" },
  "戻り値": { "variant": "variant" },
  "エラー": { "std::invalid_argument": "未知の名前" }
}
*/
[[nodiscard]] EvaluatorVariant parse_variant(std::string_view name);

/*
{
  "責務": "variant_weights: 基準variantの重みを返す",
  "引数": { "variant": "variant" },
  "戻り値": { "weights": "balanced は 0.35・0.35・0.2・0.1（仮の値 #207）、他は1軸だけ1" }
}
*/
[[nodiscard]] VariantWeights variant_weights(EvaluatorVariant variant) noexcept;

/*
{
  "責務": "compute_features: 1手の特徴量を求める",
  "引数": { "position": "指す前の局面", "move": "合法手" },
  "戻り値": { "features": "特徴量" },
  "エラー": { "std::invalid_argument": "着手が不正な場合" }
}
*/
[[nodiscard]] MoveFeatures compute_features(const shogi::Position& position, const shogi::Move& move);

/*
{
  "責務": "combined_badness: 特徴量を重みで混合して悪さを求める",
  "処理": ["重み付き平均を取る", "king の重みが正で詰まされる手は1にする（平均で薄まらないようにする）"],
  "引数": { "features": "特徴量", "weights": "重み" },
  "戻り値": { "badness": "[0, 1]" }
}
*/
[[nodiscard]] double combined_badness(const MoveFeatures& features, const VariantWeights& weights) noexcept;

/*
{
  "責務": "weights_text: 重みを復元可能な文字列にする",
  "引数": { "weights": "重み" },
  "戻り値": { "text": "material,king,tactical,mobility のカンマ区切り" }
}
*/
[[nodiscard]] std::string weights_text(const VariantWeights& weights);

/*
{
  "責務": "重み付きの特徴量から悪さを返す評価器。任意の重み（RandomAvoid-Mix）も扱える",
  "フィールド": { "name_": "評価器名", "weights_": "重み" }
}
*/
class WeightedVariantEvaluator final : public bad_move::BadMoveEvaluator {
  public:
    /*
    {
      "責務": "WeightedVariantEvaluator: 名前と重みから作る",
      "引数": { "name": "評価器名", "weights": "非負で合計が正の有限値" },
      "エラー": { "std::invalid_argument": "重みが不正な場合" }
    }
    */
    WeightedVariantEvaluator(std::string name, VariantWeights weights);

    /*
    { "責務": "name: 評価器名を返す", "戻り値": { "name": "評価器名" } }
    */
    [[nodiscard]] std::string_view name() const noexcept override;

    /*
    {
      "責務": "evaluate: 合法手ごとの悪さを返す（confidence は1）",
      "引数": { "position": "局面", "legal_moves": "合法手" },
      "戻り値": { "evaluation": "入力順の評価" }
    }
    */
    [[nodiscard]] bad_move::BadMoveEvaluation evaluate(const shogi::Position& position,
                                                       std::span<const shogi::Move> legal_moves) const override;

  private:
    std::string name_;
    VariantWeights weights_;
};

/*
{
  "責務": "make_variant_evaluator: 基準variantの評価器を作る",
  "引数": { "variant": "variant" },
  "戻り値": { "evaluator": "評価器" }
}
*/
[[nodiscard]] std::unique_ptr<bad_move::BadMoveEvaluator> make_variant_evaluator(EvaluatorVariant variant);

} /* namespace kadoka::random_avoid */
