#pragma once

#include "kadoka/kotodama_swamp/decision.hpp"
#include "kadoka/kotodama_swamp/learning.hpp"
#include "kadoka/kotodama_swamp/logic.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::kotodama {

/*
{
  "責務": "BundleMetrics: 規則束を同じ予算で評価した指標",
  "フィールド": {
    "name": "束の名前", "positions": "評価した局面数", "legal_selected": "選んだ手が合法だった数", "no_move": "手を返さなかった数",
    "trace_missing": "候補の判定・理由が欠けた trace の数", "replay_mismatch": "独立 replay checker で不一致だった数",
    "unverified_assertions": "未確認の論証を成立と断定した数", "unresolved": "未確定(contested か fallback)で決めた数",
    "fidelity_violations": "反事実で説明の忠実性に違反した数", "rule_count": "活性規則数(多いほど良いとは扱わない)",
    "total_nodes": "推論費用(抽出節点の合計)", "selected": "局面ごとに選んだ手(方式間の差を数える。手が無ければ空)", "explanation_chars": "短い説明の文字数の合計", "full_trace_chars": "完全 trace の JSON 文字数の合計"
  }
}
*/
struct BundleMetrics {
    std::string name;
    std::size_t positions{0};
    std::size_t legal_selected{0};
    std::size_t no_move{0};
    std::size_t trace_missing{0};
    std::size_t replay_mismatch{0};
    std::size_t unverified_assertions{0};
    std::size_t unresolved{0};
    std::size_t fidelity_violations{0};
    std::size_t rule_count{0};
    std::uint64_t total_nodes{0};
    std::size_t explanation_chars{0};
    std::size_t full_trace_chars{0};
    std::vector<std::string> selected;
};

/*
{
  "責務": "evaluate_bundle: 規則束を同じ局面・同じ節点予算・同じ seed で評価し、説明契約の指標を数える",
  "引数": { "name": "束の名前", "bundle": "規則束", "sfens": "評価する局面(SFEN)", "node_limit": "全束で共通の節点予算", "seed": "共通の seed", "check_fidelity": "反事実の検査まで行うか(費用が大きい)", "conflict": "対立の解き方" },
  "戻り値": "指標"
}
*/
[[nodiscard]] BundleMetrics evaluate_bundle(const std::string& name, const RuleBundle& bundle,
                                            const std::vector<std::string>& sfens, std::uint64_t node_limit,
                                            std::uint64_t seed, bool check_fidelity,
                                            ConflictPolicy conflict = ConflictPolicy::Grounded);

/*
{
  "責務": "ComparisonVariant: 同予算で比較する1方式(規則束と対立の解き方)",
  "フィールド": { "name": "方式名", "bundle": "規則束", "conflict": "対立の解き方" }
}
*/
struct ComparisonVariant {
    std::string name;
    RuleBundle bundle;
    ConflictPolicy conflict{ConflictPolicy::Grounded};
};

/*
{
  "責務": "make_comparison_variants: Issue #445 の比較対象を作る",
  "処理": "fixed(固定規則)、composed(安全な王手と安全な成りの合成規則を追加)、ilp(採用された学習規則を追加)、no_exception(例外を外した対照)、lexicographic(固定規則を辞書式の陣営比較で解く)の順に並べる",
  "引数": { "base": "固定規則束(R040_safe_check と R030_safe_promotion を含む)", "learned": "learn_rules の記録(adopted だけを使う)" },
  "戻り値": "5方式。版名は base の版名に方式名を足す",
  "エラー": "合成元の規則が無い、または学習規則の ID が重複する場合は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<ComparisonVariant> make_comparison_variants(const RuleBundle& base,
                                                                      const std::vector<RuleRecord>& learned);

/*
{
  "責務": "compare_variants: 全方式を同じ局面・節点予算・seed で評価する",
  "引数": { "variants": "方式", "sfens": "局面", "node_limit": "共通の節点予算", "seed": "共通の seed", "check_fidelity": "反事実の検査を行うか" },
  "戻り値": "方式と同じ順の指標"
}
*/
[[nodiscard]] std::vector<BundleMetrics> compare_variants(const std::vector<ComparisonVariant>& variants,
                                                          const std::vector<std::string>& sfens,
                                                          std::uint64_t node_limit, std::uint64_t seed,
                                                          bool check_fidelity);

/*
{
  "責務": "comparison_to_text: 比較結果を1方式1行の表にする",
  "引数": { "results": "compare_variants の結果(先頭が基準)" },
  "戻り値": "名前・規則数・節点・未確定・replay不一致・忠実性違反・説明文字数・基準と違う手の数を空白区切りで並べた表"
}
*/
[[nodiscard]] std::string comparison_to_text(const std::vector<BundleMetrics>& results);

/*
{
  "責務": "HoldoutResult: 独立 holdout での対局成績(リーグ側が計測して渡す)",
  "フィールド": { "independent": "学習・調整に使っていない対局系列か", "games": "対局数", "score_delta_percent": "現行 Champion との勝率差(百分率ポイント。正で改善)", "min_games": "判定に必要な最小対局数" }
}
*/
struct HoldoutResult {
    bool independent{false};
    std::size_t games{0};
    double score_delta_percent{0.0};
    std::size_t min_games{0};
};

/*
{
  "責務": "PromotionDecision: Champion 昇格の可否と理由",
  "フィールド": { "allowed": "昇格できるか", "reasons": "昇格できない理由(許可時は空)" }
}
*/
struct PromotionDecision {
    bool allowed{false};
    std::vector<std::string> reasons;
};

/*
{
  "責務": "decide_promotion: 説明契約と独立 holdout の両方を満たす束だけを昇格可とする",
  "処理": "合法性・trace 欠落・replay 不一致・未確認の断定・忠実性違反がすべて 0 であり、独立 holdout で対局数が足り、勝率差が正であることを要求する。規則数の増加は成功とみなさない",
  "引数": { "metrics": "束の指標", "holdout": "holdout の成績" },
  "戻り値": "昇格の可否と理由"
}
*/
[[nodiscard]] PromotionDecision decide_promotion(const BundleMetrics& metrics, const HoldoutResult& holdout);

} // namespace kadoka::shogi::kotodama
