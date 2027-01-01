#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace kadoka::learned_compute {

/*
{
  "責務": {
    "ComputeAction": "1手ごとの計算量の選択肢（止める・深く読む・枝を広げる）を表す"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "同点時は宣言順の先頭を選ぶため、Stopが既定の選択になる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class ComputeAction : std::uint8_t {
    Stop,
    Deepen,
    BranchExpand,
};

/* 選択肢の数。ComputeActionの要素数と一致させる。 */
inline constexpr std::size_t kComputeActionCount = 3;
/* 観測から作る特徴量の数（期待価値・確信度変化・候補差・残り時間・局面の難しさ）。 */
inline constexpr std::size_t kComputeFeatureCount = 5;
/* 特徴量と定数項（バイアス）を合わせた入力の次元。 */
inline constexpr std::size_t kComputeInputDimension = kComputeFeatureCount + 1;
/* 期待価値と候補差を0.5へ正規化する値（centipawn）。100は約1歩（ポーン1枚）の評価値差に当たる。 */
inline constexpr double kValueHalfScaleCp = 100.0;
/* 残り時間を0.5へ正規化する値（ms）。1000は1秒であり、1手の計算時間の目安として置く。 */
inline constexpr double kTimeHalfScaleMs = 1000.0;

/*
{
  "責務": {
    "ComputeFeatures": "1手の計算量を決める観測値（追加探索の期待価値・確信度変化・候補差・残り時間・局面の難しさ）を保持する"
  },
  "フィールド": {
    "expected_search_value_cp": "追加探索の期待価値（centipawn、0以上の有限値）",
    "confidence_change": "直近の探索による確信度の変化（-1から1の有限値）",
    "candidate_gap_cp": "最善候補と次点候補の評価値差（centipawn、0以上の有限値）",
    "remaining_time_ms": "残り時間（ms、0以上の有限値）",
    "position_difficulty": "局面の難しさ（0から1の有限値）"
  },
  "補足": [
    "値の範囲外は拒否する。クランプは呼び出し側の責務とする"
  ]
}
*/
struct ComputeFeatures {
    double expected_search_value_cp = 0.0;
    double confidence_change = 0.0;
    double candidate_gap_cp = 0.0;
    double remaining_time_ms = 0.0;
    double position_difficulty = 0.0;
};

/*
{
  "責務": {
    "ComputeWeights": "選択肢ごとの線形重み（最後の要素は定数項）を保持する"
  },
  "フィールド": {
    "rows": "選択肢ごとの重みの行。各行は特徴量の正規化値と定数項の内積でスコアを作る"
  },
  "補足": [
    "既定値はすべて0で、どの選択肢も同じ確率になる"
  ]
}
*/
struct ComputeWeights {
    std::array<std::array<double, kComputeInputDimension>, kComputeActionCount> rows{};
};

/*
{
  "責務": {
    "ComputeDecision": "1手の判定結果として、選んだ選択肢と各選択肢の確率を保持する"
  },
  "フィールド": {
    "action": "選んだ選択肢",
    "probabilities": "宣言順に並んだ各選択肢の確率（合計は1）"
  }
}
*/
struct ComputeDecision {
    ComputeAction action = ComputeAction::Stop;
    std::array<double, kComputeActionCount> probabilities{};
};

/*
{
  "責務": {
    "to_string": "選択肢を安定した英字の文字列へ変換する"
  },
  "引数": {
    "action": "変換する選択肢"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(ComputeAction action) noexcept;

/*
{
  "責務": {
    "normalize_features": "観測値を検査し、線形モデルへ渡す正規化済みの入力（定数項を含む）を作る"
  },
  "処理": [
    "1: 全項目の有限性と範囲を検査する",
    "2: 期待価値と候補差を v / (v + 100) へ正規化する",
    "3: 残り時間を t / (t + 1000) へ正規化する",
    "4: 確信度変化と局面の難しさはそのまま使う",
    "5: 定数項として1を末尾に加える"
  ],
  "引数": {
    "features": "検査して正規化する観測値"
  },
  "戻り値": {
    "input": "正規化済みの入力（次元は kComputeInputDimension）"
  },
  "副作用": {
    "なし": "観測値は変更しない"
  },
  "エラー": {
    "InvalidArgument": "値が非有限、または範囲外（負の期待価値・候補差・残り時間、確信度変化が-1から1の外、難しさが0から1の外）"
  }
}
*/
[[nodiscard]] std::array<double, kComputeInputDimension> normalize_features(const ComputeFeatures& features);

