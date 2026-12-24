#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::embodied {

/*
{
  "責務": {
    "Transition": "1手分の実経験（観測、行動、合法性、終局、報酬）を保持する"
  },
  "処理": [
    "観測と次観測の特徴量を保持する",
    "行動の合法性・終局・報酬を保持する"
  ],
  "フィールド": {
    "observation": "観測特徴量",
    "action": "行動index",
    "next_observation": "次観測特徴量",
    "legal": "行動が合法だったか",
    "terminal": "次状態が終局か",
    "reward": "即時報酬"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "失敗した行動（legal=false）もworld model更新に使う"
  ]
}
*/
struct Transition {
    std::vector<double> observation;
    std::size_t action = 0;
    std::vector<double> next_observation;
    bool legal = true;
    bool terminal = false;
    double reward = 0.0;
};

/*
{
  "責務": {
    "ComputeProfile": "計算資源の上限（latent size、rollout、batch、ensemble）を表す"
  },
  "処理": [
    "名前と各上限値を保持する"
  ],
  "フィールド": {
    "name": "profile名",
    "latent_dim": "latent次元上限",
    "max_rollout": "imagination の最大step数",
    "max_batch": "1回の更新で扱う最大件数",
    "ensemble_size": "ensemble member数",
    "top_k_actions": "行動候補数"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "Standard の値は GTX1080 向けの提案値。実測後に調整する（#331）"
  ]
}
*/
struct ComputeProfile {
    std::string name;
    std::size_t latent_dim = 0;
    std::size_t max_rollout = 0;
    std::size_t max_batch = 0;
    std::size_t ensemble_size = 0;
    std::size_t top_k_actions = 0;
};

/*
{
  "責務": {
    "standard_profile": "GTX1080 Standard 向けの計算上限を返す"
  },
  "処理": [
    "提案値（latent 32、rollout 4、batch 64、ensemble 3、top-k 8）を返す"
  ],
  "引数": {},
  "戻り値": {
    "ComputeProfile": "Standard profile"
  },
  "エラー": {},
  "補足": [
    "提案値（#331）。GPU 実測後に見直す"
  ]
}
*/
ComputeProfile standard_profile();

/*
{
  "責務": {
    "strong_profile": "Strong / Experimental 向けの計算上限を返す"
  },
  "処理": [
    "提案値（latent 128、rollout 8、batch 256、ensemble 5、top-k 16）を返す"
  ],
  "引数": {},
  "戻り値": {
    "ComputeProfile": "Strong profile"
  },
  "エラー": {},
  "補足": [
    "Standard とは別 profile として扱う。提案値（#331）"
  ]
}
*/
ComputeProfile strong_profile();

/*
{
  "責務": {
    "clamp_profile": "要求された計算上限を、profile の上限以内に切り詰める"
  },
  "処理": [
    "各上限値を min で制限する",
    "名前は要求側の名前を保持する"
  ],
  "引数": {
    "requested": "要求値",
    "limit": "上限を与える profile"
  },
  "戻り値": {
    "ComputeProfile": "上限内に収まった値"
  },
  "エラー": {},
  "補足": [
    "上限を超えた要求を拒否せず切り詰める（GTX1080 Standard の制限に使う）"
  ]
}
*/
ComputeProfile clamp_profile(const ComputeProfile& requested, const ComputeProfile& limit);

/*
{
  "責務": {
    "ModelConfig": "world model の寸法・学習率・seed・計算上限を保持する"
  },
  "処理": [
    "観測次元と行動数を保持する",
    "学習率と seed を保持する",
    "profile を保持する"
  ],
  "フィールド": {
    "observation_dim": "観測特徴量の次元",
    "action_count": "行動数",
    "learning_rate": "学習率",
    "seed": "乱数seed",
    "profile": "計算上限"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "学習率の既定値 0.05 は実測前の提案値（#331）。実測で調整する"
  ]
}
*/
struct ModelConfig {
    std::size_t observation_dim = 0;
    std::size_t action_count = 0;
    double learning_rate = 0.05;
    std::uint64_t seed = 1;
    ComputeProfile profile = standard_profile();
};

/*
{
  "責務": {
    "ComputeMeter": "推論・想像・更新の計算量を分けて数える"
  },
  "処理": [
    "推論回数を数える",
    "imagination の step 数を数える",
    "更新 step 数を数える"
  ],
  "フィールド": {
    "inference_calls": "推論回数",
    "imagination_steps": "想像 step 数",
    "update_steps": "更新 step 数"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "時間ではなく回数で計測し、再現可能にする"
  ]
}
*/
struct ComputeMeter {
    std::uint64_t inference_calls = 0;
    std::uint64_t imagination_steps = 0;
    std::uint64_t update_steps = 0;
};

