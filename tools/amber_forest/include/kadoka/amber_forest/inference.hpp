#pragma once

#include "kadoka/amber_forest/amber_forest.hpp"
#include "kadoka/amber_forest/features.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::amber_forest {

/*
{
  "責務": { "QuantizedForest": "1 本の加算モデルを整数の比較と加算で予測する連続配列へ変換する（#559）" },
  "処理": [
    "節を行きがけ順に並べ、左の子を直後に置いて右の子の添字だけを持つ",
    "閾値は切り捨てた整数にする。整数特徴では分岐の向きが元と同じになる",
    "葉は η を掛けた値を 2^-20 刻みの固定小数にする。誤差は木 1 本あたり 2^-21 以下"
  ],
  "フィールド": { "nodes_": "全木の節", "roots_": "木ごとの根の添字", "base_": "初期値", "feature_count_": "特徴の次元" }
}
*/
class QuantizedForest final {
  public:
    /*
    {
      "責務": { "QuantizedForest": "学習済みモデルを量子化する" },
      "引数": { "model": "元のモデル" },
      "エラー": { "std::invalid_argument": "次元が 65535 以上、葉の寄与の絶対値が 2000 以上、または節の総数が 2^22 を超える" }
    }
    */
    explicit QuantizedForest(const gradient_boosting::GradientBoostingModel& model);

    /*
    {
      "責務": { "predict": "整数特徴の加算予測を返す" },
      "引数": { "x": "整数特徴。次元はモデルと一致すること" },
      "戻り値": { "value": "予測値" },
      "エラー": { "std::invalid_argument": "次元の不一致" }
    }
    */
    [[nodiscard]] double predict(const FeatureVector& x) const;

    // {"責務": {"byte_size": "節と根の配列が使うバイト数を返す"}, "戻り値": {"bytes": "バイト数"}}
    [[nodiscard]] std::size_t byte_size() const;

  private:
    // {"責務": {"Node": "量子化した節"}, "フィールド": {"value": "分岐は閾値、葉は固定小数の寄与", "feature": "特徴番号。葉は kLeaf", "right": "右の子の添字"}}
    struct Node {
        std::int32_t value;
        std::uint16_t feature;
        std::uint32_t right;
    };

    /*
    {
      "責務": { "append": "部分木を行きがけ順で nodes_ へ追加する" },
      "引数": { "tree": "元の木", "index": "追加する節の添字", "learning_rate": "η" },
      "エラー": { "std::invalid_argument": "寄与の範囲外、または節の総数の超過" }
    }
    */
    void append(const gradient_boosting::RegressionTree& tree, std::size_t index, double learning_rate);

    std::vector<Node> nodes_;
    std::vector<std::uint32_t> roots_;
    double base_;
    std::size_t feature_count_;
};

/*
{
  "責務": { "apply_temperature": "WDL の確率を温度で校正する（#559）" },
  "処理": ["各確率を 1e-6 以上にし、1/T 乗して和が 1 になるように割る。T が 1 なら入力をそのまま返す"],
  "引数": { "wdl": "校正前の確率", "temperature": "温度 T。正の有限値" },
  "戻り値": { "output": "校正後の確率" },
  "エラー": { "std::invalid_argument": "T が正の有限値でない" }
}
*/
[[nodiscard]] WdlOutput apply_temperature(const WdlOutput& wdl, double temperature);

/*
{
  "責務": { "wdl_log_loss": "温度を適用した WDL の平均負対数尤度を返す" },
  "引数": { "predictions": "校正前の確率の列", "outcomes": "結果（0 勝ち、1 引き分け、2 負け）", "temperature": "温度" },
  "戻り値": { "loss": "平均負対数尤度" },
  "エラー": { "std::invalid_argument": "空、件数の不一致、結果が範囲外、または温度が不正" }
}
*/
[[nodiscard]] double wdl_log_loss(const std::vector<WdlOutput>& predictions, const std::vector<int>& outcomes,
                                  double temperature);

/*
{
  "責務": { "fit_temperature": "校正用データで負対数尤度が最小の温度を選ぶ（#559）" },
  "処理": ["T = 2^(k/8)（k は -24 から 24）を調べる。同じ値なら T=1 に近い方を残す"],
  "引数": { "predictions": "学習に使っていない局面の予測", "outcomes": "結果" },
  "戻り値": { "temperature": "選んだ温度" },
  "エラー": { "std::invalid_argument": "wdl_log_loss と同じ" }
}
*/
[[nodiscard]] double fit_temperature(const std::vector<WdlOutput>& predictions, const std::vector<int>& outcomes);

} // namespace kadoka::amber_forest
