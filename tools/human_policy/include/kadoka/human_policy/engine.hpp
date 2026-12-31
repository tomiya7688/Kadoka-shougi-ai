#pragma once

// {
//   "責務": "学習済みの Lv別 Human Policy を対局へ参加させる Engine と競技個体の登録を提供する（Issue #361）"
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/human_policy/policy.hpp"

#include <memory>

namespace kadoka::human_policy {

/* {
  "責務": { "MoveChoice": "方策の分布から着手を決める方式" },
  "フィールド": {
    "argmax": "確率が最大の手（同点は合法手の列挙順で先の手）",
    "temperature": "温度付きの分布から抽選する",
    "top_k": "logit の上位k手だけを残し、温度付きの分布から抽選する"
  }
} */
enum class MoveChoice { argmax, temperature, top_k };

/* {
  "責務": { "HumanEngineConfig": "着手の方式と抽選の設定" },
  "フィールド": {
    "choice": "着手の方式",
    "temperature": "抽選の温度（argmax では使わない）。1は学習した分布のまま",
    "top_k": "top_k で残す手の数（他の方式では使わない）",
    "seed": "抽選の seed（argmax では使わない）"
  }
} */
struct HumanEngineConfig {
    MoveChoice choice = MoveChoice::temperature;
    double temperature = 1.0;
    std::size_t top_k = 5; // 仮の値。研究用プリセットで決める (#361)
    std::uint64_t seed = 0;
};

/* {
  "責務": { "HumanPolicyEngine": "1つの帯の checkpoint で1手ずつ指す（探索しない）" },
  "フィールド": {
    "policy_": "帯の方策", "config_": "着手の方式", "selector_": "抽選器（乱数の状態を対局中に持ち続ける）"
  }
} */
class HumanPolicyEngine final : public shogi::Engine {
  public:
    /* {
      "責務": { "HumanPolicyEngine": "方策と着手方式から Engine を作る" },
      "引数": { "policy": "学習または復元した方策", "config": "着手の方式" },
      "エラー": { "std::invalid_argument": "温度が0以下か非有限、または top_k で k が0の場合" }
    } */
    HumanPolicyEngine(HumanPolicy policy, const HumanEngineConfig& config);

    /* {
      "責務": { "name": "表示名を返す" },
      "戻り値": { "name": "shougi_man_lv1〜shougi_man_lv4" }
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": { "search": "現在の局面の合法手から、設定の方式で1手を選ぶ" },
      "処理": [ "合法手が無ければ投了を返す", "方策の logit を方式に従って選ぶ" ],
      "引数": { "position": "局面", "limits": "推論は1回なので使わない" },
      "戻り値": { "result": "選んだ手。nodes は合法手の数、info は版と選んだ手の確率" },
      "副作用": "抽選する方式では乱数の状態が進む"
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    HumanPolicy policy_;
    HumanEngineConfig config_;
    std::unique_ptr<move_selector::MoveSelector> selector_;
};

/* {
  "責務": { "make_human_policy_participant": "checkpoint と着手方式から競技個体を作る" },
  "処理": [
    "model_id は Pure Preset の ID、model_version は学習データの版にする",
    "checkpoint と結果に影響する着手設定を search_config_hash に含める"
  ],
  "引数": { "policy": "方策", "config": "着手の方式" },
  "戻り値": { "participant": "ID を設定した個体" },
  "エラー": { "std::invalid_argument": "着手の設定が不正な場合" }
} */
best::Participant make_human_policy_participant(const HumanPolicy& policy, const HumanEngineConfig& config);

} // namespace kadoka::human_policy
