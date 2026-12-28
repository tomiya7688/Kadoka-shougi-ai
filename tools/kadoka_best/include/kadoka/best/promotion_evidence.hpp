#pragma once

#include "kadoka/best/champion_gate.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// 直前Championだけに勝つ候補を昇格させないための昇格証拠・昇格結果・Champion role 台帳です（Issue #50）。
namespace kadoka::best {

// 台帳の文書形式名と版です。
inline constexpr std::string_view kPromotionLedgerFormat = "kadoka.promotion_ledger";
inline constexpr int kPromotionLedgerVersion = 1;

// 別の resource profile とみなす最小の相対差です。仮の値（Issue #50）
inline constexpr double kDistinctResourceRatio = 0.10;

// {"責務": {"MatchupCategory": "対局相手の区分を表す"}}
enum class MatchupCategory { previous_champion, historical_champion, ai_pool, held_out };

// {"責務": {"RegressionSeverity": "回帰の重大度を表す"}}
enum class RegressionSeverity { minor, major, critical };

// {"責務": {"PromotionOutcome": "昇格評価の結論を表す"}}
enum class PromotionOutcome { promote, reject, needs_more_evidence };

// {"責務": {"Tally": "勝ち・負け・引き分けの局数を保持する"}, "フィールド": {"wins・losses・draws": "局数"}}
struct Tally {
    std::uint64_t wins = 0;
    std::uint64_t losses = 0;
    std::uint64_t draws = 0;
};

/*
{
  "責務": {"Matchup": "1相手・1持ち時間の対局成績を保持する"},
  "フィールド": {
    "category": "相手の区分", "opponent": "相手モデル", "time_control": "持ち時間の識別子",
    "candidate": "候補の成績", "champion": "同じ相手への公式の成績（直前Championとの直接対局では全て0）"
  }
}
*/
struct Matchup {
    MatchupCategory category = MatchupCategory::previous_champion;
    ArtifactReference opponent;
    std::string time_control;
    Tally candidate;
    Tally champion;
};

// {"責務": {"RegressionCase": "回帰・失敗局面集の1件の合否を保持する"}, "フィールド": {"id": "局面ID",
// "severity": "重大度", "champion_passed・candidate_passed": "各モデルの合否"}}
struct RegressionCase {
    std::string id;
    RegressionSeverity severity = RegressionSeverity::minor;
    bool champion_passed = true;
    bool candidate_passed = true;
};

/*
{
  "責務": {"PromotionEvidence": "昇格判断の根拠一式を保持する"},
  "フィールド": {
    "gate": "基本ゲートの入力（AI固有指標は safety_rules で指定）", "matchups": "相手別の成績",
    "regressions": "回帰局面の合否", "champion_resources・candidate_resources": "資源使用量（小さいほど良い正の値）",
    "champion_calibration_error・candidate_calibration_error": "較正誤差（任意。片方だけは証拠不足）"
  }
}
*/
struct PromotionEvidence {
    GateInput gate;
    std::vector<Matchup> matchups;
    std::vector<RegressionCase> regressions;
    std::map<std::string, double> champion_resources;
    std::map<std::string, double> candidate_resources;
    std::optional<double> champion_calibration_error;
    std::optional<double> candidate_calibration_error;
};

/*
{
  "責務": {"PromotionPolicy": "昇格評価の閾値を保持する"},
  "フィールド": {
    "required_categories": "必須の相手区分", "min_time_controls": "必要な持ち時間の種類数",
    "min_games_per_matchup": "相手ごとの最少局数", "min_overall_delta": "平均得点率差の下限",
    "confidence_z・min_lower_bound": "平均差の片側下限（平均 - z*標準誤差）の下限", "max_matchup_drop": "1相手の許容悪化幅",
    "max_minor・max_major・max_critical": "重大度ごとの許容回帰数", "min_regression_cases": "必要な回帰局面数",
    "max_resource_increase": "資源の相対増加の上限", "max_calibration_increase": "較正誤差の増加の上限"
  },
  "補足": "得点率差・片側下限・局数の既定値は tools/kadoka_best/estimate_promotion_thresholds.py の合成データで推定。他は仮の値（Issue #50）"
}
*/
struct PromotionPolicy {
    std::set<MatchupCategory> required_categories = {MatchupCategory::previous_champion, MatchupCategory::ai_pool,
                                                     MatchupCategory::held_out};
    std::uint64_t min_time_controls = 2; // 仮の値（Issue #50）
    std::uint64_t min_games_per_matchup = 200;
    double min_overall_delta = 0.01;
    double confidence_z = 1.645;
    double min_lower_bound = -0.03;
    double max_matchup_drop = 0.10;
    std::uint64_t max_minor = 2; // 仮の値（Issue #50）
    std::uint64_t max_major = 0;
    std::uint64_t max_critical = 0;
    std::uint64_t min_regression_cases = 1; // 仮の値（Issue #50）
    double max_resource_increase = 0.10;    // 仮の値（Issue #50）
    double max_calibration_increase = 0.02; // 仮の値（Issue #50）
};

/*
{
  "責務": {"PromotionResult": "昇格評価の結論と根拠の数値を保持する"},
  "フィールド": {
    "outcome": "結論", "overall_delta": "相手ごとの得点率差の平均", "uncertainty": "平均差の標準誤差",
    "worst_matchup_delta・worst_matchup": "最も悪い相手の差と matchups の添字（相手が無ければ空）",
    "regression_count・max_severity": "回帰数と最大重大度", "resource_delta": "資源ごとの相対増減",
    "calibration_delta": "較正誤差の増減（任意）", "reasons": "不合格・不足の理由"
  }
}
*/
struct PromotionResult {
    PromotionOutcome outcome = PromotionOutcome::needs_more_evidence;
    double overall_delta = 0.0;
    double uncertainty = 0.0;
    std::optional<double> worst_matchup_delta;
    std::optional<std::size_t> worst_matchup;
    std::uint64_t regression_count = 0;
    std::optional<RegressionSeverity> max_severity;
    std::map<std::string, double> resource_delta;
    std::optional<double> calibration_delta;
    std::vector<std::string> reasons;
};

/*
{
  "責務": {"evaluate_promotion": "証拠と方針から昇格結果を決める"},
  "処理": ["1: 入力を検証する", "2: 基本ゲートを評価する", "3: 相手別の差・回帰・資源・較正を判定する",
           "4: 証拠不足があれば needs_more_evidence、不合格があれば reject、なければ promote"],
  "引数": {"evidence": "昇格証拠", "policy": "閾値"},
  "戻り値": ["昇格結果"],
  "エラー": {"std::invalid_argument": "入力や方針が不正な場合"}
}
*/
[[nodiscard]] PromotionResult evaluate_promotion(const PromotionEvidence& evidence, const PromotionPolicy& policy);

// {"責務": {"RoleHolder": "Champion role の現保持者を表す"}, "フィールド": {"model": "モデル",
// "strength": "共通尺度の rating", "resources": "資源使用量", "past": "この role の過去の保持者"}}
struct RoleHolder {
    ArtifactReference model;
    double strength = 0.0;
    std::map<std::string, double> resources;
    std::vector<ArtifactReference> past;
};

// {"責務": {"LedgerEventKind": "台帳の操作種別を表す"}}
enum class LedgerEventKind { register_champion, assess, set_default };

// {"責務": {"LedgerEvent": "再生可能な台帳の操作1件を保持する"}, "フィールド": {"kind": "種別", "role": "role名",
// "holder": "登録時の保持者", "evidence・policy・result": "評価時の入力と結果"}}
struct LedgerEvent {
    LedgerEventKind kind = LedgerEventKind::register_champion;
    std::string role;
    RoleHolder holder;
    PromotionEvidence evidence;
    PromotionPolicy policy;
    PromotionResult result;
};

/*
{
  "責務": {"PromotionLedger": "resource profile ごとの Champion role と公式 default を追記専用の操作履歴で管理する"},
  "フィールド": {"events_": "操作履歴", "roles_": "role ごとの現保持者", "default_role_": "公式 default の role（別pointer）"}
}
*/
class PromotionLedger {
  public:
    // {"責務": {"register_champion": "新しい role の最初の Champion を登録する"}, "引数": {"role": "role名",
    // "model": "モデル", "strength": "rating", "resources": "資源使用量"}, "処理": ["既存 role と重複せず、資源
    // profile が区別でき、他の保持者に支配されないことを確認する"], "エラー": {"std::invalid_argument": "条件違反"}}
    void register_champion(const std::string& role, const ArtifactReference& model, double strength,
                           const std::map<std::string, double>& resources);