/*
{
  "責務": {
    "Gradient": "1回の mini-batch で集める勾配を保持する"
  },
  "処理": [
    "各パラメータ群の勾配を保持する"
  ],
  "フィールド": {
    "dynamics": "遷移行列 A の勾配",
    "action_embedding": "行動埋め込み M の勾配",
    "legal_weight/legal_bias": "合法性 head の勾配",
    "terminal_weight/terminal_bias": "終局 head の勾配",
    "reward_weight/reward_bias": "報酬 head の勾配",
    "policy_weight/policy_bias": "行動提案 head の勾配"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "encoder は固定の乱数射影のため勾配を持たない"
  ]
}
*/
struct Gradient {
    std::vector<double> dynamics;
    std::vector<double> action_embedding;
    std::vector<double> legal_weight;
    std::vector<double> legal_bias;
    std::vector<double> terminal_weight;
    double terminal_bias = 0.0;
    std::vector<double> reward_weight;
    double reward_bias = 0.0;
    std::vector<double> policy_weight;
    std::vector<double> policy_bias;
    std::size_t samples = 0;
};

/*
{
  "責務": {
    "LatentWorldModel": "観測を潜在表現へ写し、行動条件付きの遷移・合法性・終局・報酬・行動提案を予測する"
  },
  "処理": [
    "固定の乱数射影 encoder で観測を latent にする",
    "tanh の遷移と行動埋め込みで次 latent を予測する",
    "合法性・終局・報酬・行動提案の head を線形で持つ",
    "実遷移から mini-batch SGD で更新する"
  ],
  "引数": {
    "config": "寸法・学習率・seed・計算上限"
  },
  "戻り値": {},
  "エラー": {
    "寸法や行動indexが不正な入力は std": ":invalid_argument"
  },
  "副作用": [
    "train と train_online は内部パラメータを変更する",
    "meter は推論と更新の回数を数える"
  ]
}
*/
class LatentWorldModel {
  public:
    /*
    {
      "責務": {
        "LatentWorldModel": "LatentWorldModel を構築する"
      },
      "処理": [
        "encoder を config.seed から初期化する",
        "dynamics と head を member 用 seed から初期化する"
      ],
      "引数": {
        "config": "寸法・学習率・seed・計算上限",
        "member_index": "ensemble 内の番号（dynamics と head の seed に使う）"
      },
      "戻り値": {},
      "エラー": {
        "observation_dim・action_count・latent_dim が 0 なら std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    explicit LatentWorldModel(const ModelConfig& config, std::size_t member_index = 0);

    /*
    {
      "責務": {
        "encode": "観測特徴量を潜在表現へ写す"
      },
      "処理": [
        "固定射影 P と観測の積を tanh に通す"
      ],
      "引数": {
        "observation": "観測特徴量（observation_dim 個）"
      },
      "戻り値": {
        "std": ":vector<double>: latent（latent_dim 個）"
      },
      "エラー": {
        "次元不一致・非有限値は std": ":invalid_argument"
      },
      "副作用": [
        "meter の推論回数を増やす"
      ]
    }
    */
    std::vector<double> encode(const std::vector<double>& observation) const;

    /*
    {
      "責務": {
        "next_latent": "潜在状態と行動から次の潜在状態を予測する"
      },
      "処理": [
        "a"
      ],
      "引数": {
        "latent": "現在の潜在状態",
        "action": "行動index"
      },
      "戻り値": {
        "std": ":vector<double>: 予測した次の latent"
      },
      "エラー": {
        "次元不一致・行動indexが範囲外は std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    std::vector<double> next_latent(const std::vector<double>& latent, std::size_t action) const;

    /*
    {
      "責務": {
        "legal_probability": "潜在状態で行動が合法である確率を返す"
      },
      "処理": [
        "a",
        "a"
      ],
      "引数": {
        "latent": "潜在状態",
        "action": "行動index"
      },
      "戻り値": {
        "double": "0以上1以下の合法確率"
      },
      "エラー": {
        "次元不一致・行動indexが範囲外は std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    double legal_probability(const std::vector<double>& latent, std::size_t action) const;

    /*
    {
      "責務": {
        "terminal_probability": "潜在状態が終局である確率を返す"
      },
      "処理": [
        "sigmoid(T・z + tb) を計算する"
      ],
      "引数": {
        "latent": "潜在状態"
      },
      "戻り値": {
        "double": "0以上1以下の終局確率"
      },
      "エラー": {
        "次元不一致は std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    double terminal_probability(const std::vector<double>& latent) const;

    /*
    {
      "責務": {
        "reward": "潜在状態の即時報酬（outcome）を予測する"
      },
      "処理": [
        "R・z + rb を計算する"
      ],
      "引数": {
        "latent": "潜在状態"
      },
      "戻り値": {
        "double": "予測報酬"
      },
      "エラー": {
        "次元不一致は std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    double reward(const std::vector<double>& latent) const;

    /*
    {
      "責務": {
        "policy_probabilities": "潜在状態での行動提案の確率分布を返す"
      },
      "処理": [
        "Q z + qb の softmax を計算する"
      ],
      "引数": {
        "latent": "潜在状態"
      },
      "戻り値": {
        "std": ":vector<double>: 行動数分の確率（合計1）"
      },
      "エラー": {
        "次元不一致は std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    std::vector<double> policy_probabilities(const std::vector<double>& latent) const;

    /*
    {
      "責務": {
        "accumulate": "1件の実遷移から勾配を g へ加算し、損失を返す"
      },
      "処理": [
        "遷移の予測誤差から dynamics の勾配を計算する",
        "合法性・終局・報酬・行動提案の勾配を計算する",
        "g へ加算する"
      ],
      "引数": {
        "transition": "実遷移",
        "gradient": "加算先の勾配"
      },
      "戻り値": {
        "double": "この遷移の損失の合計"
      },
      "エラー": {
        "不正な遷移は std": ":invalid_argument"
      },
      "副作用": [
        "gradient の要素と samples を変更する"
      ]
    }
    */
    double accumulate(const Transition& transition, Gradient& gradient) const;

