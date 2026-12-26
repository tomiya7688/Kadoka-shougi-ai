#include "kadoka/underground_search/underground_search.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::shogi::underground_search {

namespace {

constexpr std::uint32_t kNoIndex = std::numeric_limits<std::uint32_t>::max();

constexpr double kProvenWinScore = 2.0;

constexpr std::size_t kHeadNodeBytes = sizeof(std::uint64_t) + sizeof(std::uint32_t) + 16;

constexpr std::size_t kCacheNodeOverhead = 32;

/*
{
  "責務": { "mix64": "64bit の値を混ぜて散らす（局面の鍵を作る）" },
  "処理": ["splitmix64 の混合関数で値を変換する"],
  "引数": { "value": "混ぜる値" },
  "戻り値": { "mixed": "混ぜた後の値" },
  "副作用": { "なし": "純粋関数" }
}
*/
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

/*
{
  "責務": { "root_view_value": "手番側視点の評価値（cp）を、根視点の [-1,1] へ写す" },
  "処理": [
    "cp を scale_cp で割る",
    "手番が根と違えば符号を反転する",
    "[-1,1] に丸める"
  ],
  "引数": {
    "mover_cp": "手番側視点の評価値（cp）",
    "mover": "評価した局面の手番",
    "root": "根局面の手番",
    "scale_cp": "換算の除数（1 以上）"
  },
  "戻り値": { "value": "根視点の値 [-1,1]" },
  "副作用": { "なし": "純粋関数" }
}
*/
double root_view_value(std::int32_t mover_cp, Color mover, Color root, std::int32_t scale_cp) {
    const double view = static_cast<double>(mover_cp) / static_cast<double>(scale_cp);
    const double root_view = mover == root ? view : -view;
    return std::clamp(root_view, -1.0, 1.0);
}

/*
{
  "責務": { "terminal_reward": "Core の終端判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根ならば +1、そうでなければ -1",
    "敗者があれば、敗者が根ならば -1、そうでなければ +1",
    "どちらも無ければ 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[-1,1]" }
}
*/
double terminal_reward(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? 1.0 : -1.0;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "cache_record_bytes": "cache の 1 記録の推定バイト数を返す" },
  "戻り値": { "bytes": "局面の複製・評価値・命中数・最終使用世代と節点の推定の合計" }
}
*/
std::size_t cache_record_bytes() {
    return sizeof(Position) + sizeof(std::int32_t) + 2 * sizeof(std::uint64_t) + kCacheNodeOverhead;
}

/*
{
  "責務": { "stop_reason": "次の展開へ進めるかを確かめ、止める理由を返す" },
  "処理": [
    "中断旗が立っていれば cancel",
    "時間上限を超えていれば time_limit",
    "展開数が node 上限に達していれば node_limit",
    "推定メモリが上限を超えていれば memory_limit",
    "どれでもなければ空文字を返す"
  ],
  "引数": {
    "cancel": "中断旗",
    "started": "探索の開始時刻",
    "time_limit": "時間上限。空なら上限なし",
    "expanded": "これまでの展開数",
    "node_limit": "展開数の上限。空なら上限なし",
    "estimated_bytes": "現在の推定バイト数",
    "memory_budget": "推定バイトの上限"
  },
  "戻り値": { "reason": "止める理由。進めるなら空文字" },
  "副作用": { "なし": "状態は変更しない" }
}
*/
std::string stop_reason(const std::atomic<bool>& cancel, std::chrono::steady_clock::time_point started,
                        const std::optional<std::chrono::milliseconds>& time_limit, std::uint64_t expanded,
                        const std::optional<std::uint64_t>& node_limit, std::size_t estimated_bytes,
                        std::size_t memory_budget) {
    if (cancel.load(std::memory_order_relaxed)) {
        return "cancel";
    }
    if (time_limit && std::chrono::steady_clock::now() - started >= *time_limit) {
        return "time_limit";
    }
    if (node_limit && expanded >= *node_limit) {
        return "node_limit";
    }
    if (estimated_bytes > memory_budget) {
        return "memory_limit";
    }
    return "";
}

