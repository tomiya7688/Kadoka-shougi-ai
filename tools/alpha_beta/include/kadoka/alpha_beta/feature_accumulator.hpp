#pragma once

/* {
  "責務": "[NNUE 型の軽量評価（特徴の添字、差分で更新できるアキュムレータ、整数の小さな2層ネットによる評価）を提供する]",
  "依存": "[alpha_beta_search.hpp（Evaluator の境界）] [kadoka_shogi_core（局面・手・駒の型）]"
} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace kadoka::alpha_beta {

/* {
  "責務": "[盤上の特徴の数（2つの視点 × 14種の駒（成駒と玉を含む） × 81マス）]",
  "補足": "[添字は board_feature_index で求める]"
} */
inline constexpr std::size_t kBoardFeatureCount = 2 * 14 * 81;

/* {
  "責務": "[持ち駒の特徴の数（2つの視点 × 基本の7種 × 1〜18枚の段階）]",
  "補足": "[「持ち駒が n 枚以上」を2値の特徴にする。添字は hand_feature_index で求める]"
} */
inline constexpr std::size_t kHandFeatureCount = 2 * 7 * 18;

/* {
  "責務": "[特徴の全数（盤上と持ち駒の合計）]",
  "補足": "[アキュムレータの重み表の行数]"
} */
inline constexpr std::size_t kFeatureCount = kBoardFeatureCount + kHandFeatureCount;

/* {
  "責務": "[隠れ層の活性化（clipped ReLU）の上限値]",
  "補足": "[0 未満は 0、この値を超えたらこの値に丸める]"
} */
inline constexpr int kActivationMax = 127;

/* {
  "責務": "[学習評価の出力の絶対値の上限（詰みの点より小さく保つ）]",
  "補足": "[出力は ±この値に丸める]"
} */
inline constexpr int kLearnedScoreLimit = 900000;

/* {
  "責務": "[FeatureWeights: 小さな2層ネットの重み（特徴→隠れ層→出力）を保持する]",
  "フィールド": "[hidden_: 隠れ層の幅] [transform_: 特徴ごとの重みの表（特徴数 × 隠れ層幅、行優先）] [transform_bias_: 隠れ層のバイアス] [output_: 出力層の重み（手番側の隠れ層 → 相手側の隠れ層の順）] [output_bias_: 出力のバイアス]",
  "補足": "[重みは外から渡す。既定値は持たない（学習は別の作業で行う）]"
} */
class FeatureWeights final {
  public:
    /* {
  "責務": "[コンストラクタ: 重みの大きさを検査して保持する]",
  "処理": "[1: 隠れ層の幅が 0 でないか確かめる] [2: 各表の大きさを確かめる] [3: 保持する]",
  "引数": "[hidden: 隠れ層の幅] [transform: 特徴×隠れ層の重み] [transform_bias: 隠れ層のバイアス] [output: 出力層の重み（2 × hidden）] [output_bias: 出力のバイアス]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[大きさが合わない、または hidden が 0 なら invalid_argument]"
} */
    FeatureWeights(std::size_t hidden, std::vector<std::int16_t> transform, std::vector<std::int16_t> transform_bias,
                   std::vector<std::int32_t> output, std::int32_t output_bias);

