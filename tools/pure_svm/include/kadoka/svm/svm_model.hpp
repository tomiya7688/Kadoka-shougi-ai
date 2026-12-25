#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::svm {

/*
{
  "責務": { "kBoardFeatureDimension": "固定盤面特徴 pure_svm_board_v1 の次元数を表す" },
  "処理": ["盤面 81 マスの符号付き駒種 81 個と、手番側・相手側の持ち駒 7 種ずつ計 14 個を合わせる"],
  "補足": ["特徴の並びと符号の規則は svm_features.hpp の抽出関数に従う（#479）"]
}
*/
inline constexpr std::size_t kBoardFeatureDimension = 95;

/*
{
  "責務": { "KernelKind": "SVR の核関数の種類を表す" },
  "フィールド": {
    "Linear": "線形核。重み w と bias で推論する",
    "Rbf": "RBF 核。support vector と双対係数と bias で推論する"
  }
}
*/
enum class KernelKind : std::uint8_t {
    Linear,
    Rbf,
};

/*
{
  "責務": { "SvmPreset": "SVR の学習設定を保持する。値はすべて暫定 preset である（#479）" },
  "フィールド": {
    "kernel": "核関数の種類。既定は線形（暫定 preset、#479）",
    "c": "箱制約の上限 C。既定は 1（Issue 本文の初期値、#479）",
    "epsilon": "不感帯の幅。既定は 0.1（Issue 本文の初期値、#479）",
    "gamma": "RBF の幅。既定は 1 / 次元数（暫定 preset、#479）",
    "seed": "座標降下の処理順を決める乱数の種。同じ値なら同じ学習結果になる（暫定 preset、#479）",
    "max_sweeps": "全サンプルを回す最大回数。到達しても止める（暫定 preset、#479）",
    "tolerance": "1 回の全走査での最大の双対係数の変化。これを下回ったら収束とみなす（暫定 preset、#479）",
    "max_train_rows": "学習に入れる最大行数。超える入力はエラーにする（暫定 preset、#479）",
    "max_support_vectors": "RBF の support vector 数の上限。推論コストの上限として使う（暫定 preset、#479）"
  },
  "補足": ["暫定 preset の値は設定と一緒に記録する。線形と RBF は別 preset として扱う（#479）"]
}
*/
struct SvmPreset {
    KernelKind kernel{KernelKind::Linear};
    double c{1.0};
    double epsilon{0.1};
    double gamma{1.0 / static_cast<double>(kBoardFeatureDimension)};
    std::uint64_t seed{1};
    std::uint32_t max_sweeps{200};
    double tolerance{1e-6};
    std::size_t max_train_rows{2000};
    std::size_t max_support_vectors{2000};
};

/*
{
  "責務": { "FeatureStandardizer": "特徴ごとの平均と尺度を学習データだけから求め、入力を標準化する" },
  "処理": [
    "fit は学習行だけから列ごとの平均と母標準偏差を求める",
    "標準偏差が 0 に近い列（定数列）は尺度を 1 とし、標準化後は 0 になるようにする",
    "transform は保存した平均と尺度で入力を写す。検証・対局データの統計は使わない"
  ],
  "フィールド": {
    "mean_": "列ごとの平均",
    "scale_": "列ごとの尺度。定数列では 1"
  },
  "補足": ["検証データや対局データで fit し直さない（train だけで fit する規則、#479）"]
}
*/
class FeatureStandardizer {
  public:
    /*
    {
      "責務": { "fit": "学習行から列ごとの平均と尺度を求める" },
      "引数": { "rows": "学習行。各行の次元は同じで、空でないこと" },
      "副作用": { "状態": "mean_ と scale_ を置き換える" },
      "エラー": { "std::invalid_argument": "行が空、次元が揃わない、または値が有限でないとき" }
    }
    */
    void fit(const std::vector<std::vector<double>>& rows);

    /*
    {
      "責務": { "transform": "保存した平均と尺度で入力を標準化する" },
      "引数": { "raw": "標準化前の特徴量" },
      "戻り値": { "standardized": "標準化後の特徴量" },
      "エラー": { "std::invalid_argument": "次元が fit の次元と一致しないとき" }
    }
    */
    [[nodiscard]] std::vector<double> transform(const std::vector<double>& raw) const;

    /*
    {
      "責務": { "dimension": "fit 済みの特徴次元を返す" },
      "戻り値": { "dimension": "列数。未 fit なら 0" }
    }
    */
    [[nodiscard]] std::size_t dimension() const noexcept;

    /*
    {
      "責務": { "mean": "列ごとの平均を返す" },
      "戻り値": { "mean": "平均のベクトル" }
    }
    */
    [[nodiscard]] const std::vector<double>& mean() const noexcept;

    /*
    {
      "責務": { "scale": "列ごとの尺度を返す" },
      "戻り値": { "scale": "尺度のベクトル。定数列では 1" }
    }
    */
    [[nodiscard]] const std::vector<double>& scale() const noexcept;

  private:
    std::vector<double> mean_;
    std::vector<double> scale_;
};