/*
{
  "責務": { "classify_new_entry": "新規に作った記録の終端と根視点の値を決め、展開候補かを返す" },
  "処理": [
    "Core の終端判定で終端なら、終端の報酬を値にして展開済みとする",
    "非終端なら L2 cache を引き、命中すれば評価値を使う。無ければ MaterialEvaluator で評価して cache へ記録する",
    "深さが max_depth 未満なら展開候補として true を返す"
  ],
  "引数": {
    "table": "局面の記録の表",
    "index": "新規の記録の添字",
    "root": "根局面の手番",
    "config": "探索の設定（max_depth は実効値）",
    "cache": "探索をまたいで使う cache",
    "cache_hits": "cache 命中回数の計数（更新する）"
  },
  "戻り値": { "expandable": "展開候補なら true" },
  "副作用": { "table": "記録の終端・値・展開済みを更新する", "cache": "未命中時に評価値を記録する" },
  "補足": ["この関数は表へ挿入しないため、受け取った記録の参照は関数の中で有効なまま使える"]
}
*/
bool classify_new_entry(TranspositionTable& table, std::uint32_t index, Color root, const UndergroundConfig& config,
                        SearchCache& cache, std::uint64_t& cache_hits) {
    const TranspositionTable::Entry& probe = table.entry(index);
    const TerminalPositionResult terminal = adjudicate_terminal_position(probe.position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        TranspositionTable::Entry& entry = table.entry(index);
        entry.terminal = true;
        entry.expanded = true;
        entry.value = terminal_reward(terminal, root);
        return false;
    }
    const Position& position = probe.position;
    std::optional<std::int32_t> cached = cache.find(probe.key, position);
    std::int32_t mover_cp = 0;
    if (cached) {
        cache_hits += 1;
        mover_cp = *cached;
    } else {
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        mover_cp = static_cast<std::int32_t>(evaluator.evaluate(position));
        cache.store(probe.key, position, mover_cp);
    }
    TranspositionTable::Entry& entry = table.entry(index);
    entry.value = root_view_value(mover_cp, position.side_to_move(), root, config.score_scale_cp);
    return entry.depth < config.max_depth;
}

/*
{
  "責務": { "expand_entry": "記録の局面の合法手を全て指し、子局面を TT へ登録または統合する" },
  "処理": [
    "親の局面と根手の集合を複製する（挿入で表が再配置されるため）",
    "親を展開済みにする",
    "各合法手の子局面の鍵を作り、新規なら分類して次の層へ積む",
    "既存の子局面なら重複として数え、根手の集合を統合する"
  ],
  "引数": {
    "table": "局面の記録の表",
    "index": "展開する記録の添字",
    "root": "根局面の手番",
    "config": "探索の設定（max_depth は実効値）",
    "cache": "探索をまたいで使う cache",
    "layers": "深さごとの展開候補の添字の列。新規の子を積む",
    "duplicates": "重複の回数（更新する）",
    "cache_hits": "cache 命中回数（更新する）"
  },
  "副作用": { "table": "子の記録を追加し、根手の集合を統合する", "layers": "展開候補の子を積む", "cache": "評価値を記録しうる" }
}
*/
void expand_entry(TranspositionTable& table, std::uint32_t index, Color root, const UndergroundConfig& config,
                  SearchCache& cache, std::vector<std::vector<std::uint32_t>>& layers, std::uint64_t& duplicates,
                  std::uint64_t& cache_hits) {
    const Position parent = table.entry(index).position;
    const std::vector<std::uint32_t> parent_roots = table.entry(index).roots;
    const std::uint32_t child_depth = table.entry(index).depth + 1;
    table.entry(index).expanded = true;
    for (const Move& move : generate_legal_moves(parent)) {
        const Position child = parent.after_move(move);
        const TranspositionTable::Insertion inserted = table.find_or_insert(position_key(child), child, child_depth);
        if (inserted.inserted) {
            if (classify_new_entry(table, inserted.index, root, config, cache, cache_hits)) {
                layers[child_depth].push_back(inserted.index);
            }
        } else {
            duplicates += 1;
        }
        for (std::uint32_t parent_root : parent_roots) {
            table.add_root(inserted.index, parent_root);
        }
    }
}

/*
{
  "責務": { "interleave_by_root": "層の展開候補を、先頭の根手ごとに round-robin で並べる（根手ごとの展開配分）" },
  "処理": [
    "各記録を先頭の根手の待ち行列へ入れる",
    "根手の順に 1 件ずつ取り出し、全て空になるまで繰り返す"
  ],
  "引数": {
    "table": "局面の記録の表",
    "layer": "同じ深さの記録の添字",
    "arm_count": "根手の数"
  },
  "戻り値": { "order": "展開する順の記録の添字" },
  "副作用": { "なし": "表は変更しない" }
}
*/
std::vector<std::uint32_t> interleave_by_root(const TranspositionTable& table, const std::vector<std::uint32_t>& layer,
                                              std::size_t arm_count) {
    std::vector<std::vector<std::uint32_t>> queues(arm_count);
    for (std::uint32_t index : layer) {
        queues[table.entry(index).roots.front()].push_back(index);
    }
    std::vector<std::uint32_t> order;
    order.reserve(layer.size());
    std::vector<std::size_t> cursor(arm_count, 0);
    bool pushed = true;
    while (pushed) {
        pushed = false;
        for (std::size_t arm = 0; arm < arm_count; ++arm) {
            if (cursor[arm] < queues[arm].size()) {
                order.push_back(queues[arm][cursor[arm]]);
                cursor[arm] += 1;
                pushed = true;
            }
        }
    }
    return order;
}