    // {"責務": {"assess": "role の現保持者に対する候補を評価し、promote なら保持者を交代する"}, "引数": {"role": "role名",
    // "evidence": "証拠", "policy": "閾値"}, "戻り値": ["昇格結果（不合格も履歴に残る）"], "処理": ["証拠の公式モデルと
    // 資源が現保持者と一致することを確認する", "過去の保持者がいる時は historical_champion の成績を必須にする"],
    // "エラー": {"std::invalid_argument": "role が無い、証拠が現保持者と不一致、入力が不正"}}
    PromotionResult assess(const std::string& role, const PromotionEvidence& evidence, const PromotionPolicy& policy);

    // {"責務": {"set_official_default": "公式 default の role を明示的に切り替える"}, "引数": {"role": "登録済み role"},
    // "エラー": {"std::invalid_argument": "未登録の role"}}
    void set_official_default(const std::string& role);

    // {"責務": {"official_default": "公式 default の role を返す"}, "戻り値": ["未設定なら空"]}
    [[nodiscard]] const std::optional<std::string>& official_default() const noexcept;

    // {"責務": {"roles": "role ごとの現保持者を参照する"}, "戻り値": ["role名から保持者への対応"]}
    [[nodiscard]] const std::map<std::string, RoleHolder>& roles() const noexcept;

