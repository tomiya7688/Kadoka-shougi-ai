#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/underground_search/underground_search.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::shogi;
using namespace kadoka::shogi::underground_search;

int failures = 0;

/*
{
  "責務": { "check": "条件が偽なら失敗として数え、名前を標準エラーへ出す" },
  "引数": {
    "condition": "検証する条件",
    "name": "検証の名前"
  },
  "副作用": { "failures": "失敗の数を増やす" }
}
*/
void check(bool condition, const std::string& name) {
    if (!condition) {
        failures += 1;
        std::cerr << "FAILED: " << name << '\n';
    }
}

/*
{
  "責務": { "same_move": "2 つの着手が同じかを判定する" },
  "引数": {
    "lhs": "一方の着手",
    "rhs": "もう一方の着手"
  },
  "戻り値": { "same": "全フィールドが一致すれば true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "is_legal_move": "着手が局面の合法手に含まれるかを判定する" },
  "引数": {
    "position": "局面",
    "move": "判定する着手"
  },
  "戻り値": { "legal": "合法手なら true" }
}
*/
bool is_legal_move(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (same_move(legal, move)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "test_determinism": "同じ入力・同じ cache 状態で node 上限の探索が同じ結果になることを確かめる" },
  "処理": ["新しい cache で 2 回探索し、手・点数・展開数・停止理由を比べる"]
}
*/
void test_determinism() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    UndergroundConfig config;
    config.max_depth = 2;
    SearchLimits limits;
    limits.node_limit = 200;
    const std::atomic<bool> cancel{false};

    SearchCache first_cache(config.cache_budget_bytes);
    const UndergroundOutcome first = run_underground_search(start, history, limits, config, first_cache, cancel);
    SearchCache second_cache(config.cache_budget_bytes);
    const UndergroundOutcome second = run_underground_search(start, history, limits, config, second_cache, cancel);

    check(is_legal_move(start, first.result.best_move), "determinism: best move is legal");
    check(same_move(first.result.best_move, second.result.best_move), "determinism: same best move");
    check(first.result.score_cp == second.result.score_cp, "determinism: same score");
    check(first.expanded == second.expanded && first.expanded <= 200, "determinism: same expansion count within limit");
    check(first.stop == second.stop, "determinism: same stop reason");
}

/*
{
  "責務": { "test_node_limit": "node 上限で止まり、展開数が上限を超えないことを確かめる" }
}
*/
void test_node_limit() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    UndergroundConfig config;
    config.max_depth = 4;
    SearchLimits limits;
    limits.node_limit = 5;
    SearchCache cache(config.cache_budget_bytes);
    const std::atomic<bool> cancel{false};

    const UndergroundOutcome outcome = run_underground_search(start, history, limits, config, cache, cancel);
    check(outcome.stop == "node_limit", "node_limit: stop reason");
    check(outcome.expanded == 5, "node_limit: expansions equal the limit");
    check(outcome.completed_depth == 0, "node_limit: a partial layer is not trusted");
    check(is_legal_move(start, outcome.result.best_move), "node_limit: best move is legal");
}

/*
{
  "責務": { "test_full_layer": "深さ 2 の上限で根の子局面を全て展開し、各根手が完了層 1 を得ることを確かめる" }
}
*/
void test_full_layer() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    UndergroundConfig config;
    config.max_depth = 2;
    SearchCache cache(config.cache_budget_bytes);
    const std::atomic<bool> cancel{false};

    const UndergroundOutcome outcome = run_underground_search(start, history, SearchLimits{}, config, cache, cancel);
    const std::size_t arm_count = generate_legal_moves(start).size();
    check(outcome.stop == "max_depth", "full layer: stop at max depth");
    check(outcome.completed_depth == 1, "full layer: layer 1 completed");
    check(outcome.expanded == arm_count, "full layer: every root child expanded once");
    check(outcome.arms.size() == arm_count, "full layer: one arm per legal move");
    bool all_complete = true;
    for (const UndergroundArmStats& arm : outcome.arms) {
        all_complete = all_complete && arm.depth_complete == 1 && arm.reached >= 1;
    }
    check(all_complete, "full layer: every arm complete with reach");
}

/*
{
  "責務": { "test_memory_limit": "メモリ上限を超えると memory_limit で止まり、結果は合法手のままであることを確かめる" }
}
*/
void test_memory_limit() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    UndergroundConfig config;
    config.max_depth = 4;
    config.memory_budget_bytes = 1;
    SearchCache cache(config.cache_budget_bytes);
    const std::atomic<bool> cancel{false};

    const UndergroundOutcome outcome = run_underground_search(start, history, SearchLimits{}, config, cache, cancel);
    check(outcome.stop == "memory_limit", "memory limit: stop reason");
    check(outcome.completed_depth == 0, "memory limit: no completed layer");
    check(outcome.estimated_bytes > config.memory_budget_bytes, "memory limit: estimate exceeds budget");
    check(is_legal_move(start, outcome.result.best_move), "memory limit: best move is legal");
}