/*
{
  "責務": { "summarize": "表の全記録から、根手ごとの到達数・値の合計・証明済みの勝ちを数え直す" },
  "処理": [
    "根手ごとの集計を 0 に戻す",
    "各記録の根手の集合へ、記録の値を加える",
    "終端の勝ち（値 +1）が根手へ到達していれば証明済みの勝ちにする"
  ],
  "引数": {
    "table": "局面の記録の表",
    "arms": "根手ごとの内訳（更新する）"
  },
  "副作用": { "arms": "到達数・値の合計・証明済みの勝ちを更新する" }
}
*/
void summarize(const TranspositionTable& table, std::vector<UndergroundArmStats>& arms) {
    for (UndergroundArmStats& arm : arms) {
        arm.reached = 0;
        arm.value_sum = 0.0;
        arm.proven_win = false;
    }
    for (std::uint32_t index = 0; index < table.size(); ++index) {
        const TranspositionTable::Entry& entry = table.entry(index);
        for (std::uint32_t root : entry.roots) {
            UndergroundArmStats& arm = arms[root];
            arm.reached += 1;
            arm.value_sum += entry.value;
            if (entry.terminal && entry.value > 0.0) {
                arm.proven_win = true;
            }
        }
    }
}

/*
{
  "責務": { "arm_score": "根手の点数（証明済みの勝ちは固定の最大、それ以外は到達局面の値の平均）を返す" },
  "引数": { "arm": "根手の内訳" },
  "戻り値": { "score": "根手の点数" }
}
*/
double arm_score(const UndergroundArmStats& arm) {
    if (arm.proven_win) {
        return kProvenWinScore;
    }
    if (arm.reached == 0) {
        return 0.0;
    }
    return arm.value_sum / static_cast<double>(arm.reached);
}

/*
{
  "責務": { "best_arm": "根手の点数が最大の手の添字を返す" },
  "処理": ["点数が大きい手を選ぶ", "同点は完了層が深い方、次に添字が小さい方"],
  "引数": { "arms": "根手ごとの内訳" },
  "戻り値": { "index": "選ばれた根手の添字" }
}
*/
std::size_t best_arm(const std::vector<UndergroundArmStats>& arms) {
    std::size_t best = 0;
    for (std::size_t index = 1; index < arms.size(); ++index) {
        const double score = arm_score(arms[index]);
        const double best_score = arm_score(arms[best]);
        if (score > best_score || (score == best_score && arms[index].depth_complete > arms[best].depth_complete)) {
            best = index;
        }
    }
    return best;
}

/*
{
  "責務": { "frontier_bytes": "深さごとの展開候補の列が使う推定バイト数を返す" },
  "引数": { "layers": "深さごとの展開候補の添字の列" },
  "戻り値": { "bytes": "推定バイト数" }
}
*/
std::size_t frontier_bytes(const std::vector<std::vector<std::uint32_t>>& layers) {
    std::size_t bytes = 0;
    for (const std::vector<std::uint32_t>& layer : layers) {
        bytes += layer.capacity() * sizeof(std::uint32_t);
    }
    return bytes;
}

} // namespace