    /* {
  "責務": "[hidden: 隠れ層の幅を返す]",
  "引数": "[なし]",
  "戻り値": "[hidden: 隠れ層の幅]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] std::size_t hidden() const noexcept {
        return hidden_;
    }

    /* {
  "責務": "[transform: 特徴×隠れ層の重み表を返す]",
  "引数": "[なし]",
  "戻り値": "[transform: 行優先の重み表]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] const std::vector<std::int16_t>& transform() const noexcept {
        return transform_;
    }

    /* {
  "責務": "[transform_bias: 隠れ層のバイアスを返す]",
  "引数": "[なし]",
  "戻り値": "[transform_bias: 隠れ層のバイアス]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] const std::vector<std::int16_t>& transform_bias() const noexcept {
        return transform_bias_;
    }

    /* {
  "責務": "[output: 出力層の重みを返す]",
  "引数": "[なし]",
  "戻り値": "[output: 手番側の隠れ層の重みの後に相手側の隠れ層の重みを並べた列]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] const std::vector<std::int32_t>& output() const noexcept {
        return output_;
    }

    /* {
  "責務": "[output_bias: 出力のバイアスを返す]",
  "引数": "[なし]",
  "戻り値": "[output_bias: 出力のバイアス]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] std::int32_t output_bias() const noexcept {
        return output_bias_;
    }

  private:
    std::size_t hidden_;
    std::vector<std::int16_t> transform_;
    std::vector<std::int16_t> transform_bias_;
    std::vector<std::int32_t> output_;
    std::int32_t output_bias_;
};

/* {
  "責務": "[Accumulator: 1つの視点の隠れ層の和を保持し、特徴の追加と削除で差分更新する]",
  "フィールド": "[weights_: 重み（共有して保持する）] [values_: 隠れ層の和（バイアスを含む）]",
  "補足": "[全再計算（refresh）と差分（add/remove）は同じ結果になる必要がある]"
} */
class Accumulator final {
  public:
    /* {
  "責務": "[コンストラクタ: バイアスだけを入れた空のアキュムレータを作る]",
  "処理": "[1: 重みを保持する] [2: 隠れ層の和をバイアスで初期化する]",
  "引数": "[weights: 重み（null は不可）]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[weights が null なら invalid_argument]"
} */
    explicit Accumulator(std::shared_ptr<const FeatureWeights> weights);

    /* {
  "責務": "[refresh: 有効な特徴の列から隠れ層の和を作り直す]",
  "処理": "[1: バイアスに戻す] [2: 有効な特徴の行を足す]",
  "引数": "[active: 有効な特徴の添字の列（各添字は kFeatureCount 未満）]",
  "戻り値": "[]",
  "副作用": "[values_ を上書きする]",
  "エラー": "[添字が範囲外なら out_of_range]"
} */
    void refresh(const std::vector<std::size_t>& active);

    /* {
  "責務": "[add: 特徴が有効になった時に、その行を足す]",
  "引数": "[feature: 特徴の添字（kFeatureCount 未満）]",
  "戻り値": "[]",
  "副作用": "[values_ が変わる]",
  "エラー": "[添字が範囲外なら out_of_range]"
} */
    void add(std::size_t feature);

    /* {
  "責務": "[remove: 特徴が無効になった時に、その行を引く]",
  "引数": "[feature: 特徴の添字（kFeatureCount 未満。有効だった特徴である必要がある）]",
  "戻り値": "[]",
  "副作用": "[values_ が変わる]",
  "エラー": "[添字が範囲外なら out_of_range]"
} */
    void remove(std::size_t feature);

