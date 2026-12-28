#pragma once

#include "kadoka/kotodama_swamp/decision.hpp"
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
    "total_nodes": "推論費用(抽出節点の合計)", "explanation_chars": "短い説明の文字数の合計", "full_trace_chars": "完全 trace の JSON 文字数の合計"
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
};

/*
{
  "責務": "evaluate_bundle: 規則束を同じ局面・同じ節点予算・同じ seed で評価し、説明契約の指標を数える",
  "引数": { "name": "束の名前", "bundle": "規則束", "sfens": "評価する局面(SFEN)", "node_limit": "全束で共通の節点予算", "seed": "共通の seed", "check_fidelity": "反事実の検査まで行うか(費用が大きい)" },
  "戻り値": "指標"
}
*/
[[nodiscard]] BundleMetrics evaluate_bundle(const std::string& name, const RuleBundle& bundle,
                                            const std::vector<std::string>& sfens, std::uint64_t node_limit,
                                            std::uint64_t seed, bool check_fidelity);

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

/*
{
  "責務": "MatchSummary: 2つの規則束を同じ節点予算で対局させた結果（challenger 側から数える）",
  "フィールド": {
    "games": "対局数", "wins": "勝ち", "losses": "負け", "draws": "千日手などの引き分け",
    "unfinished": "手数上限で未決着（得点は0.5だが引き分けと区別する）",
    "score_percent": "勝率（引き分けと未決着は0.5）",
    "elo_difference": "勝率から換算した Elo 差。全勝・全敗は半局分に丸めて有限にする"
  }
}
*/
struct MatchSummary {
    std::size_t games{0};
    std::size_t wins{0};
    std::size_t losses{0};
    std::size_t draws{0};
    std::size_t unfinished{0};
    double score_percent{0.0};
    double elo_difference{0.0};
};

/*
{
  "責務": "play_bundle_match: 開始局面ごとに先後を入れ替えて2つの束を対局させる（Issue #445 の勝率/Elo計測）",
  "処理": "着手は decide、終局と千日手は Core の判定を使う。両者の seed と節点予算は同じ",
  "引数": { "challenger": "挑戦側の束", "champion": "現行の束", "openings": "開始局面（SFEN）", "max_plies": "1局の手数上限", "node_limit": "1手の節点予算", "seed": "種" },
  "戻り値": "集計"
}
*/
[[nodiscard]] MatchSummary play_bundle_match(const RuleBundle& challenger, const RuleBundle& champion,
                                             const std::vector<std::string>& openings, std::size_t max_plies,
                                             std::uint64_t node_limit, std::uint64_t seed);

/*
{
  "責務": "holdout_from_match: 対局集計を昇格判定の入力にする",
  "引数": { "match": "対局集計", "independent": "開始局面が学習・調整に未使用か（呼び出し側が保証する）", "min_games": "最小対局数" },
  "戻り値": "holdout の成績（勝率差は勝率から50を引いた値）"
}
*/
[[nodiscard]] HoldoutResult holdout_from_match(const MatchSummary& match, bool independent, std::size_t min_games);

/*
{
  "責務": "priority_only_choice: grounded の攻撃関係を使わない辞書式優先だけの代替方式で手を選ぶ（比較実験用。実戦には使わない）",
  "処理": "着手ごとに反対の最大優先度が支持の最大優先度以上なら棄却し、残りを支持優先度の降順の辞書式で比べ、同順位は seed 由来の値で決める",
  "引数": { "trace": "論証と候補を持つ trace" },
  "戻り値": "選んだ着手（候補が無ければ空）"
}
*/
[[nodiscard]] std::string priority_only_choice(const DecisionTrace& trace);

/*
{
  "責務": "ResolutionComparison: 論証対立の解決方式2つの比較",
  "フィールド": { "positions": "局面数", "agreed": "選んだ手が一致した数" }
}
*/
struct ResolutionComparison {
    std::size_t positions{0};
    std::size_t agreed{0};
};

/*
{
  "責務": "compare_resolution: 同じ局面・予算・seed で grounded と辞書式優先だけの選択を比べる",
  "引数": { "bundle": "規則束", "sfens": "局面", "node_limit": "節点予算", "seed": "種" },
  "戻り値": "比較結果"
}
*/
[[nodiscard]] ResolutionComparison compare_resolution(const RuleBundle& bundle, const std::vector<std::string>& sfens,
                                                      std::uint64_t node_limit, std::uint64_t seed);

} // namespace kadoka::shogi::kotodama