/*
{
  "責務": { "position_key": "局面の盤面・持ち駒・手番から 64bit の鍵を作る（手数は含めない）" },
  "処理": [
    "盤面の81マスの駒種と色を順に混ぜる",
    "先後の持ち駒の枚数を混ぜる",
    "手番を混ぜる"
  ],
  "引数": { "position": "鍵を作る局面" },
  "戻り値": { "key": "局面の 64bit 鍵" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
std::uint64_t position_key(const Position& position) {
    std::uint64_t hash = 0x6A09E667F3BCC909ULL;
    const Board& board = position.board();
    for (std::size_t index = 0; index < board.size(); ++index) {
        const std::uint64_t kind = static_cast<std::uint64_t>(board[index].type);
        const std::uint64_t color = board[index].color == Color::White ? 1ULL : 0ULL;
        const std::uint64_t code = (kind << 1) | color;
        hash = mix64(hash ^ (code + (static_cast<std::uint64_t>(index) << 8)));
    }
    for (std::uint8_t count : position.hands().black) {
        hash = mix64(hash ^ (static_cast<std::uint64_t>(count) + 0x100ULL));
    }
    for (std::uint8_t count : position.hands().white) {
        hash = mix64(hash ^ (static_cast<std::uint64_t>(count) + 0x200ULL));
    }
    hash = mix64(hash ^ (position.side_to_move() == Color::White ? 0x300ULL : 0x400ULL));
    return hash;
}

/*
{
  "責務": { "find_or_insert": "局面を鍵で引き、無ければ depth の記録を作る" },
  "処理": [
    "鍵の連結を順に辿り、盤面・持ち駒・手番が一致する記録があれば、その添字を返す",
    "連結が空でなく一致しなければ衝突として数える",
    "新しい記録を連結の先頭へ挿入する"
  ],
  "引数": {
    "key": "局面の鍵",
    "position": "照合と複製に使う局面",
    "depth": "新規挿入時の深さ（ply）"
  },
  "戻り値": { "insertion": "記録の添字と新規挿入かどうか" },
  "副作用": { "entries_": "新規の場合は記録を追加し、鍵の先頭を更新する" }
}
*/
TranspositionTable::Insertion TranspositionTable::find_or_insert(std::uint64_t key, const Position& position,
                                                                 std::uint32_t depth) {
    std::uint32_t previous = kNoIndex;
    const auto head = heads_.find(key);
    if (head != heads_.end()) {
        previous = head->second;
        for (std::uint32_t index = previous; index != kNoIndex; index = entries_[index].next) {
            if (detail::same_position(entries_[index].position, position)) {
                return Insertion{index, false};
            }
        }
        collisions_ += 1;
    }
    const auto index = static_cast<std::uint32_t>(entries_.size());
    Entry entry;
    entry.position = position;
    entry.key = key;
    entry.depth = depth;
    entry.next = previous;
    entries_.push_back(std::move(entry));
    heads_[key] = index;
    return Insertion{index, true};
}

/*
{
  "責務": { "add_root": "記録へ根手の添字を追加する（既にあれば何もしない）" },
  "引数": {
    "index": "記録の添字",
    "root": "到達した根手の添字"
  },
  "副作用": { "roots": "根手の添字を追加し、参照数を増やす" }
}
*/
void TranspositionTable::add_root(std::uint32_t index, std::uint32_t root) {
    std::vector<std::uint32_t>& roots = entries_[index].roots;
    if (std::find(roots.begin(), roots.end(), root) != roots.end()) {
        return;
    }
    roots.push_back(root);
    root_refs_ += 1;
}

/*
{
  "責務": { "entry": "添字の記録を可変参照で返す" },
  "引数": { "index": "記録の添字" },
  "戻り値": { "entry": "記録への参照。挿入で無効になるため、挿入の後は取り直す" }
}
*/
TranspositionTable::Entry& TranspositionTable::entry(std::uint32_t index) {
    return entries_[index];
}

/*
{
  "責務": { "entry": "添字の記録を読み取り専用で返す" },
  "引数": { "index": "記録の添字" },
  "戻り値": { "entry": "記録への読み取り専用の参照" }
}
*/
const TranspositionTable::Entry& TranspositionTable::entry(std::uint32_t index) const {
    return entries_[index];
}

/*
{
  "責務": { "size": "記録の総数を返す" },
  "戻り値": { "size": "記録の数" }
}
*/
std::size_t TranspositionTable::size() const noexcept {
    return entries_.size();
}

/*
{
  "責務": { "bytes": "記録・連結・根手の参照の推定バイト数を返す" },
  "戻り値": { "bytes": "推定バイト数（ヒープの正確な値ではない）" }
}
*/
std::size_t TranspositionTable::bytes() const noexcept {
    return entries_.size() * sizeof(Entry) + root_refs_ * sizeof(std::uint32_t) + heads_.size() * kHeadNodeBytes;
}

/*
{
  "責務": { "collisions": "同じ鍵で別局面だった回数を返す" },
  "戻り値": { "collisions": "衝突の回数" }
}
*/
std::uint64_t TranspositionTable::collisions() const noexcept {
    return collisions_;
}

/*
{
  "責務": { "SearchCache": "推定バイトの上限を受けて空の cache を作る" },
  "引数": { "budget_bytes": "推定バイトの上限" },
  "副作用": { "budget_bytes_": "上限を保持する" }
}
*/
SearchCache::SearchCache(std::size_t budget_bytes) : budget_bytes_(budget_bytes) {}

/*
{
  "責務": { "begin_generation": "新しい探索の世代へ進める（追い出しの新しさに使う）" },
  "副作用": { "generation_": "1 増やす" }
}
*/
void SearchCache::begin_generation() noexcept {
    generation_ += 1;
}

