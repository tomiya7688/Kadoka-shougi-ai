#include "kadoka/datagen/game_job_plan.hpp"
#include "kadoka/datagen/league_config.hpp"

#include <cstddef>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

/* {
  "責務": "expect: 失敗した契約検証を位置と共にテスト失敗へ変換する",
  "引数": "condition: 成立を期待する条件 / message: 失敗理由",
  "処理": "条件が偽なら例外を送出する",
  "戻り値": "なし"
} */
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "expect_throws_invalid: 例外 std::invalid_argument が送出されることを確かめる",
  "引数": "action: 実行する処理 / message: 失敗理由",
  "処理": "処理を実行し、invalid_argument が出なければ失敗にする",
  "戻り値": "なし"
} */
template <typename Action> void expect_throws_invalid(Action action, const char* message) {
    try {
        static_cast<void>(action());
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

} // namespace

/* {
  "責務": "main: 60参加者の生成ジョブ計画・重複排除・中断再開を確認する",
  "引数": "なし",
  "戻り値": "全検証成功時0",
  "処理": "計画件数と先後ペア、job key の一意性、同一seedでの再現、台帳の保存と復元、未完了抽出、破損台帳の拒否を順に検証する"
} */
int main() {
    kadoka::best::ParticipantRegistry registry;
    kadoka::datagen::register_league(registry);

    // 1. 計画件数: 60体の無順序ペア1770組を先後入替えて3540局（#500）
    const auto jobs = kadoka::datagen::plan_game_jobs(registry, 20260101, "v1");
    expect(jobs.size() == 3540, "plan must contain 3540 games for 60 participants");

    // 2. 先後ペア: 各無順序ペアは両方の先後で1回ずつ現れ、自己対局はない
    std::map<std::pair<std::string, std::string>, int> ordered_counts;
    for (const auto& job : jobs) {
        expect(job.black_id != job.white_id, "self-play must not be included in the plan");
        ++ordered_counts[{job.black_id, job.white_id}];
    }
    expect(ordered_counts.size() == 3540, "each ordered pair must be unique");
    for (const auto& [pair, count] : ordered_counts) {
        expect(count == 1, "each ordered pair must appear once");
        expect(ordered_counts.count({pair.second, pair.first}) == 1,
               "the reverse side assignment of every pair must also be planned");
    }

    // 3. job key の一意性と match_id の形式
    std::set<std::string> keys;
    std::set<std::string> match_ids;
    for (const auto& job : jobs) {
        expect(keys.insert(job.job_key).second, "job keys must be unique");
        expect(match_ids.insert(job.match_id).second, "match IDs must be unique");
        expect(job.job_key.find("|initial|") != std::string::npos, "job key must record the opening layer");
    }

    // 4. 再現性: 同じ registry・seed・版なら同じ計画、seed が違えば seed 列が変わる
    const auto again = kadoka::datagen::plan_game_jobs(registry, 20260101, "v1");
    expect(again.size() == jobs.size(), "same inputs must give the same plan size");
    for (std::size_t index = 0; index < jobs.size(); ++index) {
        expect(again[index].job_key == jobs[index].job_key && again[index].seed == jobs[index].seed,
               "same inputs must give the same job keys and seeds");
    }
    const auto other_seed = kadoka::datagen::plan_game_jobs(registry, 20260102, "v1");
    expect(other_seed[0].seed != jobs[0].seed || other_seed[1].seed != jobs[1].seed,
           "a different root seed must change the derived game seeds");

    // 5. 不正な入力: 計画版の区切り文字は拒否する
    expect_throws_invalid([&] { return kadoka::datagen::plan_game_jobs(registry, 1, "v|1"); },
                          "schedule version with a separator must be rejected");

    // 6. 台帳: 重複登録は false で拒否し、件数は増えない
    kadoka::datagen::CompletedJobLedger ledger;
    expect(ledger.mark_completed(jobs[0].job_key), "first completion must be recorded");
    expect(!ledger.mark_completed(jobs[0].job_key), "duplicate completion must be rejected");
    expect(ledger.size() == 1, "a rejected duplicate must not change the ledger");
    expect_throws_invalid([] { return kadoka::datagen::CompletedJobLedger{}.mark_completed("a\nb"); },
                          "a multi-line job key must be rejected");

    // 7. 中断再開: 途中まで完了した台帳を保存・復元し、残りだけを計画順に取り出す
    for (std::size_t index = 1; index < 100; ++index)
        expect(ledger.mark_completed(jobs[index].job_key), "completions must be recorded once");
    const auto restored = kadoka::datagen::CompletedJobLedger::parse(ledger.serialize());
    expect(restored.size() == 100, "restored ledger must keep all completed keys");
    const auto pending = kadoka::datagen::pending_jobs(jobs, restored);
    expect(pending.size() == 3440, "resume must schedule exactly the unfinished games");
    expect(pending.front().job_key == jobs[100].job_key, "resume must keep the plan order");
    for (const auto& job : pending)
        expect(!restored.contains(job.job_key), "pending games must not be completed");

    // 8. 破損台帳: 同じキーが2回現れる台帳は復元できない
    const std::string corrupted = jobs[0].job_key + "\n" + jobs[0].job_key + "\n";
    expect_throws_invalid([&] { return kadoka::datagen::CompletedJobLedger::parse(corrupted); },
                          "a ledger with a duplicate key must be rejected as corrupted");

    return 0;
}