    /* {
  "責務": "[values: 隠れ層の和を返す]",
  "引数": "[なし]",
  "戻り値": "[values: 隠れ層の和（バイアスを含む）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
    [[nodiscard]] const std::vector<std::int32_t>& values() const noexcept {
        return values_;
    }

  private:
    std::shared_ptr<const FeatureWeights> weights_;
    std::vector<std::int32_t> values_;
};

/* {
  "責務": "[board_feature_index: 盤上の駒1つの特徴の添字を求める（視点ごとに、味方か相手かで分ける）]",
  "処理": "[1: 味方・相手の区別を求める] [2: 駒種（1〜14）とマス（1〜81）から添字を組む]",
  "引数": "[perspective: 視点の手番] [owner: 駒の所有者] [type: 駒種（成駒と玉を含む）] [square: マス]",
  "戻り値": "[index: 盤上の特徴の添字（kBoardFeatureCount 未満）]",
  "副作用": "[なし]",
  "エラー": "[駒種が空・範囲外、またはマスが範囲外なら invalid_argument]"
} */
std::size_t board_feature_index(shogi::Color perspective, shogi::Color owner, shogi::PieceType type,
                                shogi::Square square);

/* {
  "責務": "[hand_feature_index: 持ち駒の「n枚以上」の特徴の添字を求める]",
  "処理": "[1: 味方・相手の区別を求める] [2: 基本駒（歩〜飛）と枚数（1〜18）から添字を組む]",
  "引数": "[perspective: 視点の手番] [owner: 持ち駒の所有者] [type: 基本駒（歩〜飛）] [count: 枚数（1〜18）]",
  "戻り値": "[index: 持ち駒の特徴の添字（kBoardFeatureCount 以上 kFeatureCount 未満）]",
  "副作用": "[なし]",
  "エラー": "[玉・成駒・空の駒種、または枚数が 1〜18 の外なら invalid_argument]"
} */
std::size_t hand_feature_index(shogi::Color perspective, shogi::Color owner, shogi::PieceType type, int count);

/* {
  "責務": "[collect_active_features: 局面の有効な特徴を全部集める（全再計算の入力）]",
  "処理": "[1: 盤の81マスを見て駒の特徴を集める] [2: 両者の持ち駒の枚数ぶんの特徴を集める]",
  "引数": "[position: 局面（変更しない）] [perspective: 視点の手番] [out: 結果の置き場（先に空にする）]",
  "戻り値": "[]",
  "副作用": "[out を書き換える]",
  "エラー": "[持ち駒が18枚を超える場合は invalid_argument]"
} */
void collect_active_features(const shogi::Position& position, shogi::Color perspective, std::vector<std::size_t>& out);

/* {
  "責務": "[collect_move_delta: 着手で増えた特徴と減った特徴を、着手前の局面から求める]",
  "処理": "[1: 動かす駒（打つ駒）の出発の特徴を減らす] [2: 取った駒の盤上の特徴を減らし、持ち駒の特徴を増やす] [3: 到着の特徴（成りなら成駒）を増やす] [4: 打つ時は持ち駒の特徴を減らす]",
  "引数": "[before: 着手前の局面（変更しない）] [move: 合法手] [perspective: 視点の手番] [added: 増えた特徴の置き場] [removed: 減った特徴の置き場]（どちらも先に空にする）",
  "戻り値": "[]",
  "副作用": "[added と removed を書き換える]",
  "エラー": "[出発の駒が無い・成れない駒を成らせる・玉を取る等の不正な手は invalid_argument]"
} */
void collect_move_delta(const shogi::Position& before, const shogi::Move& move, shogi::Color perspective,
                        std::vector<std::size_t>& added, std::vector<std::size_t>& removed);

/* {
  "責務": "[score_from_accumulators: 2つの視点のアキュムレータから整数の評価値を計算する]",
  "処理": "[1: 隠れ層の値を 0〜kActivationMax に丸める] [2: 出力層の重み付き和にバイアスを足す] [3: ±kLearnedScoreLimit に丸める]",
  "引数": "[weights: 重み] [stm: 手番側のアキュムレータ] [opp: 相手側のアキュムレータ]",
  "戻り値": "[score: 手番側の視点の評価値]",
  "副作用": "[なし]",
  "エラー": "[アキュムレータの幅が重みと違う場合は invalid_argument]"
} */
int score_from_accumulators(const FeatureWeights& weights, const Accumulator& stm, const Accumulator& opp);

/* {
  "責務": "[LearnedFeatureEvaluator: 全再計算で局面を評価する学習評価関数（探索用の差分更新は別の作業で接続する）]",
  "フィールド": "[weights_: 重み（共有して保持する）]",
  "補足": "[重みは外から渡す。学習と探索への接続は未実装（依存: #211 の Trainer 契約、#210 の探索 Strategy への差分 API）]"
} */
class LearnedFeatureEvaluator final : public Evaluator {
  public:
    /* {
  "責務": "[コンストラクタ: 重みを保持する]",
  "引数": "[weights: 重み（null は不可）]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[weights が null なら invalid_argument]"
} */
    explicit LearnedFeatureEvaluator(std::shared_ptr<const FeatureWeights> weights);

    /* {
  "責務": "[evaluate: 局面の特徴を全再計算して手番側の視点の評価値を返す]",
  "引数": "[position: 評価する局面（変更しない）]",
  "戻り値": "[score: 手番側の視点の評価値（±kLearnedScoreLimit 以内）]",
  "副作用": "[なし]",
  "エラー": "[持ち駒が18枚を超える場合は invalid_argument]"
} */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    std::shared_ptr<const FeatureWeights> weights_;
};

} /* namespace kadoka::alpha_beta */