/*
{
  "責務": { "find": "局面の静的評価値（手番側視点の cp）を cache から引く" },
  "処理": [
    "鍵で記録を引く",
    "局面が一致しなければ衝突として数えて空を返す",
    "一致すれば命中回数と最終使用の世代を更新して評価値を返す"
  ],
  "引数": {
    "key": "局面の鍵",
    "position": "照合に使う局面"
  },
  "戻り値": { "mover_cp": "手番側視点の評価値（cp）。無ければ空" },
  "副作用": { "records_": "命中の記録を更新する" }
}
*/
std::optional<std::int32_t> SearchCache::find(std::uint64_t key, const Position& position) {
    const auto found = records_.find(key);
    if (found == records_.end()) {
        return std::nullopt;
    }
    if (!detail::same_position(found->second.position, position)) {
        collisions_ += 1;
        return std::nullopt;
    }
    found->second.hits += 1;
    found->second.last_used = generation_;
    return found->second.mover_cp;
}

/*
{
  "責務": { "store": "局面の静的評価値を記録し、上限を超えたら再利用スコアの低い記録から追い出す" },
  "処理": [
    "1 件の推定バイトが上限を超えるなら何もせず戻る",
    "同じ局面の記録があれば評価値と使用世代を更新する",
    "同じ鍵で別局面なら衝突として数え、記録を置き換える",
    "上限を超える間、再利用スコアが最小の記録を追い出す"
  ],
  "引数": {
    "key": "局面の鍵",
    "position": "複製して保持する局面",
    "mover_cp": "手番側視点の評価値（cp）"
  },
  "副作用": { "records_": "記録を追加・置換・追い出しする", "bytes_": "推定バイト数を更新する" }
}
*/
void SearchCache::store(std::uint64_t key, const Position& position, std::int32_t mover_cp) {
    if (cache_record_bytes() > budget_bytes_) {
        return;
    }
    const auto existing = records_.find(key);
    if (existing != records_.end()) {
        if (detail::same_position(existing->second.position, position)) {
            existing->second.mover_cp = mover_cp;
            existing->second.last_used = generation_;
            return;
        }
        collisions_ += 1;
        records_.erase(existing);
        bytes_ -= cache_record_bytes();
    }
    Record record;
    record.position = position;
    record.mover_cp = mover_cp;
    record.last_used = generation_;
    records_.emplace(key, std::move(record));
    bytes_ += cache_record_bytes();
    evict_to_budget();
}

/*
{
  "責務": { "bytes": "現在の推定バイト数を返す" },
  "戻り値": { "bytes": "推定バイト数" }
}
*/
std::size_t SearchCache::bytes() const noexcept {
    return bytes_;
}

/*
{
  "責務": { "size": "保持している記録数を返す" },
  "戻り値": { "size": "記録数" }
}
*/
std::size_t SearchCache::size() const noexcept {
    return records_.size();
}

/*
{
  "責務": { "collisions": "同じ鍵で別局面だった回数を返す" },
  "戻り値": { "collisions": "衝突の回数" }
}
*/
std::uint64_t SearchCache::collisions() const noexcept {
    return collisions_;
}

/*
{
  "責務": { "evict_to_budget": "上限を超える間、再利用スコアが最小の記録を追い出す" },
  "処理": [
    "再利用スコア = (命中数 + 1) / 経過世代 / 1 記録のバイト数 を計算する",
    "スコアが最小の記録を選ぶ。同点は鍵の小さい方",
    "選んだ記録を削除し、推定バイト数を減らす"
  ],
  "副作用": { "records_": "記録を削除する", "bytes_": "推定バイト数を減らす" }
}
*/
void SearchCache::evict_to_budget() {
    while (bytes_ > budget_bytes_ && !records_.empty()) {
        auto victim = records_.end();
        double victim_score = 0.0;
        for (auto it = records_.begin(); it != records_.end(); ++it) {
            const double age = static_cast<double>(generation_ - it->second.last_used + 1);
            const double score =
                (static_cast<double>(it->second.hits) + 1.0) / age / static_cast<double>(cache_record_bytes());
            if (victim == records_.end() || score < victim_score ||
                (score == victim_score && it->first < victim->first)) {
                victim = it;
                victim_score = score;
            }
        }
        records_.erase(victim);
        bytes_ -= cache_record_bytes();
    }
}