/*
{
  "責務": { "test_cancel": "中断旗が立っていれば展開せずに cancel で止まることを確かめる" }
}
*/
void test_cancel() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    UndergroundConfig config;
    SearchCache cache(config.cache_budget_bytes);
    const std::atomic<bool> cancel{true};

    const UndergroundOutcome outcome = run_underground_search(start, history, SearchLimits{}, config, cache, cancel);
    check(outcome.stop == "cancel", "cancel: stop reason");
    check(outcome.expanded == 0, "cancel: no expansion");
    check(is_legal_move(start, outcome.result.best_move), "cancel: best move is legal");
}

/*
{
  "責務": { "test_cache_equivalence": "L2 cache の命中の有無で結果が変わらず、命中だけが増えることを確かめる" }
}
*/
void test_cache_equivalence() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    UndergroundConfig config;
    config.max_depth = 2;
    SearchLimits limits;
    limits.node_limit = 100;
    const std::atomic<bool> cancel{false};

    SearchCache warm(config.cache_budget_bytes);
    static_cast<void>(run_underground_search(start, history, limits, config, warm, cancel));
    const UndergroundOutcome cached = run_underground_search(start, history, limits, config, warm, cancel);

    SearchCache disabled(0);
    const UndergroundOutcome uncached = run_underground_search(start, history, limits, config, disabled, cancel);

    check(cached.cache_hits > 0, "cache: warm run hits the cache");
    check(uncached.cache_hits == 0, "cache: disabled cache never hits");
    check(same_move(cached.result.best_move, uncached.result.best_move), "cache: same best move");
    check(cached.result.score_cp == uncached.result.score_cp, "cache: same score");
    check(cached.expanded == uncached.expanded, "cache: same expansions");
}

/*
{
  "責務": { "test_hash_collision": "同じ鍵で別局面の記録を完全照合で区別し、衝突を数えることを確かめる" }
}
*/
void test_hash_collision() {
    const Position start = Position::startpos();
    const Position other = start.after_move(generate_legal_moves(start).front());
    TranspositionTable table;
    const TranspositionTable::Insertion first = table.find_or_insert(7, start, 0);
    const TranspositionTable::Insertion second = table.find_or_insert(7, other, 1);
    const TranspositionTable::Insertion again = table.find_or_insert(7, start, 0);
    check(first.inserted, "collision: first insert");
    check(second.inserted && second.index != first.index, "collision: different position gets its own record");
    check(!again.inserted && again.index == first.index, "collision: same position is found");
    check(table.collisions() == 1, "collision: one collision counted");
}

/*
{
  "責務": { "test_cache_eviction": "上限を超えたら命中の多い記録を残し、再利用の少ない記録から追い出すことを確かめる" }
}
*/
void test_cache_eviction() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    const Position a = start.after_move(moves[0]);
    const Position b = start.after_move(moves[1]);
    const Position c = start.after_move(moves[2]);

    SearchCache probe(1ULL << 20);
    probe.store(1, a, 0);
    const std::size_t one_record = probe.bytes();

    SearchCache cache(2 * one_record + 1);
    cache.store(1, a, 10);
    check(cache.find(1, a).has_value(), "eviction: stored record is found");
    cache.store(2, b, 20);
    cache.store(3, c, 30);
    check(cache.size() == 2, "eviction: budget keeps two records");
    check(cache.bytes() <= 2 * one_record + 1, "eviction: bytes within budget");
    check(cache.find(1, a).has_value(), "eviction: frequently hit record survives");
}