    /*
    {
      "責務": {
        "train": "実遷移の集合で mini-batch SGD を行い、平均損失を返す"
      },
      "処理": [
        "各 epoch で seed 付きに並べ替える",
        "min(config.batch, profile.max_batch) 件ずつ勾配を集める",
        "平均勾配で更新する"
      ],
      "引数": {
        "transitions": "実遷移の集合",
        "epochs": "学習 epoch 数"
      },
      "戻り値": {
        "double": "最後の epoch の平均損失。遷移が空なら 0"
      },
      "エラー": {
        "不正な遷移は std": ":invalid_argument"
      },
      "副作用": [
        "パラメータを変更する",
        "meter の更新回数を増やす"
      ]
    }
    */
    double train(const std::vector<Transition>& transitions, std::size_t epochs);

    /*
    {
      "責務": {
        "train_online": "1件の実遷移で即時に更新する（online model update）"
      },
      "処理": [
        "1件の勾配を集める",
        "学習率で更新する"
      ],
      "引数": {
        "transition": "実遷移"
      },
      "戻り値": {
        "double": "損失"
      },
      "エラー": {
        "不正な遷移は std": ":invalid_argument"
      },
      "副作用": [
        "パラメータを変更する"
      ]
    }
    */
    double train_online(const Transition& transition);

    /*
    {
      "責務": {
        "transfer_from": "別ゲームのモデルから encoder と dynamics を引き継ぐ（cross-game transfer）"
      },
      "処理": [
        "encoder と dynamics を source から複写する",
        "行動埋め込みと head は再初期化する"
      ],
      "引数": {
        "source": "転移元のモデル"
      },
      "戻り値": {},
      "エラー": {
        "latent_dim または observation_dim が一致しなければ std": ":invalid_argument"
      },
      "副作用": [
        "パラメータを変更する"
      ]
    }
    */
    void transfer_from(const LatentWorldModel& source);

    /*
    {
      "責務": {
        "config": "構築時の設定を返す"
      },
      "処理": [
        "保持している設定を返す"
      ],
      "引数": {},
      "戻り値": {
        "const ModelConfig&": "設定"
      },
      "エラー": {},
      "副作用": {}
    }
    */
    const ModelConfig& config() const;

    /*
    {
      "責務": {
        "meter": "計算量の計測値を返す"
      },
      "処理": [
        "推論・想像・更新の回数を返す"
      ],
      "引数": {},
      "戻り値": {
        "ComputeMeter": "計測値"
      },
      "エラー": {},
      "副作用": {}
    }
    */
    ComputeMeter meter() const;

    /*
    {
      "責務": {
        "count_imagination": "imagination の step 数を計測に加える"
      },
      "処理": [
        "imagination_steps を加算する"
      ],
      "引数": {
        "steps": "加算する step 数"
      },
      "戻り値": {},
      "エラー": {},
      "副作用": [
        "meter を変更する"
      ]
    }
    */
    void count_imagination(std::uint64_t steps) const;

  private:
    /*
    {
      "責務": {
        "apply": "集めた勾配を学習率と件数で割って適用する"
      },
      "処理": [
        "各パラメータを勾配の平均で更新する"
      ],
      "引数": {
        "gradient": "集めた勾配",
        "learning_rate": "学習率"
      },
      "戻り値": {},
      "エラー": {},
      "副作用": [
        "パラメータを変更する"
      ]
    }
    */
    void apply(const Gradient& gradient, double learning_rate);

    ModelConfig config_;
    std::size_t latent_dim_;
    std::vector<double> encoder_;
    std::vector<double> dynamics_;
    std::vector<double> action_embedding_;
    std::vector<double> legal_weight_;
    std::vector<double> legal_bias_;
    std::vector<double> terminal_weight_;
    double terminal_bias_ = 0.0;
    std::vector<double> reward_weight_;
    double reward_bias_ = 0.0;
    std::vector<double> policy_weight_;
    std::vector<double> policy_bias_;
    std::uint64_t member_seed_ = 0;
    mutable ComputeMeter meter_;
};