namespace {

constexpr const char* kSnapshotHeader = "kadoka-underground-cache-v1";

/*
{
  "責務": { "parse_hex_key": "16 桁の 16 進の鍵を読む" },
  "引数": { "text": "読む文字列" },
  "戻り値": { "key": "読んだ鍵。形式が不正なら std::invalid_argument" },
  "エラー": { "std::invalid_argument": "16 桁でない、または 16 進でない場合" },
  "副作用": { "なし": "純粋関数" }
}
*/
std::uint64_t parse_hex_key(const std::string& text) {
    if (text.size() != 16) {
        throw std::invalid_argument("snapshot: 鍵の桁数が不正");
    }
    std::size_t consumed = 0;
    std::uint64_t key = 0;
    try {
        key = std::stoull(text, &consumed, 16);
    } catch (const std::logic_error&) {
        throw std::invalid_argument("snapshot: 鍵が 16 進でない");
    }
    if (consumed != text.size()) {
        throw std::invalid_argument("snapshot: 鍵が 16 進でない");
    }
    return key;
}

} // namespace

/*
{
  "責務": { "serialize": "cache を文字列の snapshot へ変換する（L2 の永続化の形式）" },
  "処理": [
    "1 行目に形式名、2 行目に kRulesetVersion を書く",
    "記録を鍵の昇順に並べ、1 行に 鍵(16進) 評価値 命中数 最終世代 SFEN を書く",
    "同じ cache なら同じ文字列になる"
  ],
  "戻り値": { "text": "snapshot の文字列" },
  "副作用": { "なし": "cache は変更しない" }
}
*/
std::string SearchCache::serialize() const {
    std::vector<std::uint64_t> keys;
    keys.reserve(records_.size());
    for (const auto& item : records_) {
        keys.push_back(item.first);
    }
    std::sort(keys.begin(), keys.end());

    std::ostringstream out;
    out << kSnapshotHeader << '\n' << "ruleset=" << kRulesetVersion << '\n';
    for (const std::uint64_t key : keys) {
        const Record& record = records_.at(key);
        out << std::hex << std::setw(16) << std::setfill('0') << key << std::dec << std::setfill(' ') << ' '
            << record.mover_cp << ' ' << record.hits << ' ' << record.last_used << ' ' << record.position.to_sfen()
            << '\n';
    }
    return out.str();
}

/*
{
  "責務": { "deserialize": "snapshot の文字列から cache を復元する。版が違う snapshot は拒否する" },
  "処理": [
    "形式名と kRulesetVersion が一致しなければ拒否する",
    "各行の鍵が局面の鍵と一致しなければ破損として拒否する",
    "同じ鍵が 2 回現れたら拒否する",
    "最終世代は記録の最大値に合わせ、上限を超える場合は追い出す"
  ],
  "引数": {
    "text": "serialize が作った文字列",
    "budget_bytes": "復元後の推定バイト上限"
  },
  "戻り値": { "cache": "復元した cache" },
  "エラー": {
    "std::invalid_argument": "形式名・版・行の書式・鍵・SFEN のいずれかが不正"
  },
  "副作用": { "なし": "引数の文字列は変更しない" }
}
*/
SearchCache SearchCache::deserialize(std::string_view text, std::size_t budget_bytes) {
    std::istringstream in{std::string(text)};
    std::string line;
    if (!std::getline(in, line) || line != kSnapshotHeader) {
        throw std::invalid_argument("snapshot: 形式名が不正");
    }
    if (!std::getline(in, line) || line != "ruleset=" + std::to_string(kRulesetVersion)) {
        throw std::invalid_argument("snapshot: ruleset の版が一致しない");
    }

    SearchCache cache(budget_bytes);
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        std::istringstream row(line);
        std::string hex;
        std::int32_t mover_cp = 0;
        std::uint64_t hits = 0;
        std::uint64_t last_used = 0;
        if (!(row >> hex >> mover_cp >> hits >> last_used)) {
            throw std::invalid_argument("snapshot: 行の書式が不正");
        }
        std::string sfen;
        std::getline(row >> std::ws, sfen);
        const std::uint64_t key = parse_hex_key(hex);
        const Position position = Position::from_sfen(sfen);
        if (position_key(position) != key) {
            throw std::invalid_argument("snapshot: 鍵が局面と一致しない");
        }
        if (cache.records_.count(key) != 0) {
            throw std::invalid_argument("snapshot: 同じ鍵が重複している");
        }
        if (cache_record_bytes() > budget_bytes) {
            continue;
        }
        Record record;
        record.position = position;
        record.mover_cp = mover_cp;
        record.hits = hits;
        record.last_used = last_used;
        cache.generation_ = std::max(cache.generation_, last_used);
        cache.records_.emplace(key, std::move(record));
        cache.bytes_ += cache_record_bytes();
    }
    cache.evict_to_budget();
    return cache;
}