    // {"責務": {"dominated_roles": "他の保持者にPareto支配されている role を返す（自動では削除しない）"},
    // "戻り値": ["role名の一覧"]}
    [[nodiscard]] std::vector<std::string> dominated_roles() const;

    // {"責務": {"events": "操作履歴を参照する"}, "戻り値": ["追加順の操作"]}
    [[nodiscard]] const std::vector<LedgerEvent>& events() const noexcept;

  private:
    std::vector<LedgerEvent> events_;
    std::map<std::string, RoleHolder> roles_;
    std::optional<std::string> default_role_;
};

// {"責務": {"serialize_promotion_ledger": "台帳を kadoka.promotion_ledger v1 の JSON にする"},
// "引数": {"ledger": "台帳"}, "戻り値": ["固定順の JSON"]}
[[nodiscard]] std::string serialize_promotion_ledger(const PromotionLedger& ledger);

// {"責務": {"deserialize_promotion_ledger": "操作を再生して台帳を復元し、保存結果との一致を確かめる"},
// "引数": {"json": "文書"}, "戻り値": ["台帳"], "エラー": {"std::runtime_error": "構文・形式・版・内容の不正や改ざん"}}
[[nodiscard]] PromotionLedger deserialize_promotion_ledger(std::string_view json);

// {"責務": {"save_promotion_ledger": "台帳をファイルへ永続化して置き換える（Issue #50）"},
// "引数": {"ledger": "台帳", "path": "保存先"}, "副作用": ["成功時は保存先を置き換え、失敗時は変更しない"],
// "エラー": {"std::invalid_argument": "台帳を文書にできない", "std::runtime_error": "書き込みや置き換えの失敗"}}
void save_promotion_ledger(const PromotionLedger& ledger, const std::filesystem::path& path);

// {"責務": {"load_promotion_ledger": "台帳ファイルを読み込み、操作の再生で検証して復元する（Issue #50）"},
// "引数": {"path": "読み込むファイル"}, "戻り値": ["台帳"],
// "エラー": {"std::runtime_error": "ファイルが無い、読めない、壊れている、改ざんされている"}}
[[nodiscard]] PromotionLedger load_promotion_ledger(const std::filesystem::path& path);

} // namespace kadoka::best