/*
{
  "責務": {
    "EnsemblePrediction": "ensemble の予測平均と不確実性を保持する"
  },
  "処理": [
    "次 latent の平均と不確実性を保持する",
    "合法・終局・報酬の平均を保持する"
  ],
  "フィールド": {
    "latent": "member 平均の次 latent",
    "uncertainty": "member 間分散の平均",
    "legal_probability": "合法確率の平均",
    "terminal_probability": "終局確率の平均",
    "reward": "報酬の平均"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "uncertainty は ensemble disagreement として扱う"
  ]
}
*/
struct EnsemblePrediction {
    std::vector<double> latent;
    double uncertainty = 0.0;
    double legal_probability = 0.0;
    double terminal_probability = 0.0;
    double reward = 0.0;
};

/*
{
  "責務": {
    "WorldModelEnsemble": "複数の LatentWorldModel を束ね、ensemble disagreement を不確実性として返す"
  },
  "処理": [
    "各 member を同じ encoder・別 seed の dynamics で作る",
    "全 member を同じ遷移で学習する",
    "平均と分散を返す"
  ],
  "引数": {
    "config": "設定（profile.ensemble_size 個の member を作る）"
  },
  "戻り値": {},
  "エラー": {
    "ensemble_size が 0 なら std": ":invalid_argument"
  },
  "副作用": [
    "train と transfer_from は member のパラメータを変更する"
  ]
}
*/
class WorldModelEnsemble {
  public:
    /*
    {
      "責務": {
        "WorldModelEnsemble": "WorldModelEnsemble を構築する"
      },
      "処理": [
        "ensemble_size 個の member を作る"
      ],
      "引数": {
        "config": "設定"
      },
      "戻り値": {},
      "エラー": {
        "ensemble_size が 0 なら std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    explicit WorldModelEnsemble(const ModelConfig& config);

    /*
    {
      "責務": {
        "size": "member 数を返す"
      },
      "処理": [
        "member の個数を返す"
      ],
      "引数": {},
      "戻り値": {
        "std": ":size_t: member 数"
      },
      "エラー": {},
      "副作用": {}
    }
    */
    std::size_t size() const;

    /*
    {
      "責務": {
        "config": "設定を返す"
      },
      "処理": [
        "保持している設定を返す"
      ],
      "引数": {},
      "戻り値": {
        "const ModelConfig&": "設定"
      },
      "エラー": {},
      "副作用": {}
    }
    */
    const ModelConfig& config() const;

    /*
    {
      "責務": {
        "train": "全 member を実遷移で学習し、平均損失を返す"
      },
      "処理": [
        "各 member の train を呼ぶ",
        "損失を平均する"
      ],
      "引数": {
        "transitions": "実遷移の集合",
        "epochs": "epoch 数"
      },
      "戻り値": {
        "double": "member の平均損失"
      },
      "エラー": {
        "不正な遷移は std": ":invalid_argument"
      },
      "副作用": [
        "member のパラメータを変更する"
      ]
    }
    */
    double train(const std::vector<Transition>& transitions, std::size_t epochs);

    /*
    {
      "責務": {
        "encode": "観測を latent にする（encoder は全 member で共有）"
      },
      "処理": [
        "member 0 の encode を呼ぶ"
      ],
      "引数": {
        "observation": "観測特徴量"
      },
      "戻り値": {
        "std": ":vector<double>: latent"
      },
      "エラー": {
        "次元不一致は std": ":invalid_argument"
      },
      "副作用": [
        "推論回数を増やす"
      ]
    }
    */
    std::vector<double> encode(const std::vector<double>& observation) const;

    /*
    {
      "責務": {
        "predict": "潜在状態と行動から ensemble の予測平均と不確実性を返す"
      },
      "処理": [
        "各 member の次 latent と head を計算する",
        "平均を取る",
        "member 間の分散を不確実性とする"
      ],
      "引数": {
        "latent": "潜在状態",
        "action": "行動index"
      },
      "戻り値": {
        "EnsemblePrediction": "予測平均と不確実性"
      },
      "エラー": {
        "次元不一致・行動indexが範囲外は std": ":invalid_argument"
      },
      "副作用": [
        "推論回数を増やす"
      ]
    }
    */
    EnsemblePrediction predict(const std::vector<double>& latent, std::size_t action) const;

