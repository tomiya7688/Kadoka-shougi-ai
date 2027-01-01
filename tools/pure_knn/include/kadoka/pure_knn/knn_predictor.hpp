#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::pure_knn {

/*
{
  "責務": { "KnnConfig": "k近傍予測の設定（近傍数と重みの安定化項）を保持する" },
  "フィールド": {
    "k": "近傍の数。既定 16（Issue #480 実装仕様 v1）。索引の件数が k 未満なら全件を使う",
    "epsilon": "重み 1/(d+epsilon) の安定化項。既定 1e-6（暫定値、#480）。0 より大きい有限値であること"
  },
  "補足": ["完全一致（標準化後の距離が 0）の群が存在する場合は、近傍数に関係なくその群の平均を使う"]
}
*/
struct KnnConfig {
    std::size_t k{16};
    double epsilon{1e-6};
};

/*
{
  "責務": { "KnnSample": "索引に登録する 1 件の訓練データ（固定特徴、根視点の報酬、対局 ID）を保持する" },
  "フィールド": {
    "features": "固定特徴ベクトル。索引内の全件で次元が一致すること",
    "target": "根視点の報酬 [-1,1]。範囲外または非有限値は構築時に拒否する",
    "game_id": "訓練データの元になった対局 ID。予測時に同じ対局の件を除外して漏洩を防ぐ（#480）"
  }
}
*/
struct KnnSample {
    std::vector<double> features;
    double target{0.0};
    std::uint64_t game_id{0};
};

/*
{
  "責務": { "KnnPrediction": "1 回の予測結果と、その根拠（近傍の使用数、完全一致の有無、索引の有無）を保持する" },
  "フィールド": {
    "has_index": "索引に使える件が 1 件以上あれば true。false の時は value を使わず静的評価へ fallback する",
    "value": "根視点の予測報酬 [-1,1]。has_index が false の時は 0",
    "exact_match": "完全一致の群を使った場合は true",
    "neighbors_used": "予測に使った件数（完全一致群の件数、または k 近傍の件数）"
  }
}
*/
struct KnnPrediction {
    bool has_index{false};
    double value{0.0};
    bool exact_match{false};
    std::size_t neighbors_used{0};
};

/*
{
  "責務": { "KnnPredictor": "固定の索引（訓練データ）に対して、標準化・L2 距離・距離重み付き平均による k 近傍予測を行う。構築後は不変" },
  "処理": [
    "構築時に特徴ごとの平均と標準偏差を訓練データから求め、全件を標準化して保持する。標準偏差が 0 の特徴は 1 とする",
    "予測時は問い合わせを同じ平均・標準偏差で標準化し、対局 ID が一致する件を除外する",
    "除外後に件数が 0 なら has_index=false を返す（静的評価へ fallback）",
    "標準化後の距離が 0 の件があれば、その群の報酬の平均を返す",
    "そうでなければ距離（同点は索引の順番の小さい方）で並べ、上位 k 件を重み 1/(d+epsilon) で平均する"
  ],
  "副作用": { "なし": "構築後は索引を変更しない。予測は const で、呼び出し順に依存しない" },
  "エラー": {
    "std::invalid_argument": "k が 0、epsilon が 0 以下または非有限、特徴の次元が不一致または非有限、報酬が [-1,1] の外、問い合わせの次元が索引と不一致"
  },
  "補足": ["索引が空の場合は次元を持たず、どの問い合わせも has_index=false を返す", "閾値による未知局面の打ち切りは設けない。未知局面も常に近傍から予測する（閾値の値は仕様に無いため）"]
}
*/
class KnnPredictor {
  public:
    /*
    {
      "責務": { "KnnPredictor": "訓練データから索引を構築する" },
      "引数": {
        "samples": "訓練データの列。列の順番を索引番号とする（距離同点の決定に使う）",
        "config": "近傍数と安定化項の設定"
      },
      "副作用": { "なし": "引数は所有権として取り込み、外部へ変更を残さない" },
      "エラー": { "std::invalid_argument": "config または samples の検証に失敗した場合" }
    }
    */
    KnnPredictor(std::vector<KnnSample> samples, KnnConfig config);

    /*
    {
      "責務": { "predict": "問い合わせの特徴に対する根視点の予測報酬を返す" },
      "処理": [
        "問い合わせを索引の平均・標準偏差で標準化する",
        "excluded_game_id と一致する対局の件を候補から除く",
        "完全一致群があれば群平均、なければ距離重み付き k 近傍平均を返す"
      ],
      "引数": {
        "query": "問い合わせの固定特徴。索引の次元と一致すること",
        "excluded_game_id": "除外する対局 ID。省略時は除外しない（学習後の対局では省略する）"
      },
      "戻り値": { "KnnPrediction": "予測値と根拠。索引が無い、または除外後に空なら has_index=false" },
      "副作用": { "なし": "索引は変更しない" },
      "エラー": { "std::invalid_argument": "索引が空でない時に問い合わせの次元が一致しない場合" }
    }
    */
    [[nodiscard]] KnnPrediction predict(std::span<const double> query,
                                        std::optional<std::uint64_t> excluded_game_id = std::nullopt) const;

    /*
    {
      "責務": { "size": "索引の件数を返す" },
      "戻り値": { "count": "登録された訓練データの件数" },
      "副作用": { "なし": "索引は変更しない" }
    }
    */
    [[nodiscard]] std::size_t size() const;

    /*
    {
      "責務": { "dimension": "索引の特徴次元を返す" },
      "戻り値": { "dimension": "特徴の次元。索引が空の時は 0" },
      "副作用": { "なし": "索引は変更しない" }
    }
    */
    [[nodiscard]] std::size_t dimension() const;

  private:
    KnnConfig config_{};
    std::size_t dimension_{0};
    std::vector<double> mean_;
    std::vector<double> scale_;
    std::vector<KnnSample> samples_;
};

} /* namespace kadoka::pure_knn */
