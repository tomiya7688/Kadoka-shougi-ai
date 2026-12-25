#include "kadoka/merry_slime/contribution_registry.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::merry_slime::AdapterStatus;
using kadoka::merry_slime::adopted_ids;
using kadoka::merry_slime::ContributionCategory;
using kadoka::merry_slime::ContributionDecision;
using kadoka::merry_slime::ContributionEntry;
using kadoka::merry_slime::summarize_contribution_registry;
using kadoka::merry_slime::validate_contribution_registry;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_entry: 検証用の登録を作る（採用の条件を満たす接続済みの成果）],
//   処理: [1: 識別子と表示名を設定する] [2: 版・ライセンス・出所・理由を設定し、接続済みの採用として返す],
//   引数: [id: 識別子] [decision: 採否],
//   戻り値: [entry: 登録],
//   副作用: [なし],
//   エラー: [なし]
// }
ContributionEntry make_entry(const std::string& id, const ContributionDecision decision) {
    ContributionEntry entry;
    entry.id = id;
    entry.name = "name-" + id;
    entry.category = ContributionCategory::ExpertA;
    entry.decision = decision;
    entry.reason = "reason-" + id;
    entry.version = "v1";
    entry.license = "Apache-2.0";
    entry.provenance = "source-" + id;
    entry.adapter = AdapterStatus::Connected;
    return entry;
}

// {
//   責務: [expect_invalid: 登録簿の検査が invalid_argument で拒否されることを確かめる],
//   処理: [1: 検査を実行する] [2: 拒否されなければ失敗とする],
//   引数: [entries: 検査する登録簿] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void expect_invalid(const std::vector<ContributionEntry>& entries, const std::string& message) {
    bool rejected = false;
    try {
        validate_contribution_registry(entries);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, message);
}

// {
//   責務: [test_counts_and_adopted_order: 採否ごとの件数と、採用の識別子が入力順に並ぶことを検証する],
//   処理: [1: 採用・保留・棄却を混ぜた登録簿を作る] [2: 件数を確かめる] [3: 採用の識別子が入力順であることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と異なれば runtime_error]
// }
void test_counts_and_adopted_order() {
    std::vector<ContributionEntry> entries = {
        make_entry("#305", ContributionDecision::Adopt),
        make_entry("#436", ContributionDecision::Hold),
        make_entry("#441", ContributionDecision::Reject),
        make_entry("#435", ContributionDecision::Adopt),
    };
    const auto summary = summarize_contribution_registry(entries);
    require(summary.adopt == 2, "adopt count must be 2");
    require(summary.hold == 1, "hold count must be 1");
    require(summary.reject == 1, "reject count must be 1");

    const auto ids = adopted_ids(entries);
    require(ids.size() == 2, "adopted ids must have 2 entries");
    require(ids[0] == "#305" && ids[1] == "#435", "adopted ids must keep input order");
}

// {
//   責務: [test_empty_registry: 空の登録簿は検査を通り、採用は空になることを検証する],
//   処理: [1: 空の登録簿で件数と採用の一覧を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と異なれば runtime_error]
// }
void test_empty_registry() {
    const std::vector<ContributionEntry> entries;
    const auto summary = summarize_contribution_registry(entries);
    require(summary.adopt == 0 && summary.hold == 0 && summary.reject == 0, "empty registry must have zero counts");
    require(adopted_ids(entries).empty(), "empty registry must have no adopted ids");
}

// {
//   責務: [test_unconnected_adapter_cannot_be_adopted: 取り出し口が未接続の成果は採用できず、保留と棄却は許すことを検証する],
//   処理: [1: 未接続の採用を拒否することを確かめる] [2: 未接続の保留と棄却を許すことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と異なれば runtime_error]
// }
void test_unconnected_adapter_cannot_be_adopted() {
    ContributionEntry adopt = make_entry("#307", ContributionDecision::Adopt);
    adopt.adapter = AdapterStatus::NotConnected;
    expect_invalid({adopt}, "adopt with a not connected adapter must be rejected");

    ContributionEntry hold = make_entry("#308", ContributionDecision::Hold);
    hold.adapter = AdapterStatus::NotConnected;
    validate_contribution_registry(std::vector<ContributionEntry>{hold});

    ContributionEntry reject = make_entry("#309", ContributionDecision::Reject);
    reject.adapter = AdapterStatus::NotConnected;
    validate_contribution_registry(std::vector<ContributionEntry>{reject});
}

// {
//   責務: [test_invalid_entries: 識別子の空と重複、理由・出所・表示名の空、採用の版・ライセンスの欠落を拒否することを検証する],
//   処理: [1: 各欠落の登録を作り、拒否されることを確かめる] [2: 識別子の重複を拒否することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と異なれば runtime_error]
// }
void test_invalid_entries() {
    ContributionEntry no_id = make_entry("", ContributionDecision::Hold);
    expect_invalid({no_id}, "empty id must be rejected");

    ContributionEntry no_name = make_entry("#401", ContributionDecision::Hold);
    no_name.name.clear();
    expect_invalid({no_name}, "empty name must be rejected");

    ContributionEntry no_reason = make_entry("#402", ContributionDecision::Reject);
    no_reason.reason.clear();
    expect_invalid({no_reason}, "reject without reason must be rejected");

    ContributionEntry no_provenance = make_entry("#403", ContributionDecision::Hold);
    no_provenance.provenance.clear();
    expect_invalid({no_provenance}, "empty provenance must be rejected");

    ContributionEntry no_version = make_entry("#404", ContributionDecision::Adopt);
    no_version.version.clear();
    expect_invalid({no_version}, "adopt without version must be rejected");

    ContributionEntry no_license = make_entry("#405", ContributionDecision::Adopt);
    no_license.license.clear();
    expect_invalid({no_license}, "adopt without license must be rejected");

    expect_invalid({make_entry("#406", ContributionDecision::Hold), make_entry("#406", ContributionDecision::Adopt)},
                   "duplicate id must be rejected");
}

} // namespace

int main() {
    try {
        test_counts_and_adopted_order();
        test_empty_registry();
        test_unconnected_adapter_cannot_be_adopted();
        test_invalid_entries();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_registry_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_registry_test passed\n";
    return 0;
}