    /*
    {
      "責務": {
        "policy_probabilities": "潜在状態での行動提案の平均分布を返す"
      },
      "処理": [
        "各 member の確率分布を平均する"
      ],
      "引数": {
        "latent": "潜在状態"
      },
      "戻り値": {
        "std": ":vector<double>: 行動数分の確率"
      },
      "エラー": {
        "次元不一致は std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    std::vector<double> policy_probabilities(const std::vector<double>& latent) const;

    /*
    {
      "責務": {
        "transfer_from": "転移元 ensemble の encoder と dynamics を全 member へ引き継ぐ"
      },
      "処理": [
        "各 member を転移元の対応 member から transfer_from する"
      ],
      "引数": {
        "source": "転移元 ensemble"
      },
      "戻り値": {},
      "エラー": {
        "寸法や member 数が一致しなければ std": ":invalid_argument"
      },
      "副作用": [
        "member のパラメータを変更する"
      ]
    }
    */
    void transfer_from(const WorldModelEnsemble& source);

    /*
    {
      "責務": {
        "meter": "全 member の計算量計測の合計を返す"
      },
      "処理": [
        "member の meter を加算する"
      ],
      "引数": {},
      "戻り値": {
        "ComputeMeter": "合計"
      },
      "エラー": {},
      "副作用": {}
    }
    */
    ComputeMeter meter() const;

    /*
    {
      "責務": {
        "member": "指定 member への参照を返す（検査・想像計測用）"
      },
      "処理": [
        "index の範囲を確認して参照を返す"
      ],
      "引数": {
        "index": "member の番号"
      },
      "戻り値": {
        "const LatentWorldModel&": "member"
      },
      "エラー": {
        "範囲外は std": ":out_of_range"
      },
      "副作用": {}
    }
    */
    const LatentWorldModel& member(std::size_t index) const;

  private:
    ModelConfig config_;
    std::vector<LatentWorldModel> members_;
};

/*
{
  "責務": {
    "RealityReport": "想像と実遷移の一致度（reality check）を保持する"
  },
  "処理": [
    "1-step と k-step の誤差を保持する",
    "合法・終局・行動提案の一致率を保持する",
    "不確実性と誤差の相関を保持する"
  ],
  "フィールド": {
    "one_step_error": "1-step の潜在誤差平均",
    "k_step_error": "k-step の潜在誤差平均",
    "legality_accuracy": "合法判定の正答率",
    "terminal_accuracy": "終局判定の正答率",
    "action_top_k_recall": "実行行動が top-k 提案に含まれた率",
    "uncertainty_error_correlation": "不確実性と1-step誤差のPearson相関",
    "one_step_samples": "1-step の件数",
    "k_step_samples": "k-step の件数"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "相関が定義できない時は 0"
  ]
}
*/
struct RealityReport {
    double one_step_error = 0.0;
    double k_step_error = 0.0;
    double legality_accuracy = 0.0;
    double terminal_accuracy = 0.0;
    double action_top_k_recall = 0.0;
    double uncertainty_error_correlation = 0.0;
    std::size_t one_step_samples = 0;
    std::size_t k_step_samples = 0;
};

/*
{
  "責務": {
    "reality_check": "学習済み ensemble を実遷移と比較し、想像の信頼性を測る"
  },
  "処理": [
    "各遷移の1-step 潜在誤差と合法・終局判定を測る",
    "連続する遷移の k 手先の誤差を測る",
    "不確実性と誤差の相関を計算する"
  ],
  "引数": {
    "ensemble": "検査する ensemble",
    "transitions": "実遷移（連続性は observation と next_observation の一致で判定）",
    "k": "k-step の step 数"
  },
  "戻り値": {
    "RealityReport": "検査結果"
  },
  "エラー": {
    "k が 0 なら std": ":invalid_argument。不正な遷移は std::invalid_argument"
  },
  "副作用": [
    "推論回数を増やす"
  ]
}
*/
RealityReport reality_check(const WorldModelEnsemble& ensemble, const std::vector<Transition>& transitions,
                            std::size_t k);

/*
{
  "責務": {
    "PlanOptions": "imagination planner の探索条件を保持する"
  },
  "処理": [
    "想像の上限 step 数と割引を保持する",
    "不確実性の罰則と信頼領域の閾値を保持する"
  ],
  "フィールド": {
    "horizon": "想像の step 数（profile の max_rollout で切る）",
    "discount": "割引率",
    "uncertainty_penalty": "不確実性の罰則係数",
    "trust_uncertainty": "これを超えたら short horizon（1 step）にする",
    "legal_threshold": "この合法確率未満の行動を除く"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "既定値は提案値（#331）"
  ]
}
*/
struct PlanOptions {
    std::size_t horizon = 4;
    double discount = 0.9;
    double uncertainty_penalty = 1.0;
    double trust_uncertainty = 0.5;
    double legal_threshold = 0.5;
};

/*
{
  "責務": {
    "PlanResult": "計画の結果（選んだ行動、評価値、計算量）を保持する"
  },
  "処理": [
    "行動と評価値を保持する",
    "計算に使った step 数を保持する"
  ],
  "フィールド": {
    "action": "選んだ行動",
    "value": "保守的評価値（罰則込み）",
    "uncertainty": "根の不確実性",
    "rollout_steps": "想像に使った step 数",
    "found": "合法な候補があったか"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "found=false の時 action は使わない"
  ]
}
*/
struct PlanResult {
    std::size_t action = 0;
    double value = 0.0;
    double uncertainty = 0.0;
    std::size_t rollout_steps = 0;
    bool found = false;
};