/*
{
  "責務": { "test_cache_snapshot": "snapshot の往復・評価版の拒否・不正な行の拒否で内容が変わらないことを確かめる（Issue #416）" }
}
*/
void test_cache_snapshot() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    const Position a = start.after_move(moves[0]);
    const Position b = start.after_move(moves[1]);

    SearchCache source(1ULL << 20);
    source.begin_generation();
    source.store(11, a, 10);
    source.store(22, b, -20);
    const std::string snapshot = source.to_snapshot();

    SearchCache restored(1ULL << 20);
    restored.load_snapshot(snapshot);
    check(restored.size() == 2, "snapshot: roundtrip keeps the records");
    check(restored.to_snapshot() == snapshot, "snapshot: roundtrip text is identical");
    check(restored.find(11, a) == std::optional<std::int32_t>(10), "snapshot: restored value is found");
    check(restored.find(22, b) == std::optional<std::int32_t>(-20), "snapshot: restored negative value is found");

    const std::string stale_text = std::string("underground_search_cache_snapshot v1\nruleset ") +
                                   std::to_string(kRulesetVersion + 1) +
                                   snapshot.substr(snapshot.find('\n', snapshot.find("ruleset")));
    SearchCache stale(1ULL << 20);
    stale.store(7, start, 1);
    bool stale_rejected = false;
    try {
        stale.load_snapshot(stale_text);
    } catch (const std::invalid_argument&) {
        stale_rejected = true;
    }
    check(stale_rejected, "snapshot: stale ruleset is rejected");
    check(stale.size() == 1 && stale.find(7, start).has_value(), "snapshot: rejected load keeps the old content");

    const std::string broken_text = snapshot + "record zz 0 0 0 broken\n";
    bool broken_rejected = false;
    try {
        stale.load_snapshot(broken_text);
    } catch (const std::invalid_argument&) {
        broken_rejected = true;
    }
    check(broken_rejected, "snapshot: broken record line is rejected");
    check(stale.size() == 1, "snapshot: broken load keeps the old content");

    const std::string duplicate_text = snapshot + snapshot.substr(snapshot.find("record"));
    bool duplicate_rejected = false;
    try {
        stale.load_snapshot(duplicate_text);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    check(duplicate_rejected, "snapshot: duplicated key is rejected");
}

/*
{
  "責務": { "test_cache_snapshot_file": "snapshot の原子的なファイル保存と読込を確かめる（往復・一時ファイルの不残存・置換・失敗時の既存内容の維持）" },
  "処理": [
    "作業用ファイルを現在のディレクトリに作り、終わりに消す",
    "保存して読み込み、文字列が一致することを確かめる",
    "上書き後に新しい内容へ置き換わることと、一時ファイルが残らないことを確かめる",
    "存在しない場所への保存・存在しないファイルの読込は runtime_error、版の古い内容は invalid_argument で拒否され、既存の内容が残ることを確かめる"
  ]
}
*/
void test_cache_snapshot_file() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    const Position a = start.after_move(moves[0]);
    const Position b = start.after_move(moves[1]);
    const std::filesystem::path path = std::filesystem::current_path() / "underground_snapshot_file_test.snap";
    const std::filesystem::path temp = std::filesystem::path(path).concat(".tmp");
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    std::filesystem::remove(temp, ignored);

    SearchCache source(1ULL << 20);
    source.begin_generation();
    source.store(11, a, 10);
    source.store(22, b, -20);
    source.save_snapshot_file(path);
    check(std::filesystem::exists(path), "snapshot file: file is written");
    check(!std::filesystem::exists(temp), "snapshot file: temp file is not left");

    SearchCache restored(1ULL << 20);
    restored.load_snapshot_file(path);
    check(restored.to_snapshot() == source.to_snapshot(), "snapshot file: roundtrip text is identical");
    check(restored.find(22, b) == std::optional<std::int32_t>(-20), "snapshot file: restored value is found");

    SearchCache overwritten(1ULL << 20);
    overwritten.store(7, start, 1);
    overwritten.save_snapshot_file(path);
    SearchCache reloaded(1ULL << 20);
    reloaded.load_snapshot_file(path);
    check(reloaded.size() == 1 && reloaded.find(7, start).has_value(), "snapshot file: overwrite replaces the content");
    check(!std::filesystem::exists(temp), "snapshot file: temp file is not left after overwrite");

    bool missing_directory_rejected = false;
    try {
        source.save_snapshot_file(std::filesystem::current_path() / "no_such_dir_416" / "x.snap");
    } catch (const std::runtime_error&) {
        missing_directory_rejected = true;
    }
    check(missing_directory_rejected, "snapshot file: save into a missing directory is rejected");

    bool missing_file_rejected = false;
    try {
        SearchCache none(1ULL << 20);
        none.load_snapshot_file(std::filesystem::current_path() / "no_such_file_416.snap");
    } catch (const std::runtime_error&) {
        missing_file_rejected = true;
    }
    check(missing_file_rejected, "snapshot file: load of a missing file is rejected");

    {
        std::ofstream stale(path, std::ios::binary | std::ios::trunc);
        stale << "underground_search_cache_snapshot v1\nruleset " << (kRulesetVersion + 1) << "\ngeneration 0\n";
    }
    bool stale_rejected = false;
    try {
        reloaded.load_snapshot_file(path);
    } catch (const std::invalid_argument&) {
        stale_rejected = true;
    }
    check(stale_rejected, "snapshot file: stale ruleset file is rejected");
    check(reloaded.size() == 1 && reloaded.find(7, start).has_value(),
          "snapshot file: rejected load keeps the old content");

    std::filesystem::remove(path, ignored);
    std::filesystem::remove(temp, ignored);
}

