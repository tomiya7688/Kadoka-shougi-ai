#include "kadoka/league/rating_rebuild.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::league::MatchConfig;
using kadoka::match_result_store::MatchRecord;
using kadoka::match_result_store::MatchResult;

// {
//   責務: [expect: 失敗した契約検証を理由付きでテスト失敗へ変換する]
//   引数: [condition: 成立を期待する条件] [message: 失敗理由]
// }
void expect(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_registry: 版の異なる3参加者を持つ検証用Registryを作る]
//   戻り値: [有効な参加者3名のRegistry]
// }
kadoka::best::ParticipantRegistry make_registry() {
    kadoka::best::ParticipantRegistry registry;
    for (const std::string& family : {"alpha", "beta", "gamma"}) {
        kadoka::best::Participant participant;
        participant.family = family;
        participant.model_id = family + ".model";
        participant.model_version = "1.0.0";
        participant.search_config_hash = kadoka::best::compute_config_hash({{"depth", "8"}});
        participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "usi"}});
        participant.time_control_config_hash = kadoka::best::compute_config_hash({{"byoyomi_ms", "1000"}});
        participant.id = kadoka::best::participant_id(participant);
        registry.register_participant(std::move(participant));
    }
    return registry;
}

// {
//   責務: [fixed_log: 対局計画の順に固定の結果を割り当てた確定記録を作る（4局目は未完了）]
//   引数: [plan: 対局計画]
//   戻り値: [計画と同じ順序の確定記録]
// }
std::vector<MatchRecord> fixed_log(const std::vector<MatchConfig>& plan) {
    const MatchResult results[] = {MatchResult::win_sente,  MatchResult::draw,      MatchResult::win_gote,
                                   MatchResult::incomplete, MatchResult::win_sente, MatchResult::win_gote};
    std::vector<MatchRecord> records;
    for (std::size_t index = 0; index < plan.size(); ++index) {
        MatchRecord record;
        record.match_id = plan[index].match_id;
        record.sente = plan[index].black.value;
        record.gote = plan[index].white.value;
        record.time_config.byoyomi_ms = 1000;
        record.result = results[index % std::size(results)];
        record.record_reference = "01ARZ3NDEKTSV4RRFFQ69G5FAV";
        records.push_back(record);
    }
    return records;
}

// {
//   責務: [normal_path: 対局のたびにratingを更新する正常経路で保存文書を作る]
//   引数: [registry: 参加者] [records: 確定記録] [count: 反映する先頭件数]
//   戻り値: [RatingStoreの保存文書]
// }
std::string normal_path(const kadoka::best::ParticipantRegistry& registry, const std::vector<MatchRecord>& records,
                        std::size_t count) {
    using kadoka::league::GameResult;
    kadoka::league::RatingStore store(registry);
    for (std::size_t index = 0; index < count; ++index) {
        const MatchRecord& record = records[index];
        if (record.result == MatchResult::incomplete)
            continue;
        store.record_result({record.sente}, {record.gote},
                            record.result == MatchResult::win_sente  ? GameResult::black_win
                            : record.result == MatchResult::win_gote ? GameResult::white_win
                                                                     : GameResult::draw);
    }
    return kadoka::league::serialize_rating_store(store);
}

// {
//   責務: [write_log: 指定した本文で正本ファイルを作り直す]
//   引数: [path: 正本] [text: 本文]
// }
void write_log(const std::filesystem::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
    expect(static_cast<bool>(out), "fixture log should be writable");
}

// {
//   責務: [join_records: 確定記録をJSON Lines本文へ変換する]
//   引数: [records: 確定記録]
//   戻り値: [各行が改行で終わる本文]
// }
std::string join_records(const std::vector<MatchRecord>& records) {
    std::string text;
    for (const MatchRecord& record : records)
        text += kadoka::match_result_store::serialize_match_record(record) + "\n";
    return text;
}

} // namespace