/*
{
  "責務": {
    "plan_with_imagination": "上位 top-k の行動を潜在空間で想像し、保守的評価が最大の行動を選ぶ"
  },
  "処理": [
    "根の不確実性から horizon を決める（超えたら1step）",
    "上位 top-k かつ合法確率が閾値以上の行動を候補にする",
    "候補ごとに greedy 行動で想像し割引和と罰則で評価する",
    "最大評価を選ぶ（同点は小さい index）"
  ],
  "引数": {
    "ensemble": "学習済み ensemble",
    "observation": "根の観測",
    "options": "探索条件"
  },
  "戻り値": {
    "PlanResult": "計画結果"
  },
  "エラー": {
    "観測次元の不一致は std": ":invalid_argument"
  },
  "副作用": [
    "推論と想像の計測を増やす"
  ]
}
*/
PlanResult plan_with_imagination(const WorldModelEnsemble& ensemble, const std::vector<double>& observation,
                                 const PlanOptions& options);

/*
{
  "責務": {
    "prefer_plan_candidate": "計画の候補が現在の最良より優れるかを判定する"
  },
  "処理": [
    "found が false なら候補を採用する",
    "評価値が大きければ採用する",
    "評価値が同点なら行動 index が小さい方を採用する"
  ],
  "引数": {
    "score": "候補の保守的評価値",
    "action": "候補の行動 index",
    "found": "現在の最良が存在するか",
    "best_score": "現在の最良の評価値",
    "best_action": "現在の最良の行動 index"
  },
  "戻り値": {
    "bool": "候補を最良として採用するなら true"
  },
  "エラー": {},
  "副作用": {}
}
*/
bool prefer_plan_candidate(double score, std::size_t action, bool found, double best_score, std::size_t best_action);

/*
{
  "責務": {
    "MuscleMemory": "頻出する局所 transition を skill として覚え、既知局面の高速行動に使う"
  },
  "処理": [
    "latent を量子化した鍵ごとに行動の出現回数と予測誤差を数える",
    "十分な回数と低誤差の行動を返す"
  ],
  "引数": {
    "min_hits": "採用に必要な最小出現回数",
    "max_error": "採用可能な平均予測誤差の上限"
  },
  "フィールド": [
    "entries_: 鍵から行動別の統計へのmap",
    "min_hits_",
    "max_error_"
  ],
  "副作用": {},
  "エラー": {
    "min_hits が 0、max_error が非有限または負なら std": ":invalid_argument"
  },
  "補足": [
    "鍵は小数第2位で量子化する（誤差の影響は実測前の提案値、#331）"
  ]
}
*/
class MuscleMemory {
  public:
    /*
    {
      "責務": {
        "MuscleMemory": "MuscleMemory を構築する"
      },
      "処理": [
        "採用条件を検査して保持する"
      ],
      "引数": {
        "min_hits": "最小出現回数",
        "max_error": "平均予測誤差の上限"
      },
      "戻り値": {},
      "エラー": {
        "min_hits が 0、max_error が非有限または負なら std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    MuscleMemory(std::size_t min_hits, double max_error);

    /*
    {
      "責務": {
        "record": "潜在状態で行動が起きたことと、その予測誤差を記録する"
      },
      "処理": [
        "鍵を作る",
        "行動の出現回数と誤差の合計を加算する"
      ],
      "引数": {
        "latent": "潜在状態",
        "action": "行動index",
        "prediction_error": "予測誤差（非負）"
      },
      "戻り値": {},
      "エラー": {
        "誤差が非有限または負なら std": ":invalid_argument"
      },
      "副作用": [
        "内部統計を変更する"
      ]
    }
    */
    void record(const std::vector<double>& latent, std::size_t action, double prediction_error);

    /*
    {
      "責務": {
        "lookup": "既知局面で採用できる行動を返す"
      },
      "処理": [
        "鍵の統計を調べる",
        "出現回数が多い行動で、平均誤差が上限以下のものを返す"
      ],
      "引数": {
        "latent": "潜在状態"
      },
      "戻り値": {
        "std": ":optional<std::size_t>: 採用行動。無ければ empty"
      },
      "エラー": {},
      "副作用": {}
    }
    */
    std::optional<std::size_t> lookup(const std::vector<double>& latent) const;

    /*
    {
      "責務": {
        "size": "記録された鍵の数を返す"
      },
      "処理": [
        "map の要素数を返す"
      ],
      "引数": {},
      "戻り値": {
        "std": ":size_t: 鍵の数"
      },
      "エラー": {},
      "副作用": {}
    }
    */
    std::size_t size() const;

