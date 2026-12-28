#pragma once

#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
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

/* {
  "責務": "SampledAction: サンプルした候補手1つと、その事前確率・Q値を保持する",
  "フィールド": {
    "action_id": "合法手の識別子。サンプル集合の中で一意",
    "prior": "policyの事前確率。有限かつ0より大きい",
    "q": "探索が与えたQ値。有限"
  }
} */
struct SampledAction {
    std::uint32_t action_id = 0;
    double prior = 0.0;
    double q = 0.0;
};

/* {
  "責務": "ImprovedAction: sampled subset上で改善した方策の確率を1手分保持する",
  "フィールド": {
    "action_id": "合法手の識別子",
    "probability": "改善後の確率。0から1。サンプル集合全体の和は1"
  }
} */
struct ImprovedAction {
    std::uint32_t action_id = 0;
    double probability = 0.0;
};

/* {
  "責務": "sample_action_subset: 事前確率に比例する重みで、重複なしに候補手をサンプルする（Gumbel-top-k）",
  "処理": [
    "1: 合法手と事前確率を検証し、action_id の重複を拒否する",
    "2: 事前確率が0の手を除き、action_id 昇順に並べる",
    "3: 各手に1つ一様乱数を割り当て、log(事前確率) + Gumbel雑音 の大きい順に並べる（同点は action_id 昇順）",
    "4: 上位 min(subset_size, 候補数) 手を取り、action_id 昇順で返す"
  ],
  "引数": [
    "legal_actions: 合法手と事前確率。空は不可",
    "subset_size: サンプルする手数。1以上",
    "seed: 再現用の乱数初期値"
  ],
  "戻り値": "サンプルした action_id の昇順の列。候補が足りなければ全ての正の事前確率の手",
  "エラー": [
    "空の合法手、負または非有限の事前確率、action_id の重複は std::invalid_argument",
    "subset_size が0、事前確率の正の手が1つも無い場合は std::invalid_argument"
  ],
  "副作用": "引数を変更しない。同じ入力と seed なら同じ結果を返す",
  "補足": "Gumbel雑音は一様乱数 u を -log(-log(u)) で作る。u は (0, 1) の値のみを使う。Sampled MuZero の sampled subset の作り方の部品（依存: #221、#210 の探索との接続は未実装）"
} */
[[nodiscard]] std::vector<std::uint32_t> sample_action_subset(std::span<const ActionPrior> legal_actions,
                                                              std::size_t subset_size, std::uint64_t seed);

/* {
  "責務": "improve_sampled_policy: sampled subset上で、事前確率とQ値から改善後の方策を作る",
  "処理": [
    "1: サンプル集合・温度を検証し、action_id の重複を拒否する",
    "2: 各手の logit を log(事前確率) + Q値 / 温度 とする",
    "3: 最大値を引いてから指数を取り、和で割って確率にする"
  ],
  "引数": [
    "sampled: サンプルした候補手、事前確率、Q値。空は不可",
    "temperature: Q値の重みの温度。0より大きい有限値。既定値1.0は仮の値（#222）で、見直しは比較実験で行う"
  ],
  "戻り値": "入力と同じ順序の改善後の確率。確率の和は1",
  "エラー": [
    "空の集合、事前確率が0以下または非有限、Q値が非有限、action_id の重複、温度が不正は std::invalid_argument"
  ],
  "副作用": "引数を変更しない",
  "補足": "探索の訪問回数や価値の正規化は含まない。探索との接続（依存: #210、#221）で決める"
} */
[[nodiscard]] std::vector<ImprovedAction> improve_sampled_policy(std::span<const SampledAction> sampled,
                                                                 double temperature = 1.0); // 仮の値（#222）

/* {
  "責務": "CandidateChild: 探索の子1つを action_id と統計の組で保持する",
  "フィールド": {
    "action_id": "合法手の識別子",
    "stats": "訪問回数・価値の合計・事前確率"
  }
} */
struct CandidateChild {
    std::uint32_t action_id = 0;
    tree_strategy::ChildStats stats{};
};

