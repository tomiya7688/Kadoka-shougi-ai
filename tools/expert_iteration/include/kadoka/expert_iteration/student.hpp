#pragma once

#include "kadoka/expert_iteration/gate.hpp"
#include "kadoka/expert_iteration/sample.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": "内積と y += a·x を、AVX2 が使えれば SIMD で、無ければスカラーで計算する",
  "処理": ["1: 実行時に AVX2 の対応を調べる", "2: 対応していれば AVX2 版、無ければスカラー版を呼ぶ"],
  "補足": "Issue #313 の明示的な SIMD 要件。スカラー版は検証の基準として常に使える"
}
*/
namespace simd {

// {
//   "責務": "AVX2 が実行環境で使えるかを返す",
//   "処理": ["1: GCC・Clang は __builtin_cpu_supports で調べる", "2: MSVC は cpuid の AVX2 ビットと OS の対応を調べる"],
//   "戻り値": "使えれば真"
// }
bool avx2_available();

// {
//   "責務": "2つの配列の内積をスカラーで計算する（検証の基準）",
//   "引数": {"a": "配列 a", "b": "配列 b", "n": "要素数"},
//   "戻り値": "内積"
// }
float dot_scalar(const float* a, const float* b, std::size_t n);

// {
//   "責務": "2つの配列の内積を、AVX2 が使えれば SIMD で、無ければスカラーで計算する",
//   "引数": {"a": "配列 a", "b": "配列 b", "n": "要素数"},
//   "戻り値": "内積"
// }
float dot(const float* a, const float* b, std::size_t n);

// {
//   "責務": "y += alpha·x をスカラーで計算する（検証の基準）",
//   "引数": {"alpha": "係数", "x": "配列 x", "y": "更新する配列 y", "n": "要素数"},
//   "戻り値": "なし"
// }
void axpy_scalar(float alpha, const float* x, float* y, std::size_t n);

// {
//   "責務": "y += alpha·x を、AVX2 が使えれば SIMD で、無ければスカラーで計算する",
//   "引数": {"alpha": "係数", "x": "配列 x", "y": "更新する配列 y", "n": "要素数"},
//   "戻り値": "なし"
// }
void axpy(float alpha, const float* x, float* y, std::size_t n);

} // namespace simd

/*
{
  "責務": "Student の構成（入力・方策・学習率・価値の重み）を保持する",
  "フィールド": {
    "feature_dim": "入力特徴量の次元",
    "policy_size": "方策空間の大きさ",
    "learning_rate": "学習率（仮の値 #313。実測後に見直す）",
    "value_weight": "価値の損失の重み（仮の値 #313）"
  }
}
*/
struct StudentConfig {
    std::size_t feature_dim = 0;
    std::size_t policy_size = 0;
    float learning_rate = 0.05f;
    float value_weight = 1.0f;
};

/*
{
  "責務": "学習に使う1サンプル（特徴量、soft policy、価値、重み、出所）を保持する",
  "フィールド": {
    "features": "入力特徴量",
    "target": "方策の soft target（総和1）",
    "value_target": "価値の目標（-1から1）",
    "weight": "品質ゲートの重み",
    "source": "出所の種類（忘却対策の配分に使う）"
  }
}
*/
struct TrainExample {
    std::vector<float> features;
    std::vector<float> target;
    float value_target = 0.0f;
    float weight = 1.0f;
    std::string source;
};

/*
{
  "責務": "1エポック分の損失（方策の交差エントロピーと価値の二乗誤差）を保持する",
  "フィールド": {
    "epoch": "エポック番号",
    "policy_loss": "方策の交差エントロピーの平均",
    "value_loss": "価値の二乗誤差の平均"
  }
}
*/
struct EpochReport {
    std::size_t epoch = 0;
    double policy_loss = 0.0;
    double value_loss = 0.0;
};

/*
{
  "責務": "1サンプル分の損失（方策の交差エントロピーと価値の二乗誤差）を保持する",
  "フィールド": {
    "policy_loss": "方策の交差エントロピー",
    "value_loss": "価値の二乗誤差"
  }
}
*/
struct StepLoss {
    double policy_loss = 0.0;
    double value_loss = 0.0;
};

/*
{
  "責務": "線形の方策・価値モデルを、soft target と重みつき SGD で学習する Student",
  "処理": [
    "1: 方策 logits = W·x + b、価値 = tanh(v·x + c) を求める",
    "2: 方策は softmax と soft target の交差エントロピー、価値は二乗誤差で勾配を取る",
    "3: 内積と axpy は simd 名前空間を使う",
    "4: 完了エポック数を保持し、再開時に続きから学習する"
  ],
  "フィールド": {
    "config": "構成",
    "weights_w": "方策の重み（policy_size × feature_dim）",
    "bias_b": "方策のバイアス",
    "weights_v": "価値の重み（feature_dim）",
    "bias_c": "価値のバイアス",
    "completed_epochs": "完了したエポック数"
  }
}
*/
class LinearPolicyValueStudent {
  public:
    // {
    //   "責務": "構成に応じて重みを0で初期化する",
    //   "引数": {"config": "構成（次元は正であること）"},
    //   "戻り値": "なし"
    // }
    explicit LinearPolicyValueStudent(StudentConfig config);

    // {
    //   "責務": "特徴量から方策の logits と価値を求める",
    //   "引数": {"features": "入力特徴量（feature_dim 個）", "logits": "出力先（policy_size 個に作り直す）", "value": "出力先の価値"},
    //   "戻り値": "なし"
    // }
    void forward(const std::vector<float>& features, std::vector<float>& logits, float& value) const;