// {
//   責務: [main: 正本からの再構築の一致、中断・再開、末尾復旧、破損注入の失敗報告を検証する]
//   戻り値: [全検証成功時0、失敗時1]
// }
int main() {
    const std::filesystem::path path = std::filesystem::current_path() / "kadoka_rating_rebuild_test.jsonl";
    int status = 0;
    try {
        const auto registry = make_registry();
        const auto plan = kadoka::league::create_schedule(registry, {});
        const auto records = fixed_log(plan);
        expect(records.size() == 6, "three participants should give six planned games");
        const std::string expected = normal_path(registry, records, records.size());

        // 中断位置ごとに、再開前の一致と、残りを追記した後の最終一致を確認する。
        for (std::size_t cut = 0; cut <= records.size(); ++cut) {
            write_log(path, join_records({records.begin(), records.begin() + static_cast<std::ptrdiff_t>(cut)}));
            const auto partial = kadoka::league::rebuild_rating_store(path, registry, plan);
            const std::string checkpoint = kadoka::league::serialize_rating_store(partial.store);
            expect(checkpoint == normal_path(registry, records, cut), "partial rebuild should match the normal path");

            kadoka::match_result_store::MatchResultStore log(path);
            for (std::size_t index = cut; index < records.size(); ++index)
                log.append(records[index]);
            const auto resumed = kadoka::league::rebuild_rating_store(path, registry, plan, checkpoint);
            expect(kadoka::league::serialize_rating_store(resumed.store) == expected,
                   "resumed rebuild should match the uninterrupted run");
            expect(resumed.games.size() == records.size() && !resumed.discarded_partial_tail,
                   "all planned games should be retained");
            for (std::size_t index = 0; index < resumed.games.size(); ++index) {
                const auto& game = resumed.games[index];
                expect(game.order == index + 1 && game.match_id == plan[index].match_id &&
                           game.black.value == records[index].sente && game.white.value == records[index].gote &&
                           game.black_version == "1.0.0" && game.white_version == "1.0.0" &&
                           game.rated == (records[index].result != MatchResult::incomplete),
                       "rebuild should keep match ID, order and participant versions");
            }
        }

        // 末尾切断: 書きかけの行だけを除外して報告し、切り詰めてから再開できる。
        const std::string full = join_records(records);
        const std::string head = join_records({records.begin(), records.end() - 1});
        write_log(path, full.substr(0, full.size() - 10));
        const auto truncated = kadoka::league::rebuild_rating_store(path, registry, plan);
        expect(truncated.discarded_partial_tail && truncated.valid_bytes == head.size() &&
                   truncated.games.size() == records.size() - 1,
               "partial tail should be reported and excluded");
        std::filesystem::resize_file(path, truncated.valid_bytes);
        kadoka::match_result_store::MatchResultStore(path).append(records.back());
        expect(kadoka::league::serialize_rating_store(
                   kadoka::league::rebuild_rating_store(path, registry, plan).store) == expected,
               "recovered log should resume to the same rating");

        // 改行だけが欠けた末尾行は完全な記録なので採用する。
        write_log(path, full.substr(0, full.size() - 1));
        const auto unterminated = kadoka::league::rebuild_rating_store(path, registry, plan);
        expect(!unterminated.discarded_partial_tail && unterminated.games.size() == records.size() &&
                   unterminated.valid_bytes == full.size() - 1,
               "complete record without newline should be kept");

        // {
        //   責務: [rejects: 注入した破損が指定の理由で失敗することを検証する]
        //   引数: [text: 破損した正本] [reason: エラーに含まれる語] [checkpoint: 保存済みrating]
        // }
        const auto rejects = [&](const std::string& text, const std::string& reason,
                                 const std::optional<std::string>& checkpoint = std::nullopt) {
            write_log(path, text);
            try {
                (void)kadoka::league::rebuild_rating_store(path, registry, plan, checkpoint);
            } catch (const std::runtime_error& error) {
                expect(std::string(error.what()).find(reason) != std::string::npos,
                       reason + " expected, got: " + error.what());
                return;
            }
            throw std::runtime_error("corruption was silently accepted: " + reason);
        };

        rejects(full + join_records({records.back()}), "duplicate match_id");
        auto changed = records;
        changed.push_back(records[1]);
        changed.back().result = MatchResult::win_sente;
        rejects(join_records(changed), "conflicting records");

        changed = records;
        std::swap(changed[2].sente, changed[2].gote);
        rejects(join_records(changed), "participants contradict");
        changed = records;
        changed[2].match_id = "match-99999999";
        rejects(join_records(changed), "match order differs");
        changed = records;
        std::swap(changed[1], changed[2]);
        rejects(join_records(changed), "match order differs");
        changed = records;
        changed.erase(changed.begin() + 2);
        rejects(join_records(changed), "match order differs");

        // 改行で終わる壊れた行は、途中でも末尾でも復旧せず失敗にする。
        rejects(head + "{broken\n", "corrupted record");
        rejects("{broken\n" + full, "corrupted record");
        rejects(full + "\n", "corrupted record");

        // 勝敗の改変と行境界の切断は、保存済みratingとの照合で検出する。
        changed = records;
        changed[0].result = MatchResult::win_gote;
        rejects(join_records(changed), "contradicts saved rating", expected);
        rejects(head, "shorter than the saved rating", expected);

        std::filesystem::remove(path);
        bool missing_rejected = false;
        try {
            (void)kadoka::league::rebuild_rating_store(path, registry, plan);
        } catch (const std::runtime_error&) {
            missing_rejected = true;
        }
        expect(missing_rejected, "missing log should fail explicitly");
    } catch (const std::exception& error) {
        std::cerr << "kadoka_rating_rebuild_test failed: " << error.what() << '\n';
        status = 1;
    }
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    return status;
}
