#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::game_discovery {

/* {
  "責務": {"ComputeCategory": "Total Compute を構成する計算の種類を表す"},
  "補足": ["RuleDiscovery, ActionProposal, LegalityInference, TransitionInference, StrategyEvaluation, Search, LearningUpdate の7種"]
} */
enum class ComputeCategory : std::uint8_t {
    RuleDiscovery,
    ActionProposal,
    LegalityInference,
    TransitionInference,
    StrategyEvaluation,
    Search,
    LearningUpdate,
};

/* {
  "責務": {"to_string": "計算の種類を識別名へ変換する"},
  "処理": ["種類に対応する識別名を返す"],
  "引数": {"category": "計算の種類"},
  "戻り値": {"name": "識別名。文字列の寿命は静的領域"}
} */
[[nodiscard]] std::string_view to_string(ComputeCategory category) noexcept;

/* {
  "責務": {"DiscoveryMilestone": "最初に到達した節目と、その時点の相互作用数・計算量を保持する"},
  "フィールド": {
    "name": "節目の名前（例: first_legal_competence）",
    "interactions": "到達時の相互作用数",
    "total_compute": "到達時のTotal Compute"
  },
  "補足": ["first legal competence や first win の計算量比較に使う"]
} */
struct DiscoveryMilestone {
    std::string name;
    std::uint64_t interactions = 0;
    double total_compute = 0.0;
};

/* {
  "責務": {"DiscoveryCostLedger": "相互作用数と計算種別ごとの計算量、節目を記録する"},
  "フィールド": {
    "interactions": "環境との相互作用の総数",
    "compute_units": "計算種別ごとの計算量（抽象単位。ノード数・時間などは利用側が統一する）",
    "milestones": "各節目の最初の到達記録"
  },
  "処理": ["相互作用と計算量を加算する", "節目の初到達だけを記録する", "割合と合計を求める"],
  "補足": ["単位は利用側の責任で統一する。通常AIとの比較では、この不利を隠さない"]
} */
class DiscoveryCostLedger {
  public:
    /* {
      "責務": {"add_interaction": "環境との相互作用を加算する"},
      "処理": ["指定数を相互作用の総数へ加える"],
      "引数": {"count": "加算する相互作用数"},
      "戻り値": {},
      "副作用": {"interactions": "加算される"}
    } */
    void add_interaction(std::uint64_t count = 1) noexcept;

    /* {
      "責務": {"add_compute": "計算種別の計算量を加算する"},
      "処理": ["単位が有限で0以上か検証する", "該当する種別へ加える"],
      "引数": {
        "category": "計算の種類",
        "units": "加算する計算量（抽象単位、0以上）"
      },
      "戻り値": {},
      "副作用": {"compute_units": "該当種別の計算量が増える"},
      "エラー": {"std::invalid_argument": "非有限値または負の計算量"}
    } */
    void add_compute(ComputeCategory category, double units);

    /* {
      "責務": {"mark_milestone": "節目に初めて到達した時点の記録を残す"},
      "処理": ["同じ名前の節目が既にあれば何もしない", "なければ現在の相互作用数とTotal Computeを記録する"],
      "引数": {"name": "節目の名前"},
      "戻り値": {"recorded": "今回新たに記録すればtrue"},
      "副作用": {"milestones": "初到達なら1件増える"}
    } */
    bool mark_milestone(const std::string& name);

    /* {
      "責務": {"interactions": "環境との相互作用の総数を返す"},
      "処理": ["保存している総数を返す"],
      "引数": {},
      "戻り値": {"count": "相互作用の総数"}
    } */
    [[nodiscard]] std::uint64_t interactions() const noexcept;

    /* {
      "責務": {"compute_units": "計算種別の計算量を返す"},
      "処理": ["該当種別の累計を返す"],
      "引数": {"category": "計算の種類"},
      "戻り値": {"units": "累計の計算量"}
    } */
    [[nodiscard]] double compute_units(ComputeCategory category) const noexcept;

    /* {
      "責務": {"total_compute": "全種別の計算量の合計を返す"},
      "処理": ["全種別の累計を加算する"],
      "引数": {},
      "戻り値": {"total": "Total Compute"}
    } */
    [[nodiscard]] double total_compute() const noexcept;

    /* {
      "責務": {"rule_discovery_share": "Total Compute に占めるRule Discovery Costの割合を返す"},
      "処理": ["合計が0なら0を返す", "Rule Discoveryの累計を合計で割る"],
      "引数": {},
      "戻り値": {"share": "0から1の割合"}
    } */
    [[nodiscard]] double rule_discovery_share() const noexcept;

    /* {
      "責務": {"milestones": "記録済みの節目を記録順に返す"},
      "処理": ["内部の配列への参照を返す"],
      "引数": {},
      "戻り値": {"milestones": "節目の一覧"}
    } */
    [[nodiscard]] const std::vector<DiscoveryMilestone>& milestones() const noexcept;

  private:
    std::uint64_t interactions_ = 0;
    std::array<double, 7> compute_units_{};
    std::vector<DiscoveryMilestone> milestones_;
};

/* {
  "責務": {"DiscoveryFailure": "Rule Discovery の失敗の分類（failure taxonomy）を表す"},
  "補足": ["識別名は設計書 GAME_DISCOVERY_V1 の失敗分類表と一致させる"]
} */
enum class DiscoveryFailure : std::uint8_t {
    RuleHallucination,
    IllegalConfidence,
    RuleUnderexploration,
    RuleOverexploration,
    StrategyBeforeRules,
    RulesWithoutStrategy,
    CatastrophicRulePersistence,
    SpuriousRule,
    RewardMisidentification,
    TerminalRuleFailure,
    ActionSpaceCollapse,
    ComputeDrownedByDiscovery,
    TransferNegative,
    VariantAdaptationFailure,
};

/* {
  "責務": {"to_string": "失敗分類を識別名（大文字のスネークケース）へ変換する"},
  "処理": ["分類に対応する識別名を返す"],
  "引数": {"failure": "失敗分類"},
  "戻り値": {"name": "識別名。文字列の寿命は静的領域"}
} */
[[nodiscard]] std::string_view to_string(DiscoveryFailure failure) noexcept;

/* {
  "責務": {"all_discovery_failures": "全失敗分類を定義順に返す"},
  "処理": ["14件の固定配列を返す"],
  "引数": {},
  "戻り値": {"failures": "全失敗分類の配列"}
} */
[[nodiscard]] const std::array<DiscoveryFailure, 14>& all_discovery_failures() noexcept;

} // namespace kadoka::game_discovery