/*
{
  "責務": { "test_engine": "Engine 派生の名前・履歴つき探索・中断・不正な履歴の拒否を確かめる" }
}
*/
void test_engine() {
    const Position start = Position::startpos();
    UndergroundConfig config;
    config.max_depth = 2;
    UndergroundSearchEngine engine(config);
    check(engine.name() == "pure_underground_search", "engine: name");
    check(engine.history_aware(), "engine: history aware");

    SearchLimits limits;
    limits.node_limit = 50;
    const SearchResult result = engine.search(start, limits);
    check(is_legal_move(start, result.best_move), "engine: best move is legal");

    engine.request_cancel();
    check(engine.cancel_requested(), "engine: cancel requested");
    const SearchResult cancelled = engine.search(start, limits);
    check(cancelled.info.find("stop=cancel") != std::string::npos, "engine: cancel is reported");
    engine.clear_cancel();
    check(!engine.cancel_requested(), "engine: cancel cleared");

    const std::vector<Position> empty_history;
    bool rejected = false;
    try {
        const SearchRequest request{start, limits, SearchHistoryView{std::span<const Position>(empty_history)}};
        static_cast<void>(engine.search(request));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "engine: empty history is rejected");

    bool config_rejected = false;
    try {
        UndergroundConfig bad;
        bad.max_depth = 0;
        UndergroundSearchEngine invalid(bad);
    } catch (const std::invalid_argument&) {
        config_rejected = true;
    }
    check(config_rejected, "engine: max_depth 0 is rejected");
}

/*
{
  "責務": { "test_interleave_order": "層の展開順が根手ごとの round-robin になり、同じ根手の中では入力の順を保つことを確かめる（#416 の幅優先の順序規則）" }
}
*/
void test_interleave_order() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    TranspositionTable table;
    std::vector<std::uint32_t> indices;
    for (std::size_t i = 0; i < 5; ++i) {
        const Position child = start.after_move(moves[i]);
        indices.push_back(table.find_or_insert(position_key(child), child, 1).index);
    }
    // 根手 0 に a・b・d、根手 1 に c、根手 2 に e を付ける。
    table.add_root(indices[0], 0);
    table.add_root(indices[1], 0);
    table.add_root(indices[2], 1);
    table.add_root(indices[3], 0);
    table.add_root(indices[4], 2);
    const std::vector<std::uint32_t> layer = {indices[0], indices[1], indices[2], indices[3], indices[4]};
    const std::vector<std::uint32_t> expected = {indices[0], indices[2], indices[4], indices[1], indices[3]};
    check(interleave_by_root(table, layer, 3) == expected, "interleave: round-robin over roots in input order");
    check(interleave_by_root(table, {}, 3).empty(), "interleave: empty layer gives empty order");
    const std::vector<std::uint32_t> single = {indices[0], indices[1], indices[3]};
    check(interleave_by_root(table, single, 1) == single, "interleave: one root keeps input order");
}

/*
{
  "責務": { "test_root_support_merge": "根手の参照の併合が重複を除き、並びを保ち、TT の add_root と同じ結果になることを確かめる（#416 の Hash 再利用）" }
}
*/
void test_root_support_merge() {
    const std::vector<std::uint32_t> merged = merge_root_support({1, 2}, {2, 3, 3, 4});
    check(merged == std::vector<std::uint32_t>({1, 2, 3, 4}), "merge: duplicates removed and order kept");
    check(merge_root_support({}, {}).empty(), "merge: both empty gives empty");
    check(merge_root_support({5}, {}) == std::vector<std::uint32_t>({5}), "merge: empty incoming keeps existing");

    // 同じ局面への別経路の到達は、記録を増やさず根手の参照だけを併合する。
    const Position start = Position::startpos();
    const Position child = start.after_move(generate_legal_moves(start).front());
    TranspositionTable table;
    const std::uint32_t index = table.find_or_insert(position_key(child), child, 1).index;
    table.add_root(index, 1);
    table.add_root(index, 2);
    const std::vector<std::uint32_t> expected = merge_root_support({1, 2}, {2, 3, 3, 4});
    table.add_root(index, 2);
    table.add_root(index, 3);
    table.add_root(index, 3);
    table.add_root(index, 4);
    check(table.entry(index).roots == expected, "reuse: add_root matches merge_root_support");
    check(table.size() == 1, "reuse: same position keeps one record");
}

} // namespace

int main() {
    test_determinism();
    test_node_limit();
    test_full_layer();
    test_memory_limit();
    test_cancel();
    test_cache_equivalence();
    test_hash_collision();
    test_cache_eviction();
    test_cache_snapshot();
    test_cache_snapshot_file();
    test_engine();
    test_interleave_order();
    test_root_support_merge();
    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "pure_underground_search_test passed\n";
    return 0;
}