/*
{
  "責務": { "SvmModel": "学習済みの SVR を保持し、標準化した特徴から評価値を推論する" },
  "処理": [
    "線形核は bias + w・z で評価値を返す",
    "RBF 核は bias + Σ 係数 × exp(-γ |z - sv|^2) で評価値を返す。z は標準化後の特徴"
  ],
  "フィールド": {
    "kernel": "核関数の種類",
    "standardizer": "学習データで fit した標準化器",
    "bias": "目的値の平均。学習時に差し引いた分を戻す",
    "weights": "線形核の重み（標準化空間）",
    "support_vectors": "RBF の support vector（標準化空間）",
    "dual_coefs": "RBF の双対係数。support_vectors と同じ順",
    "gamma": "RBF の幅",
    "preset": "学習に使った設定の写し。checkpoint の再現と記録に使う（#479）",
    "feature_schema": "学習に使った特徴 schema の名前。v1 は pure_svm_board_v1（#479）"
  },
  "補足": ["学習後は値を変えない。対局中の checkpoint は固定する（#479）"]
}
*/
struct SvmModel {
    KernelKind kernel{KernelKind::Linear};
    FeatureStandardizer standardizer{};
    double bias{0.0};
    std::vector<double> weights{};
    std::vector<std::vector<double>> support_vectors{};
    std::vector<double> dual_coefs{};
    double gamma{0.0};
    SvmPreset preset{};
    std::string feature_schema{};

    /*
    {
      "責務": { "predict": "生の特徴量から評価値を推論する" },
      "引数": { "raw_features": "標準化前の特徴量。次元は fit 時と同じこと" },
      "戻り値": { "value": "評価値。学習時の目的値と同じ単位" },
      "エラー": { "std::invalid_argument": "次元が標準化器や重みと合わないとき" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] double predict(const std::vector<double>& raw_features) const;

    /*
    {
      "責務": { "inference_terms": "1 回の推論で行う乗算の概数を返す。推論コストの指標" },
      "戻り値": { "terms": "線形は次元数、RBF は support vector 数 × 次元数" }
    }
    */
    [[nodiscard]] std::size_t inference_terms() const noexcept;
};

/*
{
  "責務": { "SvmTrainingReport": "学習の経過を記録する" },
  "フィールド": {
    "sweeps": "実行した全走査の回数",
    "converged": "収束判定で止まったかどうか",
    "train_rows": "学習に使った行数",
    "support_count": "双対係数が 0 でない行数。線形でも記録する"
  }
}
*/
struct SvmTrainingReport {
    std::uint32_t sweeps{0};
    bool converged{false};
    std::size_t train_rows{0};
    std::size_t support_count{0};
};

/*
{
  "責務": { "train_svr": "学習行だけで標準化器を fit し、双対座標降下で SVR を学習する" },
  "処理": [
    "行の順を seed から決まる Fisher-Yates で並べ、毎回同じ順で処理する",
    "目的値から平均を引いて bias とし、残りを学習する",
    "各行で ε 不感帯付きの 1 変数問題を解き、双対係数を箱制約 [-C, C] へ写す",
    "全走査で最大の変化が tolerance を下回るか、max_sweeps に達したら止める",
    "RBF は support vector 数が max_support_vectors を超えたらエラーにする"
  ],
  "引数": {
    "rows": "特徴量の行。標準化器は この行だけで fit する",
    "targets": "各行の目的値。有限であること",
    "preset": "学習設定",
    "report": "経過を書き込む先。空でもよい"
  },
  "戻り値": { "model": "学習済みモデル" },
  "副作用": { "状態": "report が空でなければ経過を書き込む" },
  "エラー": {
    "std::invalid_argument": "行や目的値が空・不一致・非有限、C や ε が不正、行数が max_train_rows を超えるとき",
    "std::runtime_error": "RBF の support vector 数が max_support_vectors を超えたとき"
  },
  "補足": [
    "学習の計算量は線形で 行数 × 次元数 × 走査回数、RBF では行数の二乗を加える",
    "学習データの自己生成・外部棋譜の取り込みは本関数の外で行う（#473、#205）"
  ]
}
*/
SvmModel train_svr(const std::vector<std::vector<double>>& rows, const std::vector<double>& targets,
                   const SvmPreset& preset, SvmTrainingReport* report = nullptr);

/*
{
  "責務": { "mean_squared_error": "モデルの予測と目的値の平均二乗誤差を返す。heldout の予測誤差の指標" },
  "引数": {
    "model": "評価するモデル",
    "rows": "特徴量の行",
    "targets": "目的値"
  },
  "戻り値": { "error": "平均二乗誤差" },
  "エラー": { "std::invalid_argument": "行が空、または行数と目的値の数が一致しないとき" }
}
*/
double mean_squared_error(const SvmModel& model, const std::vector<std::vector<double>>& rows,
                          const std::vector<double>& targets);

/*
{
  "責務": { "split_heldout_by_game": "対局 ID ごとに heldout かどうかを決め、同じ対局の行を train と heldout に分けない" },
  "処理": [
    "対局 ID と seed を混ぜた値を splitmix64 で写し、千分率で heldout 範囲に入るかを決める",
    "同じ対局 ID なら常に同じ判定になる"
  ],
  "引数": {
    "game_ids": "各行が属する対局 ID",
    "heldout_permille": "heldout に割り当てる千分率。0 から 1000 まで",
    "seed": "分割の種"
  },
  "戻り値": { "is_heldout": "各行が heldout なら true" },
  "エラー": { "std::invalid_argument": "heldout_permille が 1000 を超えるとき" }
}
*/
std::vector<bool> split_heldout_by_game(const std::vector<std::uint64_t>& game_ids, std::uint32_t heldout_permille,
                                        std::uint64_t seed);

} // namespace kadoka::shogi::svm
