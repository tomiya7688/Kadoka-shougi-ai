#pragma once

#include "kadoka/tuning/auto_tuning.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace kadoka::tuning {

/* {"責務": "kMaxPopulationSize: 小規模populationの個体数の上限を表す", "補足": "GTX1080 の単一GPUでは大規模並列を前提にしない。逐次実行でも個体数に比例して checkpoint の管理量が増えるため、16 件を上限にする"} */
inline constexpr std::size_t kMaxPopulationSize = 16;

/* {
  "責務": "PopulationOptions: Population Based Training の個体数と進化規則の設定を表す",
  "フィールド": {
    "population_size": "個体数（2以上 kMaxPopulationSize 以下。既定4）。上位と下位を分けるには2件以上が必要",
    "truncation_ratio": "上位・下位の割合（0より大きく0.5以下。既定0.25）。下位は n * ratio を切り捨てた件数（1件以上）",
    "perturb_low": "継承時に値へ掛ける縮小係数（有限かつ正。既定0.8）",
    "perturb_high": "継承時に値へ掛ける拡大係数（有限かつ正。既定1.2）",
    "resample_probability": "継承時に値を範囲内の一様抽選へ置き換える確率（0以上1以下。既定0.25）",
    "seed": "乱数初期値（同じ入力と同じ報告順なら同じ結果になる）"
  },
  "根拠": "既定値は PBT の一般的な設定（上位・下位25%、係数0.8/1.2）に合わせる。個体数4は、上位1件と下位1件を持てる最小の構成"
} */
struct PopulationOptions {
    std::size_t population_size = 4;
    double truncation_ratio = 0.25;
    double perturb_low = 0.8;
    double perturb_high = 1.2;
    double resample_probability = 0.25;
    std::uint64_t seed = 0;
};

/* {
  "責務": "PopulationMember: 個体1つの学習設定、最新の結果、参照中のcheckpointを表す",
  "フィールド": {
    "member_id": "個体の番号（0始まり、生成順）",
    "values": "学習設定。パラメータ空間の順に並ぶ",
    "score": "最新の目的関数の値（大きいほど良い）。未評価ならnullopt",
    "steps_done": "この個体の累計学習step",
    "checkpoint_id": "参照するcheckpointのid。空なら初期状態から学習する。値は複製せず参照だけを持つ",
    "exploit_count": "上位から継承した回数"
  }
} */
struct PopulationMember {
    std::size_t member_id = 0;
    std::vector<ParameterValue> values;
    std::optional<double> score;
    std::size_t steps_done = 0;
    std::string checkpoint_id;
    std::size_t exploit_count = 0;
};

/* {"責務": "PopulationAction: 報告を受けた個体に対する判断の種類を表す", "値": {"Keep": "現在の設定とcheckpointを続けて使う", "Exploit": "上位個体のcheckpointと設定を継承し、設定を変異させてから続ける"}} */
enum class PopulationAction { Keep, Exploit };

/* {
  "責務": "PopulationDecision: 報告後に、次に学習する個体の設定とcheckpointを表す",
  "フィールド": {
    "action": "Keep か Exploit",
    "member_id": "判断の対象の個体",
    "source_member_id": "継承元の個体。Exploit のときだけ値を持つ",
    "checkpoint_id": "次の学習で読み込むcheckpointのid（空なら初期状態）",
    "values": "次の学習で使う設定。パラメータ空間の順に並ぶ"
  }
} */
struct PopulationDecision {
    PopulationAction action = PopulationAction::Keep;
    std::size_t member_id = 0;
    std::optional<std::size_t> source_member_id;
    std::string checkpoint_id;
    std::vector<ParameterValue> values;
};

/* {
  "責務": "validate_options: PopulationOptionsの範囲を確認する",
  "処理": ["1: 個体数が2以上かつkMaxPopulationSize以下か確認する", "2: 割合が0より大きく0.5以下か確認する", "3: 係数が有限かつ正か確認する", "4: 確率が0以上1以下か確認する"],
  "引数": {"options": "検査する設定"},
  "戻り値": "なし",
  "エラー": "不正ならinvalid_argument"
} */
void validate_options(const PopulationOptions& options);

