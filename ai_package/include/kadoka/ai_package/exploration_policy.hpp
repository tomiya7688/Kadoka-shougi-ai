#pragma once

#include "kadoka/ai_package/experience_store.hpp"
#include "kadoka/ai_package/position_key.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": { "ExplorationKind": "手の選び方の方式を表す" },
  "補足": [
    "exploit: 期待値が最大の手を選ぶ",
    "epsilon_greedy: 確率 epsilon で一様ランダムに選び、それ以外は最大の手",
    "ucb: Q(s,a) + c * sqrt(ln(N(s)+1) / (N(s,a)+1)) が最大の手"
  ]
}
*/
enum class ExplorationKind : std::uint8_t {
    exploit,
    epsilon_greedy,
    ucb,
};

/*
{
  "責務": { "ExplorationConfig": "探索方式と乱数の設定を保持する" },
  "フィールド": {
    "kind": "探索方式",
    "epsilon": "epsilon-greedy の探索率（0以上1以下）",
    "ucb_c": "UCB の探索項の係数（0以上の有限値）",
    "seed": "乱数の種。同じ種なら同じ選択列になる"
  }
}
*/
struct ExplorationConfig {
    ExplorationKind kind = ExplorationKind::exploit;
    double epsilon = 0.1;
    double ucb_c = 1.4;
    std::uint64_t seed = 1;
};

/*
{
  "責務": { "CandidateTrace": "1候補手の評価内訳を記録する（固有trace）" },
  "フィールド": {
    "action": "USI形式の候補手",
    "visit_count": "N(s,a)",
    "q_value": "Q(s,a)",
    "uncertainty": "不確実性 1 / sqrt(N(s,a)+1)",
    "exploration_bonus": "UCBの探索項（UCB以外は0）"
  }
}
*/
struct CandidateTrace {
    std::string action;
    std::uint64_t visit_count = 0;
    double q_value = 0.0;
    double uncertainty = 1.0;
    double exploration_bonus = 0.0;
};

/*
{
  "責務": { "SelectionTrace": "1回の手選択の根拠を記録する（固有trace）" },
  "フィールド": {
    "position_key": "選択時の局面キー",
    "candidates": "合法手ごとの評価内訳（合法手一覧の順）",
    "selected_action": "選ばれた手",
    "selection_reason": "exploit または explore",
    "learning_version": "選択時点の学習版番号（チェックポイント版）",
    "visit_count": "選択時点の局面到達数 N(s)"
  },
  "補足": [ "explore は、選ばれた手が期待値最大の手と異なる場合" ]
}
*/
struct SelectionTrace {
    std::string position_key;
    std::vector<CandidateTrace> candidates;
    std::string selected_action;
    std::string selection_reason;
    std::uint64_t learning_version = 0;
    std::uint64_t visit_count = 0;
};

/*
{
  "責務": { "ExplorationPolicy": "合法手だけから、設定された方式で1手を選び根拠を残す" },
  "フィールド": {
    "config_": "探索方式と係数",
    "rng_state_": "決定的な乱数生成器（splitmix64）の状態"
  },
  "処理": [
    "合法手の評価内訳を集める（未知局面は全手N=0、Q=0）",
    "方式に従って合法手の中から1手を選ぶ",
    "選択理由を exploit / explore で記録する"
  ],
  "補足": [ "乱数は標準ライブラリの分布を使わず自前で変換するため、処理系が違っても同じ種で同じ結果になる" ]
}
*/
class ExplorationPolicy {
  public:
    /*
    {
      "責務": { "ExplorationPolicy": "設定を検証して探索方針を作る" },
      "処理": [ "epsilonが0以上1以下か確認する", "ucb_cが0以上の有限値か確認する", "乱数の状態を種から初期化する" ],
      "引数": { "config": "探索方式と係数" },
      "戻り値": {},
      "エラー": { "std::invalid_argument": "epsilonまたはucb_cが範囲外" }
    }
    */
    explicit ExplorationPolicy(ExplorationConfig config);

    /*
    {
      "責務": { "select": "合法手の中から1手を選び、その根拠を返す" },
      "処理": [
        "合法手が空でなく重複が無いか確認する",
        "学習器の値を使わず、ストアの統計から各候補の内訳を作る",
        "方式に従って選ぶ（epsilon-greedy は確率で一様ランダムに選ぶ）",
        "期待値最大の手と異なれば explore とする"
      ],
      "引数": {
        "store": "参照する経験ストア",
        "key": "現在局面のキー",
        "legal_actions": "現在局面の合法手一覧"
      },
      "戻り値": { "trace": "選択結果と評価内訳" },
      "副作用": { "rng_state_": "乱数を使う方式では乱数の状態が進む" },
      "エラー": { "std::invalid_argument": "合法手が空、または重複がある" }
    }
    */
    [[nodiscard]] SelectionTrace select(const ExperienceStore& store, const PositionKey& key,
                                        const std::vector<std::string>& legal_actions);

  private:
    /*
    {
      "責務": { "next_unit": "[0, 1) の一様な実数を次の乱数から作る" },
      "処理": [ "splitmix64で状態を進める", "上位53bitを2^-53倍する" ],
      "戻り値": { "value": "[0, 1) の実数" }
    }
    */
    double next_unit();

    ExplorationConfig config_;
    std::uint64_t rng_state_;
};

} // namespace kadoka::shogi::ai_package