  private:
    struct Stat {
        std::size_t hits = 0;
        double error_sum = 0.0;
    };
    std::size_t min_hits_;
    double max_error_;
    std::unordered_map<std::string, std::unordered_map<std::size_t, Stat>> entries_;
};

/*
{
  "責務": {
    "DecisionMode": "1手ごとに高速な muscle memory と world model planning のどちらを使うか"
  },
  "処理": [
    "既知で不確実性が低い時は FastMuscle",
    "それ以外は Planning"
  ],
  "フィールド": {
    "FastMuscle": "既知の skill を使う",
    "Planning": "imagination planner を使う"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "未知や不確実な状態でだけ planning を増やす方針"
  ]
}
*/
enum class DecisionMode { FastMuscle, Planning };

/*
{
  "責務": {
    "choose_mode": "既知性と不確実性から計算モードを選ぶ"
  },
  "処理": [
    "skill が無いか不確実性が閾値を超えたら Planning",
    "それ以外は FastMuscle"
  ],
  "引数": {
    "memory_hit": "skill が見つかったか",
    "uncertainty": "不確実性",
    "trust_uncertainty": "閾値"
  },
  "戻り値": {
    "DecisionMode": "選ばれたモード"
  },
  "エラー": {},
  "副作用": {}
}
*/
DecisionMode choose_mode(bool memory_hit, double uncertainty, double trust_uncertainty);

/*
{
  "責務": {
    "PriorityTerms": "対戦・学習候補の優先度の各項を保持する"
  },
  "処理": [
    "strategic value、model error、uncertainty、novelty、coverage gain を保持する"
  ],
  "フィールド": [
    "strategic_value",
    "model_error",
    "uncertainty",
    "novelty",
    "coverage_gain"
  ],
  "副作用": {},
  "エラー": {},
  "補足": [
    "各項は非負の有限値であること"
  ]
}
*/
struct PriorityTerms {
    double strategic_value = 0.0;
    double model_error = 0.0;
    double uncertainty = 0.0;
    double novelty = 0.0;
    double coverage_gain = 0.0;
};

/*
{
  "責務": {
    "PriorityWeights": "優先度の各項の重みを保持する"
  },
  "処理": [
    "各項の重みを保持する"
  ],
  "フィールド": [
    "strategic_value",
    "model_error",
    "uncertainty",
    "novelty",
    "coverage_gain"
  ],
  "副作用": {},
  "エラー": {},
  "補足": [
    "既定値 1 は SamplingPriority の式そのもの"
  ]
}
*/
struct PriorityWeights {
    double strategic_value = 1.0;
    double model_error = 1.0;
    double uncertainty = 1.0;
    double novelty = 1.0;
    double coverage_gain = 1.0;
};

/*
{
  "責務": {
    "sampling_priority": "SamplingPriority = strategic value + model error + uncertainty + novelty + coverage gain を計算する"
  },
  "処理": [
    "入力の有限性と非負を検査する",
    "重み付き和を返す"
  ],
  "引数": {
    "terms": "優先度の各項",
    "weights": "重み"
  },
  "戻り値": {
    "double": "優先度"
  },
  "エラー": {
    "非有限または負の値は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
double sampling_priority(const PriorityTerms& terms, const PriorityWeights& weights);

/*
{
  "責務": {
    "select_by_priority": "候補の中で優先度が最大のものを選ぶ（予測できない相手の優先）"
  },
  "処理": [
    "各候補の優先度を計算する",
    "最大値を選ぶ（同点は小さい index）"
  ],
  "引数": {
    "candidates": "候補の優先度項",
    "weights": "重み"
  },
  "戻り値": {
    "std": ":size_t: 選んだ候補の index"
  },
  "エラー": {
    "候補が空なら std": ":invalid_argument。不正値も std::invalid_argument"
  },
  "副作用": {}
}
*/
std::size_t select_by_priority(const std::vector<PriorityTerms>& candidates, const PriorityWeights& weights);

/*
{
  "責務": {
    "VariantShockDetector": "予測誤差の急増（variant change）を検知し、再探索の予算を増やす"
  },
  "処理": [
    "誤差の指数移動平均を基準にする",
    "基準の spike_ratio 倍を超えたら shock とし、boost_steps の間は予算を2倍にする"
  ],
  "引数": {
    "smoothing": "移動平均の係数（0より大1以下）",
    "spike_ratio": "急増とみなす倍率（1より大）",
    "boost_steps": "予算を増やす step 数"
  },
  "戻り値": {},
  "エラー": {
    "係数・倍率が範囲外なら std": ":invalid_argument"
  },
  "副作用": [
    "observe で内部状態を変更する"
  ]
}
*/
class VariantShockDetector {
  public:
    /*
    {
      "責務": {
        "VariantShockDetector": "VariantShockDetector を構築する"
      },
      "処理": [
        "係数・倍率を検査する",
        "状態を初期化する"
      ],
      "引数": [
        "smoothing",
        "spike_ratio",
        "boost_steps"
      ],
      "戻り値": {},
      "エラー": {
        "範囲外は std": ":invalid_argument"
      },
      "副作用": {}
    }
    */
    VariantShockDetector(double smoothing, double spike_ratio, std::size_t boost_steps);

