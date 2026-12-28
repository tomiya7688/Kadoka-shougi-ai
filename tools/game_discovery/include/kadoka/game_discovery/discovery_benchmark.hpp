#pragma once

#include "kadoka/game_discovery/discovery_episode.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::game_discovery {

/* {
  "責務": {"LegalityScore": "合法性予測の適合率と再現率を保持する"},
  "フィールド": {
    "precision": "合法と予測したうち合法だった割合。合法予測が無ければ空",
    "recall": "合法だったうち合法と予測した割合。合法が無ければ空"
  }
} */
struct LegalityScore {
    std::optional<double> precision;
    std::optional<double> recall;
};

/* {
  "責務": {"legality_score": "dataset の記録から適合率と再現率を求める"},
  "処理": ["予測と実際の両方がある記録だけを数える"],
  "引数": {"records": "記録"},
  "戻り値": {"score": "適合率と再現率"},
  "補足": ["試した行動だけの値は偏る。比較には固定した探査集合の記録を渡す"]
} */
[[nodiscard]] LegalityScore legality_score(const std::vector<DiscoveryRecord>& records);

/* {
  "責務": {"LearnerOrigin": "規則学習器の出発点（未学習・事前学習・別ゲームから移植）を表す"}
} */
enum class LearnerOrigin : std::uint8_t { Scratch, Pretrained, Transferred };

/* {
  "責務": {"BenchmarkRow": "cross-game 比較の1行。#323 の表示へ渡す値を保持する"},
  "フィールド": {
    "agent_id": "AIの識別子", "game_id": "ゲームと変種の識別子", "level": "知識段階", "origin": "学習器の出発点",
    "interactions": "相互作用数", "illegal_attempts": "違法な提案の数", "total_reward": "報酬の合計",
    "legality": "適合率と再現率", "total_compute": "Total Compute", "rule_discovery_share": "Rule Discovery の割合",
    "first_legal_interactions": "最初の合法手までの相互作用数", "first_win_interactions": "初勝利までの相互作用数"
  }
} */
struct BenchmarkRow {
    std::string agent_id;
    std::string game_id;
    RuleKnowledgeLevel level = RuleKnowledgeLevel::R0;
    LearnerOrigin origin = LearnerOrigin::Scratch;
    std::uint64_t interactions = 0;
    std::uint64_t illegal_attempts = 0;
    double total_reward = 0.0;
    LegalityScore legality;
    double total_compute = 0.0;
    double rule_discovery_share = 0.0;
    std::optional<std::uint64_t> first_legal_interactions;
    std::optional<std::uint64_t> first_win_interactions;
};

/* {
  "責務": {"make_benchmark_row": "エピソードの結果と台帳から比較の1行を作る"},
  "処理": ["結果の値を写す", "台帳の費用と節目を写す"],
  "引数": {"agent_id": "AI", "game_id": "ゲーム", "level": "知識段階", "origin": "出発点", "result": "結果", "ledger": "このエピソードの台帳"},
  "戻り値": {"row": "比較の1行"},
  "エラー": {"std::invalid_argument": "agent_id か game_id が空"}
} */
[[nodiscard]] BenchmarkRow make_benchmark_row(std::string agent_id, std::string game_id, RuleKnowledgeLevel level,
                                              LearnerOrigin origin, const EpisodeResult& result,
                                              const DiscoveryCostLedger& ledger);

/* {
  "責務": {"missing_full_rules_controls": "全ルールを与えた対照（R0）が無い AI とゲームの組を列挙する"},
  "処理": ["組ごとに R0 の行があるか調べる"],
  "引数": {"rows": "比較の行"},
  "戻り値": {"missing": "agent_id/game_id の一覧（辞書順、重複なし）。空なら比較してよい"}
} */
[[nodiscard]] std::vector<std::string> missing_full_rules_controls(const std::vector<BenchmarkRow>& rows);

} // namespace kadoka::game_discovery
