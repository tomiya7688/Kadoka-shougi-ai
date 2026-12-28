#include "kadoka/fuzzy/archive.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <utility>

namespace kadoka::fuzzy {

namespace {

// 保存形式の見出し。
constexpr std::string_view kArchiveFormat = "kadoka.fuzzy_archive.v1";

// {
//   責務: [next_line: 文書から1行を取り出す],
//   引数: [text: 残りの文書（取り出した分を進める）],
//   戻り値: [改行を除く1行。改行が無ければ nullopt]
// }
std::optional<std::string_view> next_line(std::string_view& text) {
    const std::size_t end = text.find('\n');
    if (end == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view line = text.substr(0, end);
    text.remove_prefix(end + 1);
    return line;
}

// {
//   責務: [take_field: 1行からタブの前の項目を取り出す],
//   引数: [line: 残りの行（取り出した分を進める）],
//   戻り値: [項目]
// }
std::string_view take_field(std::string_view& line) {
    const std::size_t end = line.find('\t');
    const std::string_view field = line.substr(0, end);
    line.remove_prefix(end == std::string_view::npos ? line.size() : end + 1);
    return field;
}

} // namespace

// {
//   責務: [judge_promotion: 条件を順に調べる],
//   引数: [evidence: 測定値] [criteria: 条件],
//   戻り値: [判定名]
// }
std::string judge_promotion(const PromotionEvidence& evidence, const PromotionCriteria& criteria) {
    if (criteria.min_games == 0 || evidence.games < criteria.min_games) {
        return "needs_more_games";
    }
    if (!(evidence.score_rate >= criteria.min_score_rate)) {
        return "score_rate";
    }
    if (!evidence.candidate.loss || !evidence.champion.loss ||
        !(*evidence.candidate.loss <= *evidence.champion.loss + criteria.max_loss)) {
        return "holdout_loss";
    }
    if (evidence.candidate.rule_count > criteria.max_rules) {
        return "rule_count";
    }
    if (evidence.candidate.conflicts > criteria.max_conflicts) {
        return "conflicts";
    }
    if (!(evidence.eval_micros <= criteria.max_eval_micros)) {
        return "eval_time";
    }
    return "promote";
}

// {
//   責務: [add: 記録を追加する],
//   引数: [record: 記録],
//   エラー: [不正な記録は invalid_argument]
// }
void KnowledgeArchive::add(ArchiveRecord record) {
    const auto bad = [](const std::string& text, const char* forbidden) {
        return text.find_first_of(forbidden) != std::string::npos;
    };
    if (!validate_knowledge(record.knowledge) || bad(record.reason, "\t\r\n") ||
        std::any_of(record.games.begin(), record.games.end(),
                    [&bad](const std::string& game) { return game.empty() || bad(game, "\t\r\n,"); }) ||
        std::any_of(records_.begin(), records_.end(), [&record](const ArchiveRecord& old) {
            return old.knowledge.version == record.knowledge.version;
        })) {
        throw std::invalid_argument("invalid fuzzy archive record");
    }
    if (record.accepted) {
        champions_.push_back(record.knowledge.version);
    }
    records_.push_back(std::move(record));
}

// {
//   責務: [champion: 現 Champion を探す],
//   戻り値: [知識か nullptr]
// }
const KnowledgeSet* KnowledgeArchive::champion() const {
    if (champions_.empty()) {
        return nullptr;
    }
    for (const ArchiveRecord& record : records_) {
        if (record.knowledge.version == champions_.back()) {
            return &record.knowledge;
        }
    }
    return nullptr;
}

// {
//   責務: [rollback: 直前へ戻す],
//   戻り値: [戻せれば true]
// }
bool KnowledgeArchive::rollback() {
    if (champions_.size() < 2) {
        return false;
    }
    champions_.pop_back();
    return true;
}

// {
//   責務: [records: 記録を返す],
//   戻り値: [記録の列]
// }
const std::vector<ArchiveRecord>& KnowledgeArchive::records() const {
    return records_;
}

// {
//   責務: [serialize: テキストにする],
//   戻り値: [文書],
//   処理: [1: 記録ごとに見出し行と知識の本文を書く] [2: Champion の履歴を書く]
// }
std::string KnowledgeArchive::serialize() const {
    std::string text(kArchiveFormat);
    text += "\n";
    for (const ArchiveRecord& record : records_) {
        const std::string body = serialize_knowledge(record.knowledge);
        std::string games;
        for (const std::string& game : record.games) {
            games += (games.empty() ? "" : ",") + game;
        }
        text += std::string("record\t") + (record.accepted ? "1" : "0") + "\t" + record.reason + "\t" + games + "\t" +
                std::to_string(body.size()) + "\n" + body;
    }
    for (const std::string& version : champions_) {
        text += "champion\t" + version + "\n";
    }
    return text;
}

// {
//   責務: [deserialize: 復元する],
//   引数: [text: 文書],
//   戻り値: [archive か nullopt],
//   処理: [1: 記録を読む] [2: Champion の履歴を読み、採用済みの版かを確かめる]
// }
std::optional<KnowledgeArchive> KnowledgeArchive::deserialize(std::string_view text) {
    const auto header = next_line(text);
    if (!header || *header != kArchiveFormat) {
        return std::nullopt;
    }
    KnowledgeArchive archive;
    std::vector<std::string> champions;
    while (!text.empty()) {
        auto line = next_line(text);
        if (!line) {
            return std::nullopt;
        }
        const std::string_view tag = take_field(*line);
        if (tag == "champion") {
            champions.emplace_back(*line);
            continue;
        }
        const std::string_view accepted = take_field(*line);
        ArchiveRecord record;
        record.accepted = accepted == "1";
        record.reason = take_field(*line);
        std::string_view games = take_field(*line);
        while (!games.empty()) {
            const std::size_t end = games.find(',');
            record.games.emplace_back(games.substr(0, end));
            games.remove_prefix(end == std::string_view::npos ? games.size() : end + 1);
        }
        std::size_t size = 0;
        const auto parsed = std::from_chars(line->data(), line->data() + line->size(), size);
        if (tag != "record" || (accepted != "0" && accepted != "1") || parsed.ec != std::errc() ||
            parsed.ptr != line->data() + line->size() || size > text.size()) {
            return std::nullopt;
        }
        auto knowledge = deserialize_knowledge(text.substr(0, size));
        if (!knowledge) {
            return std::nullopt;
        }
        text.remove_prefix(size);
        record.knowledge = std::move(*knowledge);
        try {
            archive.add(std::move(record));
        } catch (const std::invalid_argument&) {
            return std::nullopt;
        }
    }
    for (const std::string& version : champions) {
        if (std::find(archive.champions_.begin(), archive.champions_.end(), version) == archive.champions_.end()) {
            return std::nullopt;
        }
    }
    archive.champions_ = std::move(champions);
    return archive;
}

} // namespace kadoka::fuzzy