    // {
    //   "責務": "1サンプルで重みつき SGD を1回行い、損失を返す",
    //   "処理": ["1: forward で予測する", "2: 方策と価値の勾配を求める", "3: 重みを更新する"],
    //   "引数": {"example": "学習サンプル"},
    //   "戻り値": "重みを掛ける前の損失（方策の交差エントロピーと価値の二乗誤差）"
    // }
    StepLoss train_one(const TrainExample& example);

    // {
    //   "責務": "完了エポック数から続きのエポックを学習し、各エポックの損失を返す",
    //   "処理": ["1: 完了済みから total_epochs まで繰り返す", "2: 各エポックの順序を seed から決め直す", "3: 完了数を進める"],
    //   "引数": {"examples": "学習サンプル", "total_epochs": "目標のエポック数", "seed": "順序を決める種"},
    //   "戻り値": "実行したエポックの損失"
    // }
    std::vector<EpochReport> train_epochs(const std::vector<TrainExample>& examples, std::size_t total_epochs,
                                          std::uint64_t seed);

    // {
    //   "責務": "重みと完了エポック数をテキストへ書き出す（ビット単位で往復する）",
    //   "処理": ["1: 形式の見出しと構成を書く", "2: 重みを IEEE754 のビット列で書く", "3: 完了エポック数を書く"],
    //   "引数": {"path": "保存先のパス", "error": "失敗理由の出力先"},
    //   "戻り値": "成功なら真"
    // }
    bool save(const std::string& path, std::string* error) const;

    // {
    //   "責務": "save で書いた形式を読み込み、構成・重み・完了エポック数を復元する",
    //   "処理": ["1: 見出しと構成を読む", "2: 次元と個数を照合する", "3: 重みを復元する"],
    //   "引数": {"path": "読み込むパス", "out": "復元先", "error": "失敗理由の出力先"},
    //   "戻り値": "成功なら真"
    // }
    static bool load(const std::string& path, LinearPolicyValueStudent& out, std::string* error);

    // {
    //   "責務": "重みと完了数の指紋（FNV-1a 64 bit、16進）を返す。世代記録の sha に使う",
    //   "処理": ["1: 重みのビット列と完了数を順に畳み込む"],
    //   "戻り値": "16進16桁の指紋"
    // }
    std::string checksum() const;

    // {
    //   "責務": "構成を返す",
    //   "戻り値": "構成"
    // }
    const StudentConfig& config() const {
        return config_;
    }

    // {
    //   "責務": "完了エポック数を返す",
    //   "戻り値": "完了エポック数"
    // }
    std::size_t completed_epochs() const {
        return completed_epochs_;
    }

    // {
    //   "責務": "方策の重み（policy_size × feature_dim）を返す。検証用",
    //   "戻り値": "重み"
    // }
    const std::vector<float>& weights_w() const {
        return w_;
    }

  private:
    StudentConfig config_;
    std::vector<float> w_;
    std::vector<float> b_;
    std::vector<float> v_;
    float c_ = 0.0f;
    std::size_t completed_epochs_ = 0;
};

/*
{
  "責務": "品質ゲートを通ったサンプルを、学習用の TrainExample へ変換する",
  "処理": ["1: 検証を通す", "2: soft policy を作る", "3: ゲートの重みを付ける"],
  "引数": {"sample": "サンプル", "decision": "品質ゲートの判定（受理済みであること）", "policy_size": "方策空間の大きさ", "feature_dim": "特徴量の次元", "source": "出所の種類"},
  "戻り値": "学習サンプル。検証に失敗した場合は空の target を返すため、呼び出し側は validate_sample を先に行う"
}
*/
TrainExample make_train_example(const ExItSample& sample, const GateDecision& decision, std::size_t policy_size,
                                const std::string& source);

/*
{
  "責務": "1回の Expert Iteration の学習（品質ゲート、学習、保存）を行い、結果を記録する",
  "処理": [
    "1: 名簿外のサンプルを拒否し、教師の校正がないものを拒否する",
    "2: 品質ゲートを通す",
    "3: 受理分を学習サンプルにして完了エポックまで学習する",
    "4: 拒否理由ごとの件数を数える"
  ],
  "フィールド": {
    "accepted": "学習に使った件数",
    "rejected": "拒否した件数",
    "reject_reasons": "拒否理由ごとの件数（理由, 件数）",
    "epochs": "実行したエポックの損失",
    "student_checksum": "学習後の Student の指紋"
  }
}
*/
struct LoopReport {
    std::size_t accepted = 0;
    std::size_t rejected = 0;
    std::vector<std::pair<std::string, std::size_t>> reject_reasons;
    std::vector<EpochReport> epochs;
    std::string student_checksum;
};

/*
{
  "責務": "自己リーグのサンプルを品質ゲートで選別し、Student を目標エポックまで学習する1ステップを行う",
  "処理": [
    "1: 名簿で出所を判定し、教師の校正表に無い教師を拒否する",
    "2: 教師品質ゲートで受理と重みを決める",
    "3: 受理分を学習サンプルにし、Student を学習する",
    "4: 拒否理由と学習結果を返す"
  ],
  "引数": {
    "student": "学習する Student（完了エポックから続きを学習する）",
    "samples": "教師が返したサンプル",
    "roster": "自己リーグの名簿",
    "gate": "品質ゲートの閾値",
    "teacher_accuracy": "教師ID と過去精度の対応。無い教師は拒否する",
    "total_epochs": "目標のエポック数",
    "seed": "学習順序の種"
  },
  "戻り値": "学習結果"
}
*/
LoopReport run_exit_step(LinearPolicyValueStudent& student, const std::vector<ExItSample>& samples,
                         const LeagueRoster& roster, const GateConfig& gate,
                         const std::vector<std::pair<std::string, double>>& teacher_accuracy, std::size_t total_epochs,
                         std::uint64_t seed);

} // namespace kadoka::expert_iteration
