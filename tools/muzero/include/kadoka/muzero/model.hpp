#pragma once

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::shogi::muzero {

/*
{
  "責務": { "kFromSlots ほか": "観測と行動の特徴の大きさ" },
  "フィールド": {
    "kObservationSize": "81升×(駒14種×敵味方2)と、持ち駒7種×敵味方2",
    "kFromSlots": "移動元81升と打ち駒7種",
    "kActionFeatures": "移動元88、移動先81、成り有無2"
  }
}
*/
inline constexpr std::size_t kObservationSize = 81 * 28 + 14;
inline constexpr std::size_t kFromSlots = 88;
inline constexpr std::size_t kActionFeatures = kFromSlots + 81 + 2;

/*
{
  "責務": { "Action": "手番側から見た向きの行動。dynamics はルールを参照せずこの値だけを受け取る" },
  "フィールド": { "from": "0-80 は升、81-87 は打ち駒", "to": "移動先 0-80", "promote": "成るか" }
}
*/
struct Action {
    std::uint8_t from{0};
    std::uint8_t to{0};
    bool promote{false};
};

/*
{
  "責務": { "Observation": "局面の疎な特徴。要素は値が 0 でない次元" },
  "フィールド": { "index": "次元番号", "value": "値（盤上は 1、持ち駒は枚数）" }
}
*/
struct Feature {
    std::size_t index{0};
    float value{0.0F};
};
using Observation = std::vector<Feature>;
using Latent = std::vector<float>;

/*
{
  "責務": { "Transition": "dynamics が返す次の潜在状態と、その行動の即時報酬" },
  "フィールド": { "latent": "次の潜在状態", "reward": "行動した側から見た報酬 [-1,1]" }
}
*/
struct Transition {
    Latent latent;
    float reward{0.0F};
};

/*
{
  "責務": { "Prediction": "潜在状態の手番側から見た価値と、行動特徴ごとの方策 logit" },
  "フィールド": { "value": "[-1,1]", "logits": "行動の logit は移動元・移動先・成りの3要素の和" }
}
*/
struct Prediction {
    float value{0.0F};
    std::array<float, kActionFeatures> logits{};

    /*
    {
      "責務": { "logit": "行動1件の方策 logit を返す" },
      "引数": { "action": "行動" },
      "戻り値": { "logit": "3要素の和" }
    }
    */
    [[nodiscard]] float logit(const Action& action) const {
        return logits[action.from] + logits[kFromSlots + action.to] +
               logits[kFromSlots + 81 + (action.promote ? 1 : 0)];
    }
};

/*
{
  "責務": { "RepresentationModel": "観測を潜在状態へ写す（representation）" },
  "処理": ["represent は観測だけから潜在状態を作る"]
}
*/
class RepresentationModel {
  public:
    virtual ~RepresentationModel() = default;
    [[nodiscard]] virtual Latent represent(const Observation& observation) const = 0;
};

/*
{
  "責務": { "DynamicsModel": "潜在状態と行動から次の潜在状態と報酬を予測する（dynamics）" },
  "処理": ["step はルールや局面を参照しない"]
}
*/
class DynamicsModel {
  public:
    virtual ~DynamicsModel() = default;
    [[nodiscard]] virtual Transition step(const Latent& latent, const Action& action) const = 0;
};

/*
{
  "責務": { "PredictionModel": "潜在状態から方策と価値を予測する（prediction）" },
  "処理": ["predict は潜在状態だけを読む"]
}
*/
class PredictionModel {
  public:
    virtual ~PredictionModel() = default;
    [[nodiscard]] virtual Prediction predict(const Latent& latent) const = 0;
};

/*
{
  "責務": { "TrainingStep": "展開の深さ1段分の教師" },
  "フィールド": {
    "actions": "その実局面の合法行動。終局局面では空",
    "policy": "actions と同じ順の目標分布",
    "value": "手番側から見た対局結果",
    "action": "実際に指した行動（最後の段では使わない）",
    "reward": "その行動の報酬（終局させた手は 1）"
  }
}
*/
struct TrainingStep {
    std::vector<Action> actions;
    std::vector<float> policy;
    float value{0.0F};
    Action action{};
    float reward{0.0F};
};

/*
{
  "責務": { "TrainingSample": "学習の単位。開始局面の観測と、そこから続く実手順の教師" },
  "フィールド": { "observation": "開始局面の観測", "steps": "深さ 0 からの教師。長さは unroll 段数+1 以下" }
}
*/
struct TrainingSample {
    Observation observation;
    std::vector<TrainingStep> steps;
};

/*
{
  "責務": { "ReferenceModel": "3部分を1層の線形変換で持つ参照 Raw Model。小さく CPU で学習できる" },
  "処理": ["h=tanh(Wr obs+br)", "g=tanh(Wd s+Ea(行動)+bd)、報酬=tanh(wr・g)", "f は方策 logit=Wp s+bp、価値=tanh(wv・s+bv)"],
  "補足": ["ネットワーク構造の拡大と保存形式は #221 の未解決事項"]
}
*/
class ReferenceModel final : public RepresentationModel, public DynamicsModel, public PredictionModel {
  public:
    /*
    {
      "責務": { "ReferenceModel": "seed で決まる初期重みを作る" },
      "引数": { "latent_size": "潜在状態の次元", "seed": "乱数の種" },
      "エラー": { "std::invalid_argument": "latent_size が 0" }
    }
    */
    ReferenceModel(std::size_t latent_size, std::uint64_t seed);

    [[nodiscard]] Latent represent(const Observation& observation) const override;
    [[nodiscard]] Transition step(const Latent& latent, const Action& action) const override;
    [[nodiscard]] Prediction predict(const Latent& latent) const override;

    /*
    {
      "責務": { "train": "1件の標本を unroll して SGD で3部分を同時に更新する" },
      "処理": ["深さごとに価値の二乗誤差と方策の交差エントロピー、深さ1以降は報酬の二乗誤差を足す", "逆伝播は深さの逆順にたどる"],
      "引数": { "sample": "標本", "learning_rate": "学習率" },
      "戻り値": { "loss": "更新前の損失の合計" },
      "エラー": { "std::invalid_argument": "policy と actions の長さが違う" }
    }
    */
    float train(const TrainingSample& sample, float learning_rate);

  private:
    std::size_t size_;
    std::vector<float> wr_, br_, wd_, ea_, bd_, rw_, wp_, bp_, vw_;
    float rb_{0.0F};
    float vb_{0.0F};
};

/*
{
  "責務": { "encode_observation": "局面を手番側から見た向きの観測へ変換する（後手番は盤を180度回す）" },
  "引数": { "position": "局面" },
  "戻り値": { "observation": "疎な特徴" }
}
*/
[[nodiscard]] Observation encode_observation(const Position& position);

/*
{
  "責務": { "encode_action": "指し手を手番側から見た向きの行動へ変換する" },
  "引数": { "move": "指し手", "side": "指す側" },
  "戻り値": { "action": "行動" }
}
*/
[[nodiscard]] Action encode_action(const Move& move, Color side);

} // namespace kadoka::shogi::muzero
