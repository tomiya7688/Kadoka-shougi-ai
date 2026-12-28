#pragma once

/* {
  "責務": ["Core の局面から駒価値・KKP・KPP の疎特徴を作り、差分更新で評価値を保つ"],
  "依存": ["kadoka_shogi_core", "linear_eval.hpp"],
  "補足": ["特徴は先手から見た値で、後手から見た配置を180度回転して引くため、先後を入れ替えると符号が反転する。Issue #439"]
} */

#include "kadoka/linear_eval/linear_eval.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::linear_eval {

/* {
  "責務": ["FeatureSet: 使う特徴の段階（ablation の比較単位）を表す"],
  "フィールド": ["material: 駒価値のみ", "material_kkp: 駒価値と二玉一駒", "material_kkp_kpp: さらに玉と二駒"]
} */
enum class FeatureSet : std::uint8_t { material = 0, material_kkp = 1, material_kkp_kpp = 2 };

/* {
  "責務": ["FeatureSpec: 特徴の段階と、KKP・KPP を畳み込む表の大きさを保持する"],
  "フィールド": ["set: 特徴の段階", "hash_buckets: KKP・KPP の hash 表の大きさ（1以上）"],
  "補足": ["全組合せの密な表は約2億個で大きすぎるため hash で畳む。既定の 1<<18 は仮の値で比較後に見直す（Issue #439）"]
} */
struct FeatureSpec {
    FeatureSet set = FeatureSet::material;
    std::size_t hash_buckets = std::size_t{1} << 18;
};

/* {
  "責務": ["kMaterialFeatureCount: 駒価値の特徴数（盤上の駒種14と持ち駒7）"]
} */
inline constexpr std::size_t kMaterialFeatureCount = 21;

/* {
  "責務": ["feature_count: 指定した特徴の重みの個数を返す"],
  "引数": ["spec: 特徴の指定"],
  "戻り値": ["重みの個数"],
  "エラー": ["hash_buckets が0なら invalid_argument"]
} */
[[nodiscard]] std::size_t feature_count(const FeatureSpec& spec);

/* {
  "責務": ["feature_version: 特徴定義の版を表す文字列を返す（checkpoint と教師データの照合に使う）"],
  "引数": ["spec: 特徴の指定"],
  "戻り値": ["版の文字列"]
} */
[[nodiscard]] std::string feature_version(const FeatureSpec& spec);

/* {
  "責務": ["extract_features: 局面の疎特徴を先手視点で作る"],
  "処理": ["1: 先手視点と後手視点（回転）の駒の並びを作る 2: 各要素の寄与を足し合わせ、添字ごとにまとめる"],
  "引数": ["position: 局面", "spec: 特徴の指定"],
  "戻り値": ["添字が重複しない、添字順の疎特徴（値が0の要素は除く）"],
  "エラー": ["hash_buckets が0なら invalid_argument"]
} */
[[nodiscard]] SparseFeatures extract_features(const shogi::Position& position, const FeatureSpec& spec);

/* {
  "責務": ["IncrementalPositionScore: 局面の変化した駒だけを計算して先手視点の評価値を更新する"],
  "フィールド": ["evaluator_: 重み（呼び出し側が生存を保証する）", "spec_: 特徴の指定", "position_: 現在の局面",
                 "score_: 現在の評価値"],
  "副作用": ["update は内部状態を変更する"],
  "補足": ["玉が動いた視点は全計算し直す。重みを変えた後は作り直す"]
} */
class IncrementalPositionScore {
  public:
    /* {
      "責務": ["コンストラクタ: 開始局面の評価値を全計算する"],
      "引数": ["evaluator: 重み", "spec: 特徴の指定", "position: 開始局面"],
      "エラー": ["重みの個数が特徴数と違えば invalid_argument"]
    } */
    IncrementalPositionScore(const LinearEvaluator& evaluator, const FeatureSpec& spec,
                             const shogi::Position& position);

    /* {
      "責務": ["update: 次の局面へ差分で更新する"],
      "処理": ["1: 視点ごとに消えた駒と増えた駒を求める 2: その駒が関わる寄与だけを引いて足す"],
      "引数": ["next: 次の局面"],
      "戻り値": ["なし"],
      "副作用": ["score_ と position_ を変更する"]
    } */
    void update(const shogi::Position& next);

    /* {
      "責務": ["score: 先手視点の評価値を返す"],
      "戻り値": ["評価値"]
    } */
    [[nodiscard]] double score() const noexcept {
        return score_;
    }

  private:
    const LinearEvaluator* evaluator_;
    FeatureSpec spec_;
    shogi::Position position_;
    double score_ = 0.0;
};

} /* namespace kadoka::linear_eval */
