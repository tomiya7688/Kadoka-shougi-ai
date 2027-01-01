#include "kadoka/merry_slime/contribution_registry.hpp"

#include <stdexcept>
#include <string>
#include <unordered_set>

namespace kadoka::merry_slime {
namespace {

// {
//   責務: [require_text: 文字列が空でないことを検査する],
//   処理: [1: 空なら例外を送出する],
//   引数: [value: 検査する文字列] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [空なら invalid_argument]
// }
void require_text(const std::string& value, const char* message) {
    if (value.empty())
        throw std::invalid_argument(message);
}

// {
//   責務: [validate_entry: 1件の登録が自己完結しており、採用の条件を満たすかを検査する],
//   処理: [1: 識別子・表示名・理由・出所が空でないかを確かめる] [2: 採用なら取り出し口の接続・版・ライセンスを確かめる]
//         [3: 保留と棄却は取り出し口が未接続でも許す（#443 の依存先の未接続を保留で表すため）],
//   引数: [entry: 検査する登録],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正な登録なら invalid_argument]
// }
void validate_entry(const ContributionEntry& entry) {
    require_text(entry.id, "contribution id must not be empty");
    require_text(entry.name, "contribution name must not be empty");
    require_text(entry.reason, "contribution reason must not be empty");
    require_text(entry.provenance, "contribution provenance must not be empty");
    if (entry.decision == ContributionDecision::Adopt) {
        if (entry.adapter != AdapterStatus::Connected)
            throw std::invalid_argument("adopted contribution requires a connected adapter");
        require_text(entry.version, "adopted contribution requires a version");
        require_text(entry.license, "adopted contribution requires a license");
    }
}

} // namespace

// {
//   責務: [validate_contribution_registry: 登録簿の全件を検査し、識別子の重複・空欄・採用の条件違反を拒否する],
//   処理: [1: 各登録を検査する] [2: 識別子の重複を確かめる],
//   引数: [entries: 登録簿の成果の列],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正な登録があれば invalid_argument]
// }
void validate_contribution_registry(std::span<const ContributionEntry> entries) {
    std::unordered_set<std::string> seen;
    for (const ContributionEntry& entry : entries) {
        validate_entry(entry);
        if (!seen.insert(entry.id).second)
            throw std::invalid_argument("contribution id must be unique");
    }
}

// {
//   責務: [summarize_contribution_registry: 登録簿の採否ごとの件数を数える],
//   処理: [1: 登録簿を検査する] [2: 採否ごとに件数を数える],
//   引数: [entries: 登録簿の成果の列],
//   戻り値: [summary: 採否ごとの件数],
//   副作用: [なし],
//   エラー: [不正な登録があれば invalid_argument]
// }
RegistrySummary summarize_contribution_registry(std::span<const ContributionEntry> entries) {
    validate_contribution_registry(entries);
    RegistrySummary summary;
    for (const ContributionEntry& entry : entries) {
        switch (entry.decision) {
        case ContributionDecision::Adopt:
            ++summary.adopt;
            break;
        case ContributionDecision::Hold:
            ++summary.hold;
            break;
        case ContributionDecision::Reject:
            ++summary.reject;
            break;
        }
    }
    return summary;
}

// {
//   責務: [adopted_ids: 採用された成果の識別子を、登録簿の入力順で返す。統合に使う成果の一覧を決定的に得る],
//   処理: [1: 登録簿を検査する] [2: 採用の成果の識別子を入力順に集める],
//   引数: [entries: 登録簿の成果の列],
//   戻り値: [ids: 採用の成果の識別子の列（採用が無ければ空）],
//   副作用: [なし],
//   エラー: [不正な登録があれば invalid_argument]
// }
std::vector<std::string> adopted_ids(std::span<const ContributionEntry> entries) {
    validate_contribution_registry(entries);
    std::vector<std::string> ids;
    for (const ContributionEntry& entry : entries) {
        if (entry.decision == ContributionDecision::Adopt)
            ids.push_back(entry.id);
    }
    return ids;
}

} // namespace kadoka::merry_slime