/*
{
  "責務": { "save_snapshot": "cache の snapshot を一時ファイルへ書き、名前の変更で置き換える（途中で壊れた file を残さない）" },
  "処理": [
    "path と同じ場所の path.tmp へ SearchCache::serialize の結果を書く",
    "書込みに成功したら path.tmp を path へ名前変更する"
  ],
  "引数": {
    "cache": "保存する cache",
    "path": "保存先のファイル"
  },
  "エラー": { "std::runtime_error": "書込みまたは名前の変更に失敗した場合" },
  "副作用": { "path": "snapshot を書き換える" }
}
*/
void save_snapshot(const SearchCache& cache, const std::filesystem::path& path) {
    std::filesystem::path temp = path;
    temp += ".tmp";
    const std::string text = cache.serialize();
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("snapshot: 一時ファイルを開けない");
        }
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) {
            throw std::runtime_error("snapshot: 書込みに失敗");
        }
    }
    std::error_code ec;
    std::filesystem::rename(temp, path, ec);
    if (ec) {
        throw std::runtime_error("snapshot: 名前の変更に失敗");
    }
}

/*
{
  "責務": { "load_snapshot": "保存された snapshot から cache を読み込む" },
  "引数": {
    "path": "読み込むファイル",
    "budget_bytes": "復元後の推定バイト上限"
  },
  "戻り値": { "cache": "復元した cache" },
  "エラー": {
    "std::runtime_error": "ファイルを開けない場合",
    "std::invalid_argument": "snapshot の版・形式が不正な場合"
  },
  "副作用": { "なし": "ファイルは読むだけ" }
}
*/
SearchCache load_snapshot(const std::filesystem::path& path, std::size_t budget_bytes) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("snapshot: ファイルを開けない");
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return SearchCache::deserialize(buffer.str(), budget_bytes);
}

