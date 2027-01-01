#pragma once

#include "kadoka/mine_fox/experience_store.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "PositionExperience": "1手ぶんの局面単位の経験。途中経路は持たない" },
  "フィールド": {
    "position_key": "指す前の局面キー",
    "legal_actions": "その局面の合法手（USI）",
    "selected_action": "選んだ着手（USI）",
    "next_position_key": "指した後の局面キー",
    "terminal": "指した後が終局なら true。終局では outcome が教師値になる",
    "outcome": "この手を指した側から見た対局結果。勝ち 1・引分 0.5・負け 0",
    "value_target": "指定があれば V の教師値として outcome 由来の値より優先する",
    "action_target": "指定があれば Q の教師値として優先する",
    "confidence": "教師値の確信度 [0,1]。学習率に掛かる",
    "visit_count": "この経験が表す試行回数（重み）",
    "source": "出自。自己生成と外部棋譜を分離する",
    "model_version": "この経験を生成したモデル版"
  }
}
*/
struct PositionExperience {
    std::string position_key;
    std::vector<std::string> legal_actions;
    std::string selected_action;
    std::string next_position_key;
    bool terminal{false};
    double outcome{0.5};
    std::optional<double> value_target{};
    std::optional<double> action_target{};
    double confidence{1.0};
    std::uint64_t visit_count{1};
    ExperienceSource source{ExperienceSource::SelfPlay};
    std::string model_version;
};

/*
{
  "責務": { "ReturnMode": "終局から教師値を作る方式を表す" },
  "フィールド": {
    "MonteCarlo": "終局結果を割引しながら全手へ還元する",
    "Td": "1手先の局面価値で更新する（n=1 の n-step）",
    "NStep": "n 手先まで進み、終局に届かなければ n 手先の局面価値で補う"
  }
}
*/
enum class ReturnMode : std::uint8_t { MonteCarlo, Td, NStep };

/*
{
  "責務": { "LearnerConfig": "教師値の作り方と学習率の設定を保持する" },
  "フィールド": {
    "mode": "還元方式（暫定 preset、#504）",
    "discount": "1手ごとの割引率 (0,1]。終局から離れるほど 0.5 へ寄せる（暫定 preset、#504）",
    "n_step": "NStep の先読み手数（暫定 preset、#504）",
    "min_learning_rate": "学習率の下限（暫定 preset、#504）",
    "weights": "bootstrap で V を読むときの出自の重み",
    "confidence_k": "確信度の半飽和回数（暫定 preset、#504）"
  }
}
*/
struct LearnerConfig {
    ReturnMode mode{ReturnMode::MonteCarlo};
    double discount{0.99};
    std::uint32_t n_step{4};
    double min_learning_rate{0.0};
    SourceWeights weights{};
    double confidence_k{4.0};
};

/*
{
  "責務": { "ValueLearner": "経験列から V(s)・Q(s,a) を学習するモデル差し替え用の I/F" },
  "処理": ["経験列を受け取り、store を更新する", "実装を差し替えても store の形式と呼び出しは変わらない"]
}
*/
class ValueLearner {
  public:
    /*
    {
      "責務": { "~ValueLearner": "派生 learner を基底型経由で安全に破棄する" }
    }
    */
    virtual ~ValueLearner() = default;

    /*
    {
      "責務": { "learn": "1局ぶんの経験列（指した順）から store を更新する" },
      "引数": { "store": "更新対象", "trajectory": "指した順の経験。手番が交互に並ぶ" },
      "副作用": { "store": "V・Q・経験総数が更新される" }
    }
    */
    virtual void learn(ExperienceStore& store, std::span<const PositionExperience> trajectory) = 0;
};

/*
{
  "責務": { "TabularReturnLearner": "Monte Carlo・TD・n-step を設定で切り替える tabular learner" },
  "処理": [
    "各手の教師値を、更新前の store から先に全部計算する",
    "計算した教師値で V(s) と Q(s,a) を出自別の逐次平均で更新する"
  ],
  "フィールド": { "config_": "還元方式と学習率の設定" }
}
*/
class TabularReturnLearner final : public ValueLearner {
  public:
    /*
    {
      "責務": { "TabularReturnLearner": "設定を検証して learner を作る" },
      "引数": { "config": "設定。discount は (0,1]、n_step は 1 以上" },
      "エラー": { "std::invalid_argument": "設定が範囲外" }
    }
    */
    explicit TabularReturnLearner(LearnerConfig config = {});

    /*
    {
      "責務": { "learn": "経験列から store を更新する" },
      "引数": { "store": "更新対象", "trajectory": "指した順の経験" },
      "副作用": { "store": "更新される" },
      "エラー": { "std::invalid_argument": "outcome・confidence が範囲外、または position_key が空" }
    }
    */
    void learn(ExperienceStore& store, std::span<const PositionExperience> trajectory) override;

    /*
    {
      "責務": { "compute_targets": "各手の教師値を、現在の store を読んで計算する" },
      "処理": [
        "n = MonteCarlo なら全長、Td なら 1、NStep なら n_step とする",
        "終局まで n 手以内なら 0.5 + (outcome-0.5)×割引^終局までの手数",
        "届かなければ n 手先の局面価値を手番の偶奇で反転し、同様に 0.5 へ寄せて返す"
      ],
      "引数": { "store": "読むだけの store", "trajectory": "指した順の経験" },
      "戻り値": { "targets": "各手の教師値 [0,1]" }
    }
    */
    [[nodiscard]] std::vector<double> compute_targets(const ExperienceStore& store,
                                                      std::span<const PositionExperience> trajectory) const;

  private:
    LearnerConfig config_;
};

} // namespace kadoka::shogi::mine_fox