/*
{
  "責務": {
    "validate_compute_weights": "重みの全要素が有限かを検査し、違反があれば例外を投げる"
  },
  "処理": [
    "1: 全選択肢の全要素について有限性を確かめる"
  ],
  "引数": {
    "weights": "検査する重み"
  },
  "副作用": {
    "なし": "重みは変更しない"
  },
  "エラー": {
    "InvalidArgument": "非有限の要素がある"
  }
}
*/
void validate_compute_weights(const ComputeWeights& weights);

/*
{
  "責務": {
    "LearnedComputePolicy": "観測値から止める・深く読む・枝を広げるを選ぶ線形softmax方策を持ち、結果からの更新で重みを調整する"
  },
  "フィールド": {
    "weights_": "現在の線形重み"
  },
  "処理": [
    "1: 観測値を正規化し、選択肢ごとのスコアを内積で作る",
    "2: softmaxで確率に変換し、最大の確率の選択肢を返す",
    "3: 結果（報酬）と選んだ選択肢から、方策勾配で重みを1回更新する"
  ],
  "補足": [
    "対局の勝率や時間の評価は呼び出し側が行い、報酬として渡す",
    "記録時と同じ方策で集めたデータを前提とする（重要度重みによる補正は未実装）",
    "同点の確率は宣言順の先頭を選ぶ"
  ]
}
*/
class LearnedComputePolicy {
  public:
    /*
    {
      "責務": {"LearnedComputePolicy()": "初期重みを受け取り、検査して方策を作る"},
      "引数": {"weights": "初期の重み（既定は全0）"},
      "エラー": {"InvalidArgument": "重みに非有限の要素がある"}
    }
    */
    explicit LearnedComputePolicy(ComputeWeights weights = {});

    /*
    {
      "責務": "decide: 観測値から選択肢の確率を計算し、最も確率の高い選択肢を返す",
      "処理": [
        "1: 観測値を検査して正規化する",
        "2: 選択肢ごとのスコアをsoftmaxで確率にする",
        "3: 宣言順に確率を比べ、初めて最大になった選択肢を選ぶ"
      ],
      "引数": {"features": "現在の観測値"},
      "戻り値": {"decision": "選んだ選択肢と各選択肢の確率"},
      "副作用": {"なし": "重みは変更しない"},
      "エラー": {"InvalidArgument": "観測値が不正"}
    }
    */
    [[nodiscard]] ComputeDecision decide(const ComputeFeatures& features) const;

    /*
    {
      "責務": "learn: 観測値・選んだ選択肢・報酬から、方策勾配で重みを1回更新する",
      "処理": [
        "1: 報酬と学習率を検査する",
        "2: 観測値を正規化し、現在の確率を求める",
        "3: 各行を 学習率 × 報酬 × (選んだものなら1、他は0 から確率を引いた値) × 入力 だけ更新する",
        "4: 更新後の重みが有限なら確定する"
      ],
      "引数": {
        "features": "更新に使った観測値",
        "action": "実際に選んだ選択肢",
        "reward": "結果の報酬（有限値。基準値を引いた優位性を渡してもよい）",
        "learning_rate": "学習率（有限かつ正）"
      },
      "副作用": {"weights_": "重みを更新する。例外時は変更しない"},
      "エラー": {
        "InvalidArgument": "観測値・報酬・学習率・選択肢が不正、または更新後の重みが非有限"
      }
    }
    */
    void learn(const ComputeFeatures& features, ComputeAction action, double reward, double learning_rate);

    /*
    {
      "責務": "weights: 現在の重みを読み取りで返す（保存や検査に使う）",
      "戻り値": {"weights": "現在の重み"},
      "副作用": {"なし": "重みは変更しない"}
    }
    */
    [[nodiscard]] const ComputeWeights& weights() const noexcept {
        return weights_;
    }

  private:
    ComputeWeights weights_;
};

} /* namespace kadoka::learned_compute */