/*
{
  "責務": { "run_underground_search": "根の合法手の下を層ごとに幅優先で展開し、完了した層の根視点の評価から最善手を選ぶ探索本体" },
  "処理": [
    "履歴の検証と設定の検証を行う。根が終端、または合法手が無ければ指さずに理由を返す",
    "根の子局面を TT へ登録し、静的評価値（cache 優先）を付ける",
    "層 d の局面を、根手ごとに round-robin で並べて 1 局面ずつ展開する",
    "展開の前に中断・時間・node 上限・メモリ上限を確かめ、超えたら最後に完了した層の結果を返す",
    "層が全て展開できたら、各根手の完了層を更新し、その時点の結果を保存する",
    "根視点の値の平均（証明済みの勝ちは最大）が最大の根手を選ぶ。同点は完了層が深い方、次に添字が小さい方"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は展開数の上限、depth_limit は深さの上限",
    "config": "深さ・メモリ・評価換算の設定",
    "cache": "探索をまたいで使う L2 cache（命中は静的評価の省略のみで、結果は変えない）",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、停止理由と計測値" },
  "副作用": { "cache": "静的評価値を記録し、世代を 1 進める。局面・履歴は変更しない" },
  "エラー": {
    "std::invalid_argument": "履歴が空、末尾が局面と不一致、max_depth・depth_limit が 0、または score_scale_cp が 1 未満"
  },
  "補足": [
    "決定性: node_limit のみで止めた場合は同じ入力と同じ cache 状態で同じ結果になる。time_limit は実時間に依存する",
    "千日手は BFS の経路上では判定しない（#416 の history-dependent rule は未実装）",
    "証明済みの勝ちの点数は 2.0 として扱う（固定重み）"
  ]
}
*/
UndergroundOutcome run_underground_search(const Position& position, std::span<const Position> history,
                                          const SearchLimits& limits, const UndergroundConfig& config,
                                          SearchCache& cache, const std::atomic<bool>& cancel) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    if (config.max_depth == 0 || (limits.depth_limit && *limits.depth_limit == 0)) {
        throw std::invalid_argument("underground search max_depth must be at least 1");
    }
    if (config.score_scale_cp < 1) {
        throw std::invalid_argument("underground search score_scale_cp must be at least 1");
    }
    UndergroundConfig effective = config;
    if (limits.depth_limit) {
        effective.max_depth = std::min(effective.max_depth, *limits.depth_limit);
    }

    cache.begin_generation();
    UndergroundOutcome outcome;
    const auto started = std::chrono::steady_clock::now();

    if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = "pure_underground_search stop=terminal";
        return outcome;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = "pure_underground_search stop=no_legal_moves";
        return outcome;
    }

    const Color root = position.side_to_move();
    const std::size_t arm_count = moves.size();
    TranspositionTable table;
    std::vector<std::vector<std::uint32_t>> layers(effective.max_depth + 1);
    outcome.arms.resize(arm_count);
    for (std::size_t index = 0; index < arm_count; ++index) {
        outcome.arms[index].move = moves[index];
        const Position child = position.after_move(moves[index]);
        const TranspositionTable::Insertion inserted = table.find_or_insert(position_key(child), child, 1);
        table.add_root(inserted.index, static_cast<std::uint32_t>(index));
        if (inserted.inserted) {
            if (classify_new_entry(table, inserted.index, root, effective, cache, outcome.cache_hits)) {
                layers[1].push_back(inserted.index);
            }
        } else {
            outcome.duplicates += 1;
        }
    }

    summarize(table, outcome.arms);
    std::vector<UndergroundArmStats> snapshot_arms = outcome.arms;
    std::size_t snapshot_best = best_arm(snapshot_arms);
    std::uint32_t snapshot_depth = 0;
    std::string stop = "max_depth";

    for (std::uint32_t depth = 1; depth < effective.max_depth; ++depth) {
        const std::vector<std::uint32_t> order = interleave_by_root(table, layers[depth], arm_count);
        bool cut = false;
        for (std::uint32_t index : order) {
            const std::string reason =
                stop_reason(cancel, started, limits.time_limit, outcome.expanded, limits.node_limit,
                            table.bytes() + frontier_bytes(layers), config.memory_budget_bytes);
            if (!reason.empty()) {
                stop = reason;
                cut = true;
                break;
            }
            expand_entry(table, index, root, effective, cache, layers, outcome.duplicates, outcome.cache_hits);
            outcome.expanded += 1;
        }
        if (cut) {
            break;
        }
        for (UndergroundArmStats& arm : outcome.arms) {
            arm.depth_complete = depth;
        }
        summarize(table, outcome.arms);
        snapshot_arms = outcome.arms;
        snapshot_best = best_arm(snapshot_arms);
        snapshot_depth = depth;
    }

    outcome.arms = snapshot_arms;
    outcome.completed_depth = snapshot_depth;
    const UndergroundArmStats& best = outcome.arms[snapshot_best];
    outcome.result.best_move = best.move;
    outcome.result.score_cp =
        static_cast<std::int32_t>(std::lround(arm_score(best) * static_cast<double>(config.score_scale_cp)));
    outcome.result.nodes = outcome.expanded;
    outcome.result.depth = snapshot_depth;
    outcome.hash_collisions = table.collisions();
    outcome.estimated_bytes = table.bytes() + frontier_bytes(layers);
    outcome.stop = stop;
    outcome.result.info =
        "pure_underground_search stop=" + stop + " depth=" + std::to_string(snapshot_depth) +
        " expanded=" + std::to_string(outcome.expanded) + " duplicates=" + std::to_string(outcome.duplicates) +
        " cache_hits=" + std::to_string(outcome.cache_hits) + " collisions=" + std::to_string(outcome.hash_collisions) +
        " bytes=" + std::to_string(outcome.estimated_bytes) + " arms=" + std::to_string(arm_count);
    return outcome;
}

/*
{
  "責務": { "UndergroundSearchEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "深さ・メモリ・cache・評価換算の設定" },
  "副作用": { "cache_": "cache_budget_bytes の上限で空の cache を作る" },
  "エラー": {
    "std::invalid_argument": "max_depth が 0、または score_scale_cp が 1 未満"
  }
}
*/
UndergroundSearchEngine::UndergroundSearchEngine(UndergroundConfig config)
    : config_(config), cache_(config.cache_budget_bytes) {
    if (config_.max_depth == 0) {
        throw std::invalid_argument("underground search max_depth must be at least 1");
    }
    if (config_.score_scale_cp < 1) {
        throw std::invalid_argument("underground search score_scale_cp must be at least 1");
    }
}

/*
{
  "責務": { "name": "Engine の個体名を返す" },
  "戻り値": { "name": "pure_underground_search" }
}
*/
std::string UndergroundSearchEngine::name() const {
    return "pure_underground_search";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult UndergroundSearchEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool UndergroundSearchEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、探索本体へ渡す" },
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult UndergroundSearchEngine::search(const SearchRequest& request) {
    return run_underground_search(request.position, request.history.positions, request.limits, config_, cache_, cancel_)
        .result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void UndergroundSearchEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void UndergroundSearchEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool UndergroundSearchEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "cache": "探索をまたいで保持している L2 cache を読み取り専用で返す" },
  "戻り値": { "cache": "L2 cache への読み取り専用の参照" }
}
*/
const SearchCache& UndergroundSearchEngine::cache() const noexcept {
    return cache_;
}

} // namespace kadoka::shogi::underground_search