/* {
  "責務": "default_learning_space: 学習設定の既定の探索空間を返し、PBTが進化させる対象を定める",
  "処理": ["1: 学習率、エントロピー係数、リプレイ混合率、探索予算、探索の揺らぎ、方策と価値の損失の重み、TD lambda、蒸留の重みの範囲を並べる", "2: 各範囲を ParameterSpace として返す"],
  "引数": {},
  "戻り値": "既定の探索空間（validate_space を通り、名前の順は上の対象の順）",
  "補足": "範囲は仮の既定値で、学習の実測に基づかない（#235）。根拠と退けた案は doc/training/POPULATION_TRAINING_V1.md の既定の探索空間を参照"
} */
ParameterSpace default_learning_space();

/* {
  "責務": "PopulationScheduler: 小規模populationを逐次、または非同期に進め、結果から下位個体を上位個体の継承で置き換える",
  "処理": [
    "1: 初期個体を RandomSearchStrategy で生成し、どれも初期checkpointから始める",
    "2: next_member で、累計stepが最も少ない個体を次に実行する（逐次実行）",
    "3: report で結果とcheckpointを記録する",
    "4: 評価済みの個体が2件以上あるとき、下位の個体は上位の個体より良い値を持つ個体から継承する"
  ],
  "補足": "実際の学習の実行、checkpointの読み書き、目的関数の計算は行わない。呼び出し側がこの判断に従って学習を進める。checkpointは参照のidだけを扱い、重みを複製しない"
} */
class PopulationScheduler {
  public:
    /* {
      "責務": "PopulationScheduler: 探索空間と設定から初期個体を作る",
      "処理": ["1: 設定と探索空間を検査する", "2: RandomSearchStrategyで個体の設定を生成する", "3: 全個体に初期checkpointのidを与える"],
      "引数": {"space": "探索空間", "options": "個体数と進化規則の設定", "initial_checkpoint_id": "初期checkpointのid（空なら初期状態から）"},
      "戻り値": "なし",
      "エラー": "設定または探索空間が不正ならinvalid_argument"
    } */
    PopulationScheduler(ParameterSpace space, PopulationOptions options, std::string initial_checkpoint_id);

    /* {
      "責務": "next_member: 次に学習する個体を決める（逐次実行）",
      "処理": ["1: 累計stepが最も少ない個体を選ぶ", "2: 同点なら個体番号が小さい方を選ぶ"],
      "引数": {},
      "戻り値": "次に実行する個体の番号"
    } */
    std::size_t next_member() const;

    /* {
      "責務": "report: 個体の学習結果を記録し、継承するかどうかを決める",
      "処理": [
        "1: 目的関数の値、step数、checkpointのidを検査する",
        "2: 個体の結果と累計stepを更新する",
        "3: 評価済みが2件未満なら Keep を返す",
        "4: 順位の下位（n * ratio 件、1件以上）に入らなければ Keep を返す",
        "5: 上位件数の中で、この個体より良い値を持つ個体を継承元として一様に選ぶ（該当なしは Keep）",
        "6: 継承元のcheckpointと設定を受け継ぎ、設定を変異させる"
      ],
      "引数": {"member_id": "結果を報告する個体", "score": "目的関数の値（有限値。大きいほど良い）", "steps": "今回の学習step数（1以上）", "checkpoint_id": "今回の学習で保存したcheckpointのid（空不可）"},
      "戻り値": "次の学習で使う判断（action、継承元、checkpoint、設定）",
      "副作用": "個体の状態と乱数列を更新する",
      "エラー": "値が不正ならinvalid_argument、個体番号が範囲外ならout_of_range"
    } */
    PopulationDecision report(std::size_t member_id, double score, std::size_t steps, std::string checkpoint_id);

    /* {
      "責務": "members: 全個体の現在の状態を読み取り専用で返す",
      "処理": ["1: 個体の一覧を返す"],
      "引数": {},
      "戻り値": "個体番号の順に並ぶ個体の一覧"
    } */
    std::span<const PopulationMember> members() const;

    /* {
      "責務": "member: 個体1件の現在の状態を返す",
      "処理": ["1: 個体番号が範囲内か確認する", "2: 該当する個体を返す"],
      "引数": {"member_id": "個体の番号"},
      "戻り値": "個体の状態",
      "エラー": "範囲外ならout_of_range"
    } */
    const PopulationMember& member(std::size_t member_id) const;

  private:
    ParameterSpace space_;
    PopulationOptions options_;
    std::vector<PopulationMember> members_;
    std::mt19937_64 engine_;
};

} /* namespace kadoka::tuning */
