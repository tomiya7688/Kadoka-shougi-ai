#include "kadoka/datagen/league_schedule.hpp"

#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::datagen {
namespace {

/* {
  "責務": "splitmix64_next: 再現可能な64bit擬似乱数を1つ進める",
  "引数": "state: 状態（更新される）",
  "戻り値": "64bitの乱数",
  "処理": "splitmix64 の定数で状態を進め、混合して返す"
} */
std::uint64_t splitmix64_next(std::uint64_t& state) {
    state += 0x9e3779b97f4a7c15ULL;
    std::uint64_t value = state;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

/* {
  "責務": "validate_part: job key を構成する名前・識別子が区切りを壊さないことを確かめる",
  "引数": "part: 検査する値 / what: 失敗時に出す項目名",
  "戻り値": "なし",
  "処理": "空・'|'・改行を含む値は std::invalid_argument にする",
  "補足": "'|' を許すと異なるジョブが同じキーになるため拒否する（#500）"
} */
void validate_part(std::string_view part, const char* what) {
    if (part.empty())
        throw std::invalid_argument(std::string(what) + " must not be empty");
    if (part.find_first_of("|\n\r") != std::string_view::npos)
        throw std::invalid_argument(std::string(what) + " must not contain '|' or a line break");
}

/* {
  "責務": "validate_ledger_key: 台帳に登録するキーが1行として扱えることを確かめる",
  "引数": "key: 台帳のキー",
  "戻り値": "なし",
  "処理": "空・改行を含むキーは std::invalid_argument にする",
  "補足": "serialize の1行1件の形式を壊さないため（#500）"
} */
void validate_ledger_key(std::string_view key) {
    if (key.empty())
        throw std::invalid_argument("ledger key must not be empty");
    if (key.find_first_of("\n\r") != std::string_view::npos)
        throw std::invalid_argument("ledger key must not contain a line break");
}

} // namespace

/* {
  "責務": "job_key: 予定版・先後の参加者名・開始局面・root seed から生成ジョブの一意キーを作る",
  "引数": "black: 先手の参加者名 / white: 後手の参加者名 / opening_id: 開始局面の識別子 / root_seed: 生成全体のseed",
  "戻り値": "'|' 区切りのキー（league-v1|黒|白|opening|seed）",
  "処理": "各要素を連結する。'|' を含む名前・空の名前・改行を含む値は拒否する",
  "補足": "先後を入れ替えたジョブは黒と白の順が変わるため別キーになる（#500）"
} */
std::string job_key(std::string_view black, std::string_view white, std::string_view opening_id,
                    std::uint64_t root_seed) {
    validate_part(black, "black participant name");
    validate_part(white, "white participant name");
    validate_part(opening_id, "opening id");
    std::string key(kScheduleVersion);
    key += '|';
    key += black;
    key += '|';
    key += white;
    key += '|';
    key += opening_id;
    key += '|';
    key += std::to_string(static_cast<unsigned long long>(root_seed));
    return key;
}

/* {
  "責務": "derive_job_seed: root seed と job key から対局用の64bit seedを派生する",
  "引数": "root_seed: 生成全体のseed / key: job_key の結果",
  "戻り値": "決定論的な64bit seed",
  "処理": "key を FNV-1a で64bitに畳み、root seed と混合して splitmix64 で仕上げる",
  "補足": "ジョブの列挙順や並列 worker の順序に依存しない（#500）"
} */
std::uint64_t derive_job_seed(std::uint64_t root_seed, std::string_view key) {
    std::uint64_t hash = 14695981039346656037ULL; // FNV-1a の offset basis
    for (const char byte : key) {
        hash ^= static_cast<std::uint8_t>(byte);
        hash *= 1099511628211ULL; // FNV-1a の prime
    }
    std::uint64_t state = root_seed ^ hash;
    return splitmix64_next(state);
}

/* {
  "責務": "make_round_robin_jobs: 参加者全組合せの先後入替ジョブを固定順で作る",
  "引数": "configs: 参加者設定（league_configs の順） / opening_id: 開始局面の識別子 / root_seed: 生成全体のseed",
  "戻り値": "i<j の各組について (i先手,j先手) の順に並べたジョブ列。60体なら3540件",
  "処理": "組ごとに両方の先後を作り、キーと派生seedを付ける。参加者名が重複する設定は拒否する",
  "補足": "60体 × 先後入替 = 1770組 × 2 = 3540局/seed（#500 の対局配分）"
} */
std::vector<GameJob> make_round_robin_jobs(const std::vector<LeagueParticipantConfig>& configs,
                                           std::string_view opening_id, std::uint64_t root_seed) {
    std::set<std::string> names;
    for (const auto& config : configs) {
        if (!names.insert(config.name).second)
            throw std::invalid_argument("participant names must be unique");
    }
    std::vector<GameJob> jobs;
    jobs.reserve(configs.size() * (configs.size() - (configs.empty() ? 0 : 1)));
    for (std::size_t first = 0; first < configs.size(); ++first) {
        for (std::size_t second = first + 1; second < configs.size(); ++second) {
            const std::size_t sides[2][2]{{first, second}, {second, first}};
            for (const auto& side : sides) {
                GameJob job;
                job.black_index = side[0];
                job.white_index = side[1];
                job.key = job_key(configs[side[0]].name, configs[side[1]].name, opening_id, root_seed);
                job.opening_id = std::string(opening_id);
                job.seed = derive_job_seed(root_seed, job.key);
                jobs.push_back(std::move(job));
            }
        }
    }
    return jobs;
}

/* {
  "責務": "pending_jobs: 完了済みのキーを除き、同じキーの重複を最初の1件だけ残す",
  "引数": "jobs: 候補ジョブ列 / completed: 完了済みのjob key集合",
  "戻り値": "未完了で重複のないジョブ列（入力の順を保つ）",
  "処理": "各ジョブのキーを完了集合と照合し、未登録なら残して集合へ加える",
  "補足": "中断後の再開で、完了棋譜を再生成しないために使う（#500）"
} */
std::vector<GameJob> pending_jobs(const std::vector<GameJob>& jobs, const std::set<std::string>& completed) {
    std::set<std::string> seen = completed;
    std::vector<GameJob> pending;
    for (const auto& job : jobs) {
        if (seen.insert(job.key).second)
            pending.push_back(job);
    }
    return pending;
}

/* {
  "責務": "JobLedger::contains: キーが完了済みかを返す",
  "引数": "key: job key",
  "戻り値": "完了済みなら true",
  "処理": "集合を検索する",
  "補足": "なし"
} */
bool JobLedger::contains(std::string_view key) const {
    return keys_.count(std::string(key)) > 0;
}

/* {
  "責務": "JobLedger::commit: 完了したジョブのキーを登録する",
  "引数": "key: job key（空・改行を含む値は拒否）",
  "戻り値": "新規登録なら true。既に登録済みなら false（重複は登録しない）",
  "処理": "キーを検査し、集合へ挿入する",
  "補足": "同じジョブを再実行しても棋譜を二重登録しないための判定に使う"
} */
bool JobLedger::commit(std::string_view key) {
    validate_ledger_key(key);
    return keys_.insert(std::string(key)).second;
}

/* {
  "責務": "JobLedger::size: 登録済みキーの件数を返す",
  "引数": "なし",
  "戻り値": "登録件数",
  "処理": "集合の大きさを返す",
  "補足": "なし"
} */
std::size_t JobLedger::size() const noexcept {
    return keys_.size();
}

/* {
  "責務": "JobLedger::completed_keys: 完了済みキーの集合を返す",
  "引数": "なし",
  "戻り値": "完了済みキーの集合への参照（pending_jobs へ渡す）",
  "処理": "内部集合を参照として返す",
  "補足": "参照は台帳が生きている間だけ有効"
} */
const std::set<std::string>& JobLedger::completed_keys() const noexcept {
    return keys_;
}

/* {
  "責務": "JobLedger::serialize: 完了キーを1行1件の文字列へ変換する",
  "引数": "なし",
  "戻り値": "辞書順で各キーを改行で終えた文字列",
  "処理": "集合を順に書き出す",
  "補足": "deserialize で同じ集合に戻る"
} */
std::string JobLedger::serialize() const {
    std::string text;
    for (const auto& key : keys_) {
        text += key;
        text += '\n';
    }
    return text;
}

/* {
  "責務": "JobLedger::deserialize: serialize の結果から完了キーの台帳を復元する",
  "引数": "text: serialize の出力",
  "戻り値": "復元した台帳",
  "処理": "空行を除いて1行を1キーとして登録する。同じキーが2回現れる、またはキーが不正な台帳は破損として拒否する",
  "補足": "重複を黙って捨てると破損を隠すため、拒否する（#500）"
} */
JobLedger JobLedger::deserialize(std::string_view text) {
    JobLedger ledger;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        const std::string_view line = text.substr(start, end - start);
        start = end + 1;
        if (line.empty())
            continue;
        validate_ledger_key(line);
        if (!ledger.keys_.insert(std::string(line)).second)
            throw std::invalid_argument("ledger contains a duplicate key");
    }
    return ledger;
}

} // namespace kadoka::datagen
