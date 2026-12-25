#include "kadoka/datagen/game_job_plan.hpp"

#include "kadoka/league/match_scheduler.hpp"

#include <cstddef>
#include <cstdint>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::datagen {
namespace {

/* {
  "責務": "kOpeningId: 初期局面だけを使う開始局面の識別子を保持する",
  "補足": "合法prefixやarchive分岐の層は未実装（#500）。job key の開始局面欄に入れる"
} */
constexpr const char* kOpeningId = "initial";

/* {
  "責務": "make_job_key: ジョブの一意キーを組み立てる",
  "引数": "schedule_version: 計画版 / black_id: 先手ID / white_id: 後手ID / seed: 局のseed",
  "戻り値": "schedule_version|black|white|opening|seed の文字列",
  "処理": "区切り文字 | で連結する。区切りに使う文字は ID と版に含めない前提で検査する",
  "エラー": "空の版、空のID、区切り文字や改行を含む版は std::invalid_argument"
} */
std::string make_job_key(const std::string& schedule_version, const std::string& black_id, const std::string& white_id,
                         std::uint64_t seed) {
    for (const std::string* part : {&schedule_version, &black_id, &white_id}) {
        if (part->empty())
            throw std::invalid_argument("job key parts must not be empty");
        if (part->find_first_of("|\r\n") != std::string::npos)
            throw std::invalid_argument("job key parts must not contain separators");
    }
    return schedule_version + "|" + black_id + "|" + white_id + "|" + kOpeningId + "|" + std::to_string(seed);
}

} // namespace

/* {
  "責務": "plan_game_jobs: 登録済みの参加者から先後入替込みの生成ジョブ計画を作る",
  "引数": "registry: 60参加者を含む Registry / root_seed: 計画全体の再現用seed / schedule_version: 計画版の文字列（job key に入る）",
  "戻り値": "各無順序ペアを先後入替えで含む GameJob の列（決定論的な順序）",
  "処理": "league の総当たりカード生成（create_schedule、round_robin 順）を再利用し、job key を付けて重複がないことを確かめる",
  "補足": "参加者数 n のとき 2×n×(n-1)/2 件になる。60体では3540件（#500）。自己対局は含まない（#500の3600件案は未実装）"
} */
std::vector<GameJob> plan_game_jobs(const kadoka::best::ParticipantRegistry& registry, std::uint64_t root_seed,
                                    const std::string& schedule_version) {
    kadoka::league::SchedulerOptions options;
    options.mode = kadoka::league::ScheduleMode::round_robin;
    options.seed = root_seed;
    const auto matches = kadoka::league::create_schedule(registry, options);

    std::vector<GameJob> jobs;
    jobs.reserve(matches.size());
    std::set<std::string> seen;
    for (const auto& match : matches) {
        GameJob job;
        job.black_id = match.black.value;
        job.white_id = match.white.value;
        job.seed = match.seed;
        job.match_id = match.match_id;
        job.job_key = make_job_key(schedule_version, job.black_id, job.white_id, job.seed);
        if (!seen.insert(job.job_key).second)
            throw std::invalid_argument("duplicate job key in plan");
        jobs.push_back(std::move(job));
    }
    return jobs;
}

/* {
  "責務": "mark_completed: 完了したジョブの job key を台帳へ追加する",
  "引数": "job_key: 完了した局の job key",
  "戻り値": "新規に追加できたら true。既に完了済みなら false（台帳は変えない）",
  "処理": "集合へ挿入し、既存と重なるかを返す",
  "エラー": "空文字や改行を含むキーは std::invalid_argument"
} */
bool CompletedJobLedger::mark_completed(const std::string& job_key) {
    if (job_key.empty() || job_key.find_first_of("\r\n") != std::string::npos)
        throw std::invalid_argument("job key must be a non-empty single line");
    return completed_.insert(job_key).second;
}

/* {
  "責務": "contains: job key が完了済みか確かめる",
  "引数": "job_key: 確かめる job key",
  "戻り値": "完了済みなら true",
  "処理": "集合を検索する"
} */
bool CompletedJobLedger::contains(const std::string& job_key) const {
    return completed_.find(job_key) != completed_.end();
}

/* {
  "責務": "size: 完了済みジョブの件数を返す",
  "引数": "なし",
  "戻り値": "件数"
} */
std::size_t CompletedJobLedger::size() const noexcept {
    return completed_.size();
}

/* {
  "責務": "serialize: 台帳を1行1キーの文字列へ変換する",
  "引数": "なし",
  "戻り値": "キーを昇順に並べ、各行を改行で終えた文字列",
  "処理": "集合を走査して出力する"
} */
std::string CompletedJobLedger::serialize() const {
    std::string text;
    for (const auto& key : completed_) {
        text += key;
        text += '\n';
    }
    return text;
}

/* {
  "責務": "parse: serialize の出力から台帳を復元する",
  "引数": "text: serialize の出力",
  "戻り値": "復元した台帳",
  "処理": "各行を読み、空行を除いて mark_completed で登録する",
  "エラー": "同じキーが2回現れる、または不正なキーは std::invalid_argument（破損とみなす）"
} */
CompletedJobLedger CompletedJobLedger::parse(const std::string& text) {
    CompletedJobLedger ledger;
    std::istringstream input(text);
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty())
            continue;
        if (!ledger.mark_completed(line))
            throw std::invalid_argument("duplicate completed job key in ledger text");
    }
    return ledger;
}

/* {
  "責務": "pending_jobs: 計画のうち台帳で未完了のジョブだけを計画順に返す",
  "引数": "jobs: plan_game_jobs の結果 / ledger: 完了済みの台帳",
  "戻り値": "未完了の GameJob の列（計画順を保つ）",
  "処理": "各 job_key を台帳へ問い合わせて残りを集める。中断後の再開に使う"
} */
std::vector<GameJob> pending_jobs(const std::vector<GameJob>& jobs, const CompletedJobLedger& ledger) {
    std::vector<GameJob> pending;
    for (const auto& job : jobs) {
        if (!ledger.contains(job.job_key))
            pending.push_back(job);
    }
    return pending;
}

} // namespace kadoka::datagen
