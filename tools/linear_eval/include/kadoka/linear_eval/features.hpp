#pragma once
/* {
  "責務": ["将棋局面の疎特徴（駒価値・KP・KPP・KKP）の抽出、線形モデル、探索用の評価関数と Engine を提供する（Issue #439）"],
  "依存": ["kadoka_shogi_core", "kadoka_shogi_alpha_beta", "linear_eval.hpp"],
  "補足": ["特徴は先手視点で phi(s)=F(先手の視点)-F(後手の視点) と定義し、先後を入れ替えた局面では符号だけが反転する"]
} */

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/linear_eval/linear_eval.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kadoka::linear_eval {

/* {
  "責務": ["kFeatureVersion: 特徴の定義と索引の版。定義を変える時は上げる"]
} */
inline constexpr std::string_view kFeatureVersion = "kirikawa-features-1";

/* {
  "責務": ["FeatureGroups: 使う特徴群の指定（ablation の単位）"],
  "フィールド": ["material: 駒価値（枚数差）", "kp: 玉と駒", "kpp: 玉と二駒", "kkp: 二玉と一駒"]
} */
struct FeatureGroups {
    bool material = true;
    bool kp = true;
    bool kpp = false;
    bool kkp = false;
};

/* {
  "責務": ["KeyedFeatures: 索引に依存しない（特徴キー, 値）の一覧。キーの昇順で重複と0を含まない"]
} */
using KeyedFeatures = std::vector<std::pair<std::uint64_t, double>>;

/* {
  "責務": ["material_key: 駒価値特徴のキーを返す"],
  "引数": ["type: 駒種"],
  "戻り値": ["特徴キー"]
} */
std::uint64_t material_key(shogi::PieceType type) noexcept;

/* {
  "責務": ["for_each_feature: 局面の特徴を1件ずつ通知する（集約しない高速な経路）"],
  "処理": ["1: 先手の視点と後手の視点を順に作る 2: 視点ごとに指定群の特徴を符号つきで通知する"],
  "引数": ["position: 局面", "groups: 特徴群", "emit: (キー, +1 または -1) を受け取る関数"],
  "戻り値": ["なし"],
  "補足": ["玉が無い視点では玉に依存する特徴を通知しない"]
} */
void for_each_feature(const shogi::Position& position, const FeatureGroups& groups,
                      const std::function<void(std::uint64_t, double)>& emit);

/* {
  "責務": ["extract_features: 先手視点の phi(s) をキー順に集約して返す"],
  "引数": ["position: 局面", "groups: 特徴群"],
  "戻り値": ["集約した疎特徴"]
} */
KeyedFeatures extract_features(const shogi::Position& position, const FeatureGroups& groups);

/* {
  "責務": ["diff_features: 2局面の特徴差 after-before を返す（差分更新用）"],
  "引数": ["before: 更新前の特徴", "after: 更新後の特徴"],
  "戻り値": ["0を除いた差（キー順）"]
} */
KeyedFeatures diff_features(const KeyedFeatures& before, const KeyedFeatures& after);

/* {
  "責務": ["LinearModel: 特徴キーから索引への辞書と重みを持つ線形評価モデル"],
  "フィールド": ["groups_: 使う特徴群", "index_: キーから索引", "keys_: 索引順のキー", "weights_: 索引順の重み"],
  "エラー": ["非有限の重みは invalid_argument"],
  "補足": ["未登録の特徴の重みは0。衝突の無い辞書方式で、密な KPP 配列（約1.9億件）は確保しない"]
} */
class LinearModel {
  public:
    /* {
      "責務": ["コンストラクタ: 特徴群を指定して空のモデルを作る"],
      "引数": ["groups: 特徴群"],
      "戻り値": ["なし"]
    } */
    explicit LinearModel(FeatureGroups groups = {});

    /* {
      "責務": ["material_baseline: 手作りの駒価値（歩=100）を初期重みにしたモデルを返す"],
      "引数": ["groups: 特徴群（material は有効にする）"],
      "戻り値": ["モデル"]
    } */
    static LinearModel material_baseline(FeatureGroups groups = {});

    /* {
      "責務": ["index_of: キーの索引を返し、無ければ重み0で登録する"],
      "引数": ["key: 特徴キー"],
      "戻り値": ["索引"],
      "副作用": ["未登録なら辞書を拡張する"]
    } */
    std::uint32_t index_of(std::uint64_t key);

    /* {
      "責務": ["weight: キーの重みを返す（未登録は0）"],
      "引数": ["key: 特徴キー"],
      "戻り値": ["重み"]
    } */
    [[nodiscard]] double weight(std::uint64_t key) const noexcept;

    /* {
      "責務": ["set_weight: キーの重みを設定する"],
      "引数": ["key: 特徴キー", "value: 有限な重み"],
      "戻り値": ["なし"],
      "エラー": ["非有限なら invalid_argument"]
    } */
    void set_weight(std::uint64_t key, double value);

    /* {
      "責務": ["value_of: 集約済み特徴との内積を返す"],
      "引数": ["features: 特徴"],
      "戻り値": ["内積"]
    } */
    [[nodiscard]] double value_of(const KeyedFeatures& features) const noexcept;

    /* {
      "責務": ["evaluate: 手番側視点の評価値を返す"],
      "引数": ["position: 局面"],
      "戻り値": ["評価値（手番側に有利なら正）"]
    } */
    [[nodiscard]] double evaluate(const shogi::Position& position) const;

    /* {
      "責務": ["groups: 使う特徴群を返す"],
      "引数": ["なし"],
      "戻り値": ["特徴群"]
    } */
    [[nodiscard]] const FeatureGroups& groups() const noexcept {
        return groups_;
    }

    /* {
      "責務": ["keys: 索引順のキーを返す"],
      "引数": ["なし"],
      "戻り値": ["キーの一覧"]
    } */
    [[nodiscard]] const std::vector<std::uint64_t>& keys() const noexcept {
        return keys_;
    }

    /* {
      "責務": ["weights: 索引順の重みを返す"],
      "引数": ["なし"],
      "戻り値": ["重みの一覧"]
    } */
    [[nodiscard]] const std::vector<double>& weights() const noexcept {
        return weights_;
    }

    /* {
      "責務": ["assign_weights: 索引順の重みをまとめて置き換える"],
      "引数": ["weights: キー数と同じ個数の有限な重み"],
      "戻り値": ["なし"],
      "エラー": ["個数違いと非有限は invalid_argument"]
    } */
    void assign_weights(const std::vector<double>& weights);

    /* {
      "責務": ["quantize: 重みを step の整数倍へ丸めたモデルを返す（量子化の検証用）"],
      "引数": ["step: 正の有限な刻み"],
      "戻り値": ["量子化後のモデル"],
      "エラー": ["step が不正なら invalid_argument"]
    } */
    [[nodiscard]] LinearModel quantize(double step) const;

    /* {
      "責務": ["serialize: 版・特徴群・キー・重みをバイト列にする"],
      "引数": ["なし"],
      "戻り値": ["バイト列（リトルエンディアン）"]
    } */
    [[nodiscard]] std::vector<std::uint8_t> serialize() const;

    /* {
      "責務": ["deserialize: serialize の結果からモデルを復元する"],
      "引数": ["bytes: バイト列"],
      "戻り値": ["モデル"],
      "エラー": ["版違いや破損は runtime_error"]
    } */
    static LinearModel deserialize(const std::vector<std::uint8_t>& bytes);

  private:
    FeatureGroups groups_;
    std::unordered_map<std::uint64_t, std::uint32_t> index_;
    std::vector<std::uint64_t> keys_;
    std::vector<double> weights_;
};

/* {
  "責務": ["ModelEvaluator: LinearModel を共通の alpha_beta::Evaluator にする（対局中の重みは固定）"],
  "フィールド": ["model_: 参照するモデル（呼び出し側が生存を保証する）"]
} */
class ModelEvaluator final : public alpha_beta::Evaluator {
  public:
    /* {
      "責務": ["コンストラクタ: モデルを参照する"],
      "引数": ["model: 線形モデル"],
      "戻り値": ["なし"]
    } */
    explicit ModelEvaluator(const LinearModel& model) : model_(model) {}

    /* {
      "責務": ["evaluate: 整数へ丸め、詰み点と混ざらない範囲へ切り詰めて返す"],
      "引数": ["position: 局面"],
      "戻り値": ["手番側視点の評価値"]
    } */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override;

  private:
    const LinearModel& model_;
};

/* {
  "責務": ["KirikawaEngine: 固定した重みと反復深化αβで着手する shogi::Engine"],
  "フィールド": ["model_: 重みの写し", "max_depth_: 既定の最大深さ", "node_limit_: 既定のノード上限"],
  "補足": ["合法手が無ければ投了する。trace は info に深さと停止理由を書く"]
} */
class KirikawaEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /* {
      "責務": ["コンストラクタ: 重みと既定の探索予算を固定する"],
      "引数": ["model: 重み", "max_depth: 既定の深さ", "node_limit: 既定のノード上限"],
      "戻り値": ["なし"]
    } */
    KirikawaEngine(LinearModel model, int max_depth, std::int64_t node_limit);

    /* {
      "責務": ["name: エンジン名を返す"],
      "引数": ["なし"],
      "戻り値": ["名前"]
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": ["search: 予算内で着手を返す。予算切れでも合法手を返す"],
      "引数": ["position: 局面", "limits: 深さ・ノード・時間の上限"],
      "戻り値": ["着手と評価値"]
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    LinearModel model_;
    int max_depth_;
    std::int64_t node_limit_;
};

} /* namespace kadoka::linear_eval */
