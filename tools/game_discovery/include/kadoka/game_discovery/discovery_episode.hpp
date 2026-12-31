#pragma once

#include "kadoka/game_discovery/active_discovery.hpp"
#include "kadoka/game_discovery/discovery_dataset.hpp"
#include "kadoka/game_discovery/discovery_telemetry.hpp"
#include "kadoka/game_discovery/rule_knowledge.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::game_discovery {

/* {
  "責務": {"DiscoveryObservation": "環境が1手番で公開する観測を保持する"},
  "フィールド": {
    "state_key": "局面の識別子。同じ局面には同じ値を返す",
    "action_vocabulary": "提案できる行動の識別名。合法性は含まない",
    "legal_actions": "合法手。R0の時だけ値を持ち、R1以上では必ず空"
  },
  "補足": ["#205・#208 の Game Adapter が取り込まれるまでの最小の契約。取り込み後は Adapter を包んで実装する"]
} */
struct DiscoveryObservation {
    std::string state_key;
    std::vector<std::string> action_vocabulary;
    std::optional<std::vector<std::string>> legal_actions;
};

/* {
  "責務": {"ActionFeedback": "提案した行動への環境の応答を保持する"},
  "フィールド": {
    "legal": "行動が合法だったか。違法なら局面は変わらない",
    "reward": "報酬（有限値）",
    "terminal": "この行動で終局したか"
  }
} */
struct ActionFeedback {
    bool legal = false;
    double reward = 0.0;
    bool terminal = false;
};

/* {
  "責務": {"IDiscoveryEnvironment": "ルールを隠した環境との入出力契約"},
  "処理": ["知識段階を返す", "現在の観測を返す", "行動を受け取り応答を返す"],
  "補足": ["ゲーム固有の盤面型はこの契約に漏らさない"]
} */
class IDiscoveryEnvironment {
  public:
    /* {"責務": {"~IDiscoveryEnvironment": "派生型を安全に破棄する"}, "処理": ["既定の破棄"], "引数": {}, "戻り値": {}} */
    virtual ~IDiscoveryEnvironment() = default;

    /* {"責務": {"knowledge_level": "環境がルールを隠す段階を返す"}, "処理": ["段階を返す"], "引数": {}, "戻り値": {"level": "知識段階"}} */
    [[nodiscard]] virtual RuleKnowledgeLevel knowledge_level() const = 0;

    /* {"責務": {"observe": "現在の観測を返す"}, "処理": ["知識段階で許される情報だけを返す"], "引数": {}, "戻り値": {"observation": "観測"}} */
    [[nodiscard]] virtual DiscoveryObservation observe() const = 0;

    /* {"責務": {"step": "行動を1つ適用する"}, "処理": ["合法なら局面を進め、違法なら変えない"], "引数": {"action": "行動の識別名"}, "戻り値": {"feedback": "応答"}} */
    virtual ActionFeedback step(const std::string& action) = 0;
};

/* {
  "責務": {"RulePrediction": "規則モデルの1行動への予測を保持する"},
  "フィールド": {
    "legal_probability": "合法である確率（0から1）",
    "information_gain": "試した時の情報利得（0以上。算出方法はモデル側が決める、#328）"
  }
} */
struct RulePrediction {
    double legal_probability = 0.5;
    double information_gain = 0.0;
};

/* {
  "責務": {"IRuleModel": "規則の予測と学習の契約。戦略とは独立する"},
  "処理": ["合法性を予測する", "応答から学ぶ"]
} */
class IRuleModel {
  public:
    /* {"責務": {"~IRuleModel": "派生型を安全に破棄する"}, "処理": ["既定の破棄"], "引数": {}, "戻り値": {}} */
    virtual ~IRuleModel() = default;

    /* {"責務": {"predict": "行動の合法性を予測する"}, "処理": ["状態を変えずに予測する"], "引数": {"state_key": "局面", "action": "行動"}, "戻り値": {"prediction": "予測"}} */
    [[nodiscard]] virtual RulePrediction predict(const std::string& state_key, const std::string& action) const = 0;

    /* {"責務": {"learn": "実際の合法性から学ぶ"}, "処理": ["評価段階が許す時に信念を更新する"], "引数": {"state_key": "局面", "action": "行動", "legal": "実際の合法性", "phase": "評価段階"}, "戻り値": {}} */
    virtual void learn(const std::string& state_key, const std::string& action, bool legal, EvaluationPhase phase) = 0;
};

/* {
  "責務": {"IStrategy": "勝つための評価と学習の契約。規則モデルを参照しない"},
  "処理": ["行動の勝率寄与を返す", "合法に実行できた行動の報酬から学ぶ"]
} */
class IStrategy {
  public:
    /* {"責務": {"~IStrategy": "派生型を安全に破棄する"}, "処理": ["既定の破棄"], "引数": {}, "戻り値": {}} */
    virtual ~IStrategy() = default;

    /* {"責務": {"win_value": "行動の勝率寄与を返す"}, "処理": ["状態を変えずに評価する"], "引数": {"state_key": "局面", "action": "行動"}, "戻り値": {"value": "有限値"}} */
    [[nodiscard]] virtual double win_value(const std::string& state_key, const std::string& action) const = 0;

    /* {"責務": {"learn": "合法な行動の結果から学ぶ"}, "処理": ["報酬を反映する"], "引数": {"state_key": "局面", "action": "行動", "reward": "報酬", "terminal": "終局したか"}, "戻り値": {}} */
    virtual void learn(const std::string& state_key, const std::string& action, double reward, bool terminal) = 0;
};

