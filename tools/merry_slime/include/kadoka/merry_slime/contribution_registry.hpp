#pragma once

// {
//   責務: [賢者メリースライムが入力にする公式AIの成果（実戦expert・部品と学習方式・データ供給）の登録簿の型と検査を提供する。各成果の採用・保留・棄却を理由付きで記録し、採用できる条件を検査する（Issue #443）],
//   依存: [標準ライブラリのみ],
//   補足: [取り出し口（個々の公式AIの成果を読む adapter）は main に未接続のため、AdapterStatus::NotConnected で明示する。未接続の成果は採用できない（#443 の依存先）。登録簿の実データ（#205・#302 からの列挙）は未作成]
// }

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::merry_slime {

// {
//   責務: [ContributionCategory: 成果の区分を表す。A は実戦expert、B は部品と学習方式、C はデータ供給],
//   補足: [区分は設計書 SAGE_META_AI_REDESIGN_V1 の 3.1 節に従う。統合での使い方が区分で変わる]
// }
enum class ContributionCategory {
    ExpertA,
    ComponentB,
    DataC,
};

// {
//   責務: [ContributionDecision: 成果の採否を表す。Adopt は採用、Hold は保留（判断材料が不足）、Reject は棄却],
//   補足: [保留は依存先の未接続や未評価の時に使う。棄却と保留は理由を必ず書く]
// }
enum class ContributionDecision {
    Adopt,
    Hold,
    Reject,
};

// {
//   責務: [AdapterStatus: 成果を読む取り出し口（adapter）が接続済みかを表す],
//   補足: [NotConnected の成果は、採用（Adopt）にできない。取り出し口の接続先は設計書に明記する]
// }
enum class AdapterStatus {
    Connected,
    NotConnected,
};

// {
//   責務: [ContributionEntry: 公式AIの成果1件の登録（識別子・区分・採否・理由・版・ライセンス・出所・取り出し口）を保持する],
//   フィールド: [id: 登録の一意な識別子（空不可。例: #305）] [name: 表示名（空不可）] [category: 区分]
//              [decision: 採否] [reason: 採否の理由（空不可）] [version: 採用時に必要な版（採用時は空不可）]
//              [license: 採用時に必要なライセンス（採用時は空不可）] [provenance: 出所（空不可）] [adapter: 取り出し口の接続状態]
// }
struct ContributionEntry {
    std::string id;
    std::string name;
    ContributionCategory category = ContributionCategory::ComponentB;
    ContributionDecision decision = ContributionDecision::Hold;
    std::string reason;
    std::string version;
    std::string license;
    std::string provenance;
    AdapterStatus adapter = AdapterStatus::NotConnected;
};

// {
//   責務: [RegistrySummary: 登録簿の採否ごとの件数を保持する],
//   フィールド: [adopt: 採用の件数] [hold: 保留の件数] [reject: 棄却の件数]
// }
struct RegistrySummary {
    std::size_t adopt = 0;
    std::size_t hold = 0;
    std::size_t reject = 0;
};

// {
//   責務: [validate_contribution_registry: 登録簿の全件を検査し、識別子の重複・空欄・採用の条件違反を拒否する],
//   処理: [1: 識別子の空と重複を確かめる] [2: 表示名・理由・出所が空でないかを確かめる]
//         [3: 採用は取り出し口の接続と版・ライセンスの記入を必要とする]
//   引数: [entries: 登録簿の成果の列]
//   戻り値: [なし]
//   副作用: [なし]
//   エラー: [不正な登録があれば invalid_argument]
//   補足: [未接続の成果を保留にすることは許す。採用に変える時は取り出し口の接続を先に行う（#443）]
// }
void validate_contribution_registry(std::span<const ContributionEntry> entries);

// {
//   責務: [summarize_contribution_registry: 登録簿の採否ごとの件数を数える],
//   処理: [1: 登録簿を検査する] [2: 採否ごとに件数を数える]
//   引数: [entries: 登録簿の成果の列]
//   戻り値: [summary: 採否ごとの件数]
//   副作用: [なし]
//   エラー: [不正な登録があれば invalid_argument]
// }
[[nodiscard]] RegistrySummary summarize_contribution_registry(std::span<const ContributionEntry> entries);

// {
//   責務: [adopted_ids: 採用された成果の識別子を、登録簿の入力順で返す。統合に使う成果の一覧を決定的に得る],
//   処理: [1: 登録簿を検査する] [2: 採用の成果の識別子を入力順に集める]
//   引数: [entries: 登録簿の成果の列]
//   戻り値: [ids: 採用の成果の識別子の列（採用が無ければ空）]
//   副作用: [なし]
//   エラー: [不正な登録があれば invalid_argument]
// }
[[nodiscard]] std::vector<std::string> adopted_ids(std::span<const ContributionEntry> entries);

} // namespace kadoka::merry_slime