/* {
  "責務": "select_proposed_child: 探索の子のうち候補集合（提案集合と監査手）だけから次に訪問する手を選ぶ",
  "処理": [
    "1: 子の action_id の重複と、候補集合の手が子に無いことを拒否する",
    "2: 候補集合の子だけを入力順に残す",
    "3: 監査手が未訪問なら監査手を返し、それ以外は探索戦略に選ばせる"
  ],
  "引数": [
    "proposal: propose_actions の結果",
    "children: 合法手ごとの action_id と子の統計。候補集合の手を全て含むこと",
    "strategy: 子を選ぶ探索戦略（UCT、PUCT など）"
  ],
  "戻り値": "選んだ action_id。候補集合が空なら nullopt",
  "エラー": "action_id の重複、候補集合の手の欠落は std::invalid_argument。統計の不正は strategy の例外",
  "副作用": "引数を変更しない",
  "補足": "探索木の展開と backup の繰り返しは呼び出し側が行う（依存: #210）"
} */
[[nodiscard]] std::optional<std::uint32_t> select_proposed_child(const ActionProposal& proposal,
                                                                 std::span<const CandidateChild> children,
                                                                 const tree_strategy::TreeSearchStrategy& strategy);

/* {
  "責務": "ReductionPosition: 候補削減の比較に使う1局面の入力を保持する",
  "フィールド": {
    "game": "集計の単位となるゲーム名。空は不可",
    "legal_actions": "合法手（Tetrisは配置候補）と事前確率",
    "request": "uncertaintyと再現用seed",
    "reference_action": "残るべき手（例: 全合法手を探索した最善手）。無ければ集計しない"
  }
} */
struct ReductionPosition {
    std::string game;
    std::vector<ActionPrior> legal_actions;
    ProposalRequest request{};
    std::optional<std::uint32_t> reference_action;
};

/* {
  "責務": "ReductionSummary: 1ゲーム分の候補削減の集計を保持する",
  "フィールド": {
    "game": "ゲーム名",
    "positions": "局面数",
    "legal_total": "合法手数の合計",
    "evaluated_total": "評価手数（提案と監査手）の合計",
    "mean_reduction_ratio": "局面ごとの 評価手数 / 合法手数 の平均。小さいほど削減している",
    "expanded_positions": "候補集合を拡張した局面数",
    "audited_positions": "監査手があった局面数",
    "reference_positions": "参照手がある局面数",
    "reference_proposed": "参照手が提案集合に残った局面数",
    "reference_audited": "参照手が監査手として残った局面数"
  }
} */
struct ReductionSummary {
    std::string game;
    std::size_t positions = 0;
    std::size_t legal_total = 0;
    std::size_t evaluated_total = 0;
    double mean_reduction_ratio = 0.0;
    std::size_t expanded_positions = 0;
    std::size_t audited_positions = 0;
    std::size_t reference_positions = 0;
    std::size_t reference_proposed = 0;
    std::size_t reference_audited = 0;
};

/* {
  "責務": "compare_candidate_reduction: 局面の列に候補提案を適用し、ゲームごとの削減率と参照手の残り方を集計する",
  "処理": [
    "1: 局面ごとに propose_actions を呼ぶ",
    "2: ゲーム名ごとに局面数、合法手数、評価手数、削減率、拡張数、監査数、参照手の数を足す",
    "3: 削減率を局面平均にして、ゲーム名の昇順で返す"
  ],
  "引数": [
    "positions: ゲーム名、合法手と事前確率、uncertainty、seed、任意の参照手。空なら空の結果",
    "policy: 全局面に使う提案の設定"
  ],
  "戻り値": "ゲームごとの集計",
  "エラー": "空のゲーム名、合法手に無い参照手、propose_actions が拒否する入力は std::invalid_argument",
  "副作用": "引数を変更しない"
} */
[[nodiscard]] std::vector<ReductionSummary> compare_candidate_reduction(std::span<const ReductionPosition> positions,
                                                                        const ProposalPolicy& policy = {});

} /* namespace kadoka::proposal */