/* {
  "責務": {"TabularRuleModel": "局面と行動の組ごとに RuleBelief を持つ、比較の基準となる規則モデル"},
  "処理": ["事後平均を合法確率として返す", "情報利得は 1/(1+観測件数) とする（仮の式、#328）"],
  "補足": ["局面をまたぐ汎化はしない", "件数を忘れないため、ルール変更後に古い知識へ固執する基準にもなる"]
} */
class TabularRuleModel final : public IRuleModel {
  public:
    /* {"責務": {"TabularRuleModel": "信念の設定を受け取る"}, "処理": ["設定を RuleBelief で検査して保存する"], "引数": {"config": "事前分布と確定判定"}, "戻り値": {}, "エラー": {"std::invalid_argument": "設定が不正"}} */
    explicit TabularRuleModel(RuleBeliefConfig config = {});

    /* {"責務": {"predict": "組の信念から予測する"}, "処理": ["未観測なら事前分布を使う"], "引数": {"state_key": "局面", "action": "行動"}, "戻り値": {"prediction": "予測"}} */
    [[nodiscard]] RulePrediction predict(const std::string& state_key, const std::string& action) const override;

    /* {"責務": {"learn": "組の信念へ観測を加える"}, "処理": ["無ければ作り、予測と照らして加える"], "引数": {"state_key": "局面", "action": "行動", "legal": "実際の合法性", "phase": "評価段階"}, "戻り値": {}, "エラー": {"std::logic_error": "Frozen段階"}} */
    void learn(const std::string& state_key, const std::string& action, bool legal, EvaluationPhase phase) override;

  private:
    RuleBeliefConfig config_;
    std::map<std::pair<std::string, std::string>, RuleBelief> beliefs_;
};

/* {
  "責務": {"EpisodeOptions": "1エピソードの実行条件を保持する"},
  "フィールド": {
    "mode": "対局目的（情報利得の重み）",
    "phase": "評価段階。Frozenでは規則も戦略も更新しない",
    "max_interactions": "相互作用の上限（1以上）",
    "model_version": "dataset に残すモデル版（空は不可）"
  }
} */
struct EpisodeOptions {
    DiscoveryMode mode = DiscoveryMode::Training;
    EvaluationPhase phase = EvaluationPhase::OnlineDiscovery;
    std::uint64_t max_interactions = 0;
    std::string model_version;
};

/* {
  "責務": {"EpisodeResult": "1エピソードの結果を保持する"},
  "フィールド": {
    "interactions": "相互作用数",
    "illegal_attempts": "違法だった提案の数",
    "total_reward": "報酬の合計",
    "terminal": "終局まで到達したか",
    "stuck": "試せる行動が無くなって打ち切ったか",
    "records": "相互作用ごとの dataset の記録（失敗も含む）"
  }
} */
struct EpisodeResult {
    std::uint64_t interactions = 0;
    std::uint64_t illegal_attempts = 0;
    double total_reward = 0.0;
    bool terminal = false;
    bool stuck = false;
    std::vector<DiscoveryRecord> records;
};

/* {
  "責務": {"run_episode": "規則モデルと戦略を分けたまま、環境と1エピソード相互作用する"},
  "処理": [
    "1: 観測が知識段階の契約に従うかを確かめる",
    "2: 合法手（R0）または行動語彙から、同じ局面で違法だった行動を除いて候補にする",
    "3: 勝率寄与・情報利得・違法危険を score_action に入れて最大の行動を選ぶ（同点は先頭）",
    "4: 応答を記録し、Frozen以外では規則モデルと戦略を更新する",
    "5: 終局、上限、候補切れで終える"
  ],
  "引数": {"environment": "環境", "rules": "規則モデル（R0では使わない）", "strategy": "戦略", "options": "実行条件", "ledger": "費用の台帳。計算量の単位は呼び出し回数"},
  "戻り値": {"result": "エピソードの結果"},
  "副作用": {"rules・strategy・environment・ledger": "相互作用に応じて変わる"},
  "エラー": {"std::invalid_argument": "上限が0、版が空、観測が知識段階に反する、予測や評価値が範囲外"},
  "補足": ["戦略は合法に実行できた行動からだけ学ぶ。規則モデルが未完成でも戦略は進む", "節目は first_legal_action と first_win（報酬が正で終局、#328）"]
} */
[[nodiscard]] EpisodeResult run_episode(IDiscoveryEnvironment& environment, IRuleModel& rules, IStrategy& strategy,
                                        const EpisodeOptions& options, DiscoveryCostLedger& ledger);

/* {
  "責務": {"ConsolidationReport": "対局後の整理で反映した件数と、反映前の予測が外れた件数を保持する"},
  "フィールド": {"applied": "規則モデルへ反映した件数", "contradictions": "反映直前の予測と実際が食い違った件数"}
} */
struct ConsolidationReport {
    std::uint64_t applied = 0;
    std::uint64_t contradictions = 0;
};

/* {
  "責務": {"consolidate_records": "対局で貯めた記録を対局後にまとめて規則モデルへ反映し、検証結果を返す"},
  "処理": [
    "1: 全件を検査し、不正な記録があれば何も更新せず拒否する",
    "2: 合法性を予測していて実際の結果がある記録を古い順に取り出す",
    "3: 反映直前の予測と実際を比べて食い違いを数える",
    "4: BetweenGameConsolidation 段階で規則モデルを更新し、計算量を計上する"
  ],
  "引数": {"records": "Frozen などで貯めた記録", "rules": "更新する規則モデル", "ledger": "費用の台帳"},
  "戻り値": {"report": "反映件数と食い違い件数"},
  "エラー": {"std::invalid_argument": "記録が不正"},
  "補足": ["R0 の記録は合法性を予測していないため反映しない"]
} */
ConsolidationReport consolidate_records(const std::vector<DiscoveryRecord>& records, IRuleModel& rules,
                                        DiscoveryCostLedger& ledger);

} // namespace kadoka::game_discovery
