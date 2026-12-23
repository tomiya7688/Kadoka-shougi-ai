#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::proposal {

/* {
  "責務": "ActionPrior: 合法手1つと、policyが与えた事前確率を保持する",
  "フィールド": {
    "action_id": "合法手の識別子。同じ局面の合法手の中で一意",
    "prior": "policyの事前確率。有限かつ0以上"
  }
} */
struct ActionPrior {
    std::uint32_t action_id = 0;
    double prior = 0.0;
};

/* {
  "責務": "ProposalPolicy: 提案数・候補集合の拡張条件・監査確率を設定する",
  "フィールド": {
    "base_size": "通常時の提案数。1以上",
    "expanded_size": "不確実性が高い時の提案数。base_size以上。合法手数を超える分は合法手数で止める",
    "uncertainty_threshold": "uncertaintyがこの値以上なら候補集合を拡張する。0から1",
    "audit_probability": "提案外から1手を監査対象に加える確率。0から1"
  },
  "補足": "既定値の根拠と見直し条件は doc/ai/ACTION_PROPOSAL_V1.md の既定値の節に書く。対局での比較（依存: #221、#210）で見直す"
} */
struct ProposalPolicy {
    std::size_t base_size = 8;
    std::size_t expanded_size = 24;
    double uncertainty_threshold = 0.5;
    double audit_probability = 0.1;
};

/* {
  "責務": "ProposalRequest: 不確実性と再現用seedを名前付きで指定し、引数の取り違えを防ぐ",
  "フィールド": {
    "uncertainty": "局面の不確実性。0から1。ConfidenceResult::uncertainty をそのまま渡せる",
    "seed": "監査の抽選に使う再現用の乱数初期値"
  }
} */
struct ProposalRequest {
    double uncertainty = 0.0;
    std::uint64_t seed = 0;
};

/* {
  "責務": "ActionProposal: 評価する候補集合、提案外の監査手、拡張の有無を保持する",
  "フィールド": {
    "proposed": "事前確率の高い順（同点は action_id 昇順）に並べた提案集合",
    "audited": "提案外から選ばれた監査手。監査されなければ無し",
    "legal_count": "局面の合法手数",
    "expanded": "uncertaintyが閾値以上で候補集合を拡張したか"
  },
  "補足": "探索が重点評価するのは proposed と audited の和。提案外は監査手以外を評価しない"
} */
struct ActionProposal {
    std::vector<std::uint32_t> proposed;
    std::optional<std::uint32_t> audited;
    std::size_t legal_count = 0;
    bool expanded = false;

    /* {
      "責務": "evaluation_size: 探索が評価する手の数（提案集合と監査手の和）を返す",
      "処理": ["1: proposed の要素数を数える", "2: 監査手があれば1を加える"],
      "引数": [],
      "戻り値": "評価する手の数",
      "副作用": "なし"
    } */
    [[nodiscard]] std::size_t evaluation_size() const noexcept;

    /* {
      "責務": "reduction_ratio: 合法手数に対する評価手数の割合を返す（候補削減の比較用）",
      "処理": ["1: 合法手数が0なら0を返す", "2: 評価手数を合法手数で割る"],
      "引数": [],
      "戻り値": "0から1の割合。小さいほど候補を削減している",
      "副作用": "なし"
    } */
    [[nodiscard]] double reduction_ratio() const noexcept;
};

/* {
  "責務": "propose_actions: policyの事前確率から候補集合を選び、提案外の1手を確率的に監査対象へ加える",
  "処理": [
    "1: 設定・不確実性・合法手を検証し、action_id の重複を拒否する",
    "2: 事前確率の高い順（同点は action_id 昇順）に並べる",
    "3: uncertaintyが閾値以上なら expanded_size、未満なら base_size を提案数にし、合法手数で止める",
    "4: seed固定の乱数で監査確率を判定し、成立かつ提案外があれば提案外から一様に1手を選ぶ"
  ],
  "引数": [
    "legal_actions: 合法手と事前確率。空は不可",
    "request: uncertaintyと再現用seed",
    "policy: 提案数・拡張条件・監査確率"
  ],
  "戻り値": "提案集合、監査手、合法手数、拡張の有無",
  "エラー": [
    "空の合法手、負または非有限の事前確率、action_id の重複は std::invalid_argument",
    "提案数が0、expanded_size が base_size 未満、確率や不確実性が0から1の外は std::invalid_argument"
  ],
  "副作用": "引数を変更しない。同じ入力と seed なら同じ結果を返す"
} */
[[nodiscard]] ActionProposal propose_actions(std::span<const ActionPrior> legal_actions, const ProposalRequest& request,
                                             const ProposalPolicy& policy = {});

} /* namespace kadoka::proposal */
