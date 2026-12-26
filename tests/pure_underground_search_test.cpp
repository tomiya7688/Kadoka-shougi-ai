#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/underground_search/underground_search.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <optional>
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
  "責務": { "test_snapshot": "snapshot の往復・版の不一致の拒否・破損の拒否・ファイルの保存と読込を確かめる" }
}
*/
void test_snapshot() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    const Position a = start.after_move(moves[0]);
    const Position b = start.after_move(moves[1]);

    SearchCache cache(1ULL << 20);
    cache.begin_generation();
    cache.store(position_key(a), a, 15);
    cache.store(position_key(b), b, -7);
    cache.begin_generation();
    static_cast<void>(cache.find(position_key(a), a));

    const std::string text = cache.serialize();
    check(text == cache.serialize(), "snapshot: serialize is deterministic");
    SearchCache restored = SearchCache::deserialize(text, 1ULL << 20);
    check(restored.size() == cache.size(), "snapshot: roundtrip keeps record count");
    check(restored.bytes() == cache.bytes(), "snapshot: roundtrip keeps byte count");
    check(restored.serialize() == text, "snapshot: roundtrip text is identical");
    check(restored.find(position_key(a), a) == std::optional<std::int32_t>(15), "snapshot: roundtrip keeps value a");

    bool stale_rejected = false;
    std::string stale = text;
    stale.replace(stale.find("ruleset=") + 8, 1, std::to_string(kRulesetVersion + 1));
    try {
        static_cast<void>(SearchCache::deserialize(stale, 1ULL << 20));
    } catch (const std::invalid_argument&) {
        stale_rejected = true;
    }
    check(stale_rejected, "snapshot: stale ruleset is rejected");

    bool broken_rejected = false;
    std::string broken = text;
    const std::size_t hex_pos = broken.find('\n', broken.find("ruleset=")) + 1;
    broken[hex_pos] = broken[hex_pos] == '0' ? '1' : '0';
    try {
        static_cast<void>(SearchCache::deserialize(broken, 1ULL << 20));
    } catch (const std::invalid_argument&) {
        broken_rejected = true;
    }
    check(broken_rejected, "snapshot: key that does not match the position is rejected");

    const std::filesystem::path path = std::filesystem::temp_directory_path() / "kadoka_underground_snapshot_test.txt";
    save_snapshot(cache, path);
    const SearchCache loaded = load_snapshot(path, 1ULL << 20);
    check(loaded.serialize() == text, "snapshot: file roundtrip");
    check(!std::filesystem::exists(path.string() + ".tmp"), "snapshot: temporary file is renamed away");
    std::filesystem::remove(path);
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
    test_engine();
    test_snapshot();
    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "pure_underground_search_test passed\n";
    return 0;
}