    /*
    {
      "責務": {
        "observe": "1 step の予測誤差を取り込み、shock かどうかを返す"
      },
      "処理": [
        "基準と比べて急増なら shock を記録し boost を開始する",
        "基準を指数移動平均で更新する"
      ],
      "引数": {
        "prediction_error": "予測誤差（非負）"
      },
      "戻り値": {
        "bool": "この step で shock を検知したか"
      },
      "エラー": {
        "誤差が非有限または負なら std": ":invalid_argument"
      },
      "副作用": [
        "内部状態を変更する"
      ]
    }
    */
    bool observe(double prediction_error);

    /*
    {
      "責務": {
        "search_budget_multiplier": "再探索予算の倍率を返す"
      },
      "処理": [
        "boost 中なら2、それ以外は1を返す"
      ],
      "引数": {},
      "戻り値": {
        "std": ":size_t: 倍率"
      },
      "エラー": {},
      "副作用": {}
    }
    */
    std::size_t search_budget_multiplier() const;

  private:
    double smoothing_;
    double spike_ratio_;
    std::size_t boost_steps_;
    std::size_t remaining_boost_ = 0;
    double baseline_ = 0.0;
    bool has_baseline_ = false;
};

/*
{
  "責務": {
    "FailureMode": "危ない筋肉の既知の失敗様式（Issue #331 の Failure 一覧）を値として表す"
  },
  "処理": [
    "失敗様式ごとに一意な列挙値を持つ",
    "検出の基準値は持たない（基準は対局評価の側で実測して定める）"
  ],
  "フィールド": {
    "MuscleMemoryWrong": "即答に使った skill が誤っている",
    "LatentRuleAliasing": "異なる状態が同じ latent に潰れている",
    "ModelExploitation": "誤った world model の中だけで有利に見える",
    "ImaginationDrift": "想像が実遷移から長く離れる",
    "ActionSpaceBlindness": "未経験の行動を提案できない",
    "PredictionConfidentlyWrong": "誤った予測を高い確信度で出す",
    "NoveltyAddiction": "新奇性の追求で強さを失う",
    "StrongOpponentTunnel": "強い相手だけに偏って学ぶ",
    "WeakOpponentOverfit": "弱い相手だけに過適合する",
    "TransferNegative": "転移が性能を下げる",
    "VariantShockFailure": "variant 変更へ適応できない",
    "ComputeDrownedByWorldModel": "world model の計算が対局の計算を圧迫する"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "名前は failure_mode_name で Issue の表記（大文字スネークケース）へ変換する"
  ]
}
*/
enum class FailureMode {
    MuscleMemoryWrong,
    LatentRuleAliasing,
    ModelExploitation,
    ImaginationDrift,
    ActionSpaceBlindness,
    PredictionConfidentlyWrong,
    NoveltyAddiction,
    StrongOpponentTunnel,
    WeakOpponentOverfit,
    TransferNegative,
    VariantShockFailure,
    ComputeDrownedByWorldModel,
};

/*
{
  "責務": {
    "failure_mode_name": "失敗様式の名前（Issue #331 の表記）を返す"
  },
  "処理": [
    "列挙値ごとに MUSCLE_MEMORY_WRONG などの名前へ変換する"
  ],
  "引数": {
    "mode": "失敗様式"
  },
  "戻り値": {
    "std": ":string: 大文字スネークケースの名前"
  },
  "エラー": {
    "定義外の値は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
std::string failure_mode_name(FailureMode mode);

/*
{
  "責務": {
    "PureBenchmark": "Issue #331 の Pure ベンチマーク名を値として表す"
  },
  "処理": [
    "pure_latent_game_discovery_v1 と pure_world_model_rule_learning_v1 の2種を持つ"
  ],
  "フィールド": {
    "LatentGameDiscoveryV1": "pure_latent_game_discovery_v1",
    "WorldModelRuleLearningV1": "pure_world_model_rule_learning_v1"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "ベンチマークの実行は対局評価に依存するため未実装（依存: 対局評価・Core）"
  ]
}
*/
enum class PureBenchmark {
    LatentGameDiscoveryV1,
    WorldModelRuleLearningV1,
};

/*
{
  "責務": {
    "pure_benchmark_name": "Pure ベンチマークの識別名を返す"
  },
  "処理": [
    "列挙値ごとに設計書の名前へ変換する"
  ],
  "引数": {
    "benchmark": "ベンチマーク"
  },
  "戻り値": {
    "std": ":string: 小文字スネークケースの識別名"
  },
  "エラー": {
    "定義外の値は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
std::string pure_benchmark_name(PureBenchmark benchmark);

} /* namespace kadoka::embodied */
