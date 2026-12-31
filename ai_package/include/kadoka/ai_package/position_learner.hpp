#pragma once

#include "kadoka/ai_package/experience_store.hpp"
#include "kadoka/ai_package/position_key.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": { "GameOutcome": "終局結果を先手視点で表す" },
  "補足": [ "BlackWin: 先手勝ち", "WhiteWin: 後手勝ち", "Draw: 引き分け" ]
}
*/
enum class GameOutcome : std::uint8_t {
    black_win,
    white_win,
    draw,
};

/*
{
  "責務": { "EpisodeStep": "1手分の局面キーと選ばれた手を保持する" },
  "フィールド": {
    "key": "着手前の局面キー",
    "legal_actions": "その局面の合法手一覧",
    "selected_action": "実際に指された手"
  }
}
*/
struct EpisodeStep {
    PositionKey key;
    std::vector<std::string> legal_actions;
    std::string selected_action;
};

/*
{
  "責務": { "Episode": "1局分の着手列と終局結果を保持する" },
  "フィールド": {
    "steps": "先手番から順に並んだ着手列",
    "outcome": "終局結果（先手視点）"
  },
  "補足": [ "途中経路は局面キーの列としてのみ扱い、学習特徴には使わない" ]
}
*/
struct Episode {
    std::vector<EpisodeStep> steps;
    GameOutcome outcome = GameOutcome::draw;
};

/*
{
  "責務": { "PositionLearner": "局面価値 V(s) と手の価値 Q(s,a) を学習する差し替え可能な境界を定める" },
  "処理": [
    "1局の経験をExperienceStoreへ記録し値を更新する",
    "局面価値と手の価値を読み取る"
  ],
  "補足": [
    "後から関数近似器へ差し替えられるよう、学習器の状態はストア外に持たない",
    "値は手番側の視点で表す"
  ]
}
*/
class PositionLearner {
  public:
    /*
    {
      "責務": { "~PositionLearner": "派生学習器を基底型経由で安全に破棄する" },
      "処理": [ "基底型のデストラクタとして解放を派生型へ委譲する" ],
      "戻り値": []
    }
    */
    virtual ~PositionLearner() = default;

    /*
    {
      "責務": { "learner_id": "学習器の安定した識別名を返す" },
      "処理": [ "派生学習器の識別名を返す" ],
      "戻り値": { "id": "学習器の識別名" }
    }
    */
    [[nodiscard]] virtual std::string_view learner_id() const noexcept = 0;

    /*
    {
      "責務": { "learn_episode": "1局の経験を記録し、局面価値と手の価値を更新する" },
      "処理": [ "派生学習器の更新規則で各手の到達と値を更新する", "学習版番号を1進める" ],
      "引数": {
        "store": "更新対象の経験ストア",
        "episode": "学習に使う1局",
        "source": "経験の出所"
      },
      "戻り値": {},
      "副作用": { "store": "局面統計と学習版番号を更新する" },
      "エラー": { "std::invalid_argument": "着手列が空、または着手が合法手に含まれない" }
    }
    */
    virtual void learn_episode(ExperienceStore& store, const Episode& episode, ExperienceSource source) = 0;

    /*
    {
      "責務": { "value": "局面の期待値 V(s) を返す" },
      "処理": [ "ストアから局面統計を探す", "未知局面なら0を返す" ],
      "引数": { "store": "参照する経験ストア", "key": "局面キー" },
      "戻り値": { "value": "手番側視点の期待値。未知局面は0" }
    }
    */
    [[nodiscard]] virtual double value(const ExperienceStore& store, const PositionKey& key) const = 0;

    /*
    {
      "責務": { "action_value": "局面で手を選んだ場合の期待値 Q(s,a) を返す" },
      "処理": [ "局面と手の統計を探す", "未知なら0を返す" ],
      "引数": { "store": "参照する経験ストア", "key": "局面キー", "action": "USI形式の手" },
      "戻り値": { "value": "手番側視点の期待値。未知の組み合わせは0" }
    }
    */
    [[nodiscard]] virtual double action_value(const ExperienceStore& store, const PositionKey& key,
                                              std::string_view action) const = 0;
};

/*
{
  "責務": { "TabularMonteCarloLearner": "終局結果をモンテカルロ復帰として各局面と手へ平均で還元する表形式の学習器" },
  "フィールド": { "discount_": "終局から遡るごとに掛ける割引率（0以上1以下）" },
  "処理": [
    "各手の到達を記録する",
    "手番側視点の終局値を割引して各手の目標値を作る",
    "標本平均の更新 X += (目標 - X) / N で V(s) と Q(s,a) を更新する"
  ],
  "補足": [ "TD系・n-step は未実装（Issue #504 の残件）" ]
}
*/
class TabularMonteCarloLearner final : public PositionLearner {
  public:
    /*
    {
      "責務": { "TabularMonteCarloLearner": "割引率を指定して表形式学習器を作る" },
      "処理": [ "割引率が0以上1以下か確認する", "割引率を保持する" ],
      "引数": { "discount": "終局から遡る割引率" },
      "戻り値": {},
      "エラー": { "std::invalid_argument": "割引率が0未満、1超、または有限でない" }
    }
    */
    explicit TabularMonteCarloLearner(double discount);

    /*
    {
      "責務": { "learner_id": "学習器の識別名 tabular_monte_carlo を返す" },
      "処理": [ "固定の識別名を返す" ],
      "戻り値": { "id": "tabular_monte_carlo" }
    }
    */
    [[nodiscard]] std::string_view learner_id() const noexcept override;

    /*
    {
      "責務": { "learn_episode": "1局の終局値を各手の到達へ割引して還元する" },
      "処理": [
        "着手列が空でないか確認する",
        "各手を記録し、手番側の目標値を割引して作る",
        "V(s) と Q(s,a) を標本平均で更新する",
        "学習版番号を1進める"
      ],
      "引数": { "store": "更新対象の経験ストア", "episode": "学習に使う1局", "source": "経験の出所" },
      "戻り値": {},
      "副作用": { "store": "局面統計と学習版番号を更新する" },
      "エラー": { "std::invalid_argument": "着手列が空、または着手が合法手に含まれない" }
    }
    */
    void learn_episode(ExperienceStore& store, const Episode& episode, ExperienceSource source) override;

    /*
    {
      "責務": { "value": "局面の期待値 V(s) を返す" },
      "処理": [ "ストアから局面統計を探す", "未知局面なら0を返す" ],
      "引数": { "store": "参照する経験ストア", "key": "局面キー" },
      "戻り値": { "value": "手番側視点の期待値" }
    }
    */
    [[nodiscard]] double value(const ExperienceStore& store, const PositionKey& key) const override;

    /*
    {
      "責務": { "action_value": "局面で手を選んだ場合の期待値 Q(s,a) を返す" },
      "処理": [ "局面と手の統計を探す", "未知なら0を返す" ],
      "引数": { "store": "参照する経験ストア", "key": "局面キー", "action": "USI形式の手" },
      "戻り値": { "value": "手番側視点の期待値" }
    }
    */
    [[nodiscard]] double action_value(const ExperienceStore& store, const PositionKey& key,
                                      std::string_view action) const override;

  private:
    double discount_;
};

} // namespace kadoka::shogi::ai_package
