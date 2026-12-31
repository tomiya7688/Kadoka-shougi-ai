#pragma once

#include "kadoka/game_discovery/discovery_episode.hpp"

#include <cstdint>
#include <functional>
#include <memory>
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
    "first_legal_interactions": "最初の合法手までの相互作用数", "first_win_interactions": "初勝利までの相互作用数",
    "rule_accuracy": "固定した探査集合の正解率。未測定なら空。利用側が probe_accuracy で設定する",
    "mean_confidence": "合法性を予測した記録の確信度の平均。予測が無ければ空",
    "transfer_gain": "移植の利得。未測定なら空。利用側が transfer_gain で設定する"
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
    std::optional<double> rule_accuracy;
    std::optional<double> mean_confidence;
    std::optional<double> transfer_gain;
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

/* {
  "責務": {"RuleProbe": "正解が分かっている探査の1件を表す。評価側だけが持ち、学習器には渡さない"},
  "フィールド": {"state_key": "局面の識別名", "action": "行動の識別名", "legal": "正しい合法性"}
} */
struct RuleProbe {
    std::string state_key;
    std::string action;
    bool legal = false;
};

/* {
  "責務": {"probe_accuracy": "固定した探査集合で規則モデルの合法性の正解率を求める"},
  "処理": ["事後の合法確率0.5以上を合法の予測とし、正解の割合を返す", "モデルは更新しない"],
  "引数": {"rules": "規則モデル", "probes": "探査集合"},
  "戻り値": {"accuracy": "0以上1以下の正解率"},
  "エラー": {"std::invalid_argument": "探査集合が空"}
} */
[[nodiscard]] double probe_accuracy(const IRuleModel& rules, const std::vector<RuleProbe>& probes);

/* {
  "責務": {"VariantPoint": "変種の適応曲線の1点を保持する"},
  "フィールド": {"interactions": "変更後の累計の相互作用数", "accuracy": "その時点の探査の正解率"}
} */
struct VariantPoint {
    std::uint64_t interactions = 0;
    double accuracy = 0.0;
};

/* {
  "責務": {"VariantAdaptation": "ルール変更後の適応の測定結果を保持する"},
  "フィールド": {
    "curve": "先頭は変更直後（相互作用0）、以後は1エピソードごとの点",
    "recovery_interactions": "正解率が閾値へ最初に達した時の相互作用数。達しなければ空",
    "failure": "達しない時の失敗分類。一度も正解率が上がらなければ CATASTROPHIC_RULE_PERSISTENCE、上がったが届かなければ VARIANT_ADAPTATION_FAILURE"
  }
} */
struct VariantAdaptation {
    std::vector<VariantPoint> curve;
    std::optional<std::uint64_t> recovery_interactions;
    std::optional<DiscoveryFailure> failure;
};

/* {
  "責務": {"run_variant_adaptation": "旧ルールを学んだモデルを変更後の環境で動かし、適応曲線を測る"},
  "処理": [
    "1: 変更直後の正解率を記録する",
    "2: 環境を作り直しながらエピソードを実行し、各回の後に正解率を記録する",
    "3: 閾値へ達するか、エピソード数の上限か、相互作用が進まなくなれば終える",
    "4: 達しなければ失敗分類を付ける"
  ],
  "引数": {
    "make_environment": "変更後の環境を新しく作る関数", "rules": "旧ルールを学んだ規則モデル", "strategy": "戦略",
    "options": "エピソードの実行条件", "probes": "変更後の正解の探査集合", "max_episodes": "エピソード数の上限",
    "threshold": "回復とみなす正解率。通常は kRecoveryThreshold を渡す", "ledger": "費用の台帳"
  },
  "戻り値": {"adaptation": "曲線、回復までの相互作用数、失敗分類"},
  "エラー": {"std::invalid_argument": "環境が無い、上限が0、閾値が0超1以下でない、探査集合が空"}
} */
[[nodiscard]] VariantAdaptation
run_variant_adaptation(const std::function<std::unique_ptr<IDiscoveryEnvironment>()>& make_environment,
                       IRuleModel& rules, IStrategy& strategy, const EpisodeOptions& options,
                       const std::vector<RuleProbe>& probes, std::uint64_t max_episodes, double threshold,
                       DiscoveryCostLedger& ledger);

/* {
  "責務": {"transfer_gain": "同じ到達目標までの相互作用数から、移植による節約の割合を求める"},
  "処理": ["1 - transferred / scratch を返す"],
  "引数": {"scratch": "未学習の学習器が目標へ達した相互作用数", "transferred": "移植した学習器の相互作用数"},
  "戻り値": {"gain": "正なら節約、負なら TRANSFER_NEGATIVE。どちらかが未到達か scratch が0なら空"}
} */
[[nodiscard]] std::optional<double> transfer_gain(std::optional<std::uint64_t> scratch,
                                                  std::optional<std::uint64_t> transferred) noexcept;

/* {
  "責務": {"to_json_line": "比較の1行を #323 の表示が読む1行の JSON にする"},
  "処理": ["固定の順でキーを並べる", "空の値は null にする", "文字列は JSON の規則でエスケープする"],
  "引数": {"row": "比較の行"},
  "戻り値": {"json": "改行を含まない JSON オブジェクト"},
  "エラー": {"std::invalid_argument": "数値が有限でない"}
} */
[[nodiscard]] std::string to_json_line(const BenchmarkRow& row);

} // namespace kadoka::game_discovery
