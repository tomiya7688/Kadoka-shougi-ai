#include "kadoka/akizawa/escape_graph.hpp"

#include <algorithm>
#include <limits>

namespace kadoka::akizawa {

namespace {

// {
//   責務: [kUnreachable: 重み付き探索で未到達の費用を表す番兵],
//   補足: [int の最大値。加算前に未到達かを確かめるので溢れない]
// }
constexpr int kUnreachable = std::numeric_limits<int>::max();

// {
//   責務: [valid_start: 玉の升の番号が graph の範囲内かを調べる],
//   引数: [graph: 逃走の graph],
//   処理: [1: start が kinds の範囲内か調べる],
//   戻り値: [範囲内なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool valid_start(const EscapeGraph& graph) noexcept {
    return graph.start < graph.kinds.size();
}

// {
//   責務: [safe_distances: 開始升から Safe 升だけを通る幅優先探索で、k手以内の各升の距離を求める],
//   処理: [1: 距離を -1（未到達）で初期化する] [2: 開始升から、距離が k 未満の升の Safe な隣へ広げる],
//   引数: [graph: 逃走の graph] [k: 手数の上限],
//   戻り値: [升ごとの距離。未到達は -1。開始升は 0],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<int> safe_distances(const EscapeGraph& graph, int k) noexcept {
    const std::size_t n = graph.kinds.size();
    std::vector<int> dist(n, -1);
    if (!valid_start(graph) || k <= 0) {
        return dist;
    }
    std::vector<std::size_t> queue{graph.start};
    dist[graph.start] = 0;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const std::size_t u = queue[head];
        if (dist[u] >= k || u >= graph.adjacency.size()) {
            continue;
        }
        for (const std::size_t v : graph.adjacency[u]) {
            if (v >= n || dist[v] != -1 || graph.kinds[v] != EscapeNodeKind::Safe) {
                continue;
            }
            dist[v] = dist[u] + 1;
            queue.push_back(v);
        }
    }
    return dist;
}

} // namespace

// {
//   責務: [k_step_escape_volume: 玉から k 手以内に、安全な升だけを通って届く升の数を数える（k-step escape volume）],
//   処理: [1: 開始升から Safe 升だけを通る幅優先探索を k 手まで行う] [2: 開始升を除き、到達した Safe 升の数を数える],
//   引数: [graph: 逃走の graph] [k: 手数の上限（0以下なら 0 を返す）],
//   戻り値: [到達できる Safe 升の数。graph が空・開始升が範囲外なら 0],
//   副作用: [なし],
//   エラー: [なし]
// }
int k_step_escape_volume(const EscapeGraph& graph, int k) noexcept {
    const std::vector<int> dist = safe_distances(graph, k);
    return static_cast<int>(std::count_if(dist.begin(), dist.end(), [](int d) { return d >= 1; }));
}

// {
//   責務: [bottleneck_width: 安全な逃走の層のうち最も狭い層の升の数を返す（bottleneck width の仮の定義 #340）],
//   処理: [1: Safe 升だけを通る幅優先探索で各升の距離を求める] [2: 距離 1 から k までの各層の Safe 升の数を数える] [3: 最小の層の数を返す。途中に空の層があれば 0],
//   引数: [graph: 逃走の graph] [k: 手数の上限],
//   戻り値: [最も狭い層の Safe 升の数。k が 1 未満なら 0],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [仮の定義 #340。逃走の出口が一層でも途切れたら 0 になり、dead-end の判定に使える]
// }
int bottleneck_width(const EscapeGraph& graph, int k) noexcept {
    if (k < 1) {
        return 0;
    }
    const std::vector<int> dist = safe_distances(graph, k);
    std::vector<int> layer(static_cast<std::size_t>(k) + 1, 0);
    for (const int d : dist) {
        if (d >= 1) {
            ++layer[static_cast<std::size_t>(d)];
        }
    }
    int width = kUnreachable;
    for (int d = 1; d <= k; ++d) {
        width = std::min(width, layer[static_cast<std::size_t>(d)]);
    }
    return width;
}

// {
//   責務: [is_dead_end: k手以内に安全な逃走升が1つも無いかを判定する（dead-end の決定的な版）],
//   処理: [1: k_step_escape_volume を求める] [2: 0 なら dead-end とする],
//   引数: [graph: 逃走の graph] [k: 手数の上限],
//   戻り値: [k手以内に安全な逃走升が無ければ true],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [確率の版（dead-end probability）は学習や対局の結果が必要なため未実装。#340 の未達項目]
// }
bool is_dead_end(const EscapeGraph& graph, int k) noexcept {
    return k_step_escape_volume(graph, k) == 0;
}

// {
//   責務: [escape_preparation_cost: k手以内に安全な升へ届くまでに開ける必要がある Blocked 升の最小数を返す],
//   処理: [1: 費用 0 で開始し、手数ごとに「最大 d 手で到達できる最小費用」を広げる] [2: Blocked 升へ入る移動は費用 1、Closed 升は通らない] [3: k手以内の Safe 升の最小費用を返す],
//   引数: [graph: 逃走の graph] [k: 手数の上限],
//   戻り値: [最小の準備数。届かない時は std::nullopt],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [準備手1回で1升開けると仮定する。1手で複数升開ける場合は未対応 #340]
// }
std::optional<int> escape_preparation_cost(const EscapeGraph& graph, int k) noexcept {
    if (!valid_start(graph) || k <= 0) {
        return std::nullopt;
    }
    const std::size_t n = graph.kinds.size();
    std::vector<int> cost(n, kUnreachable);
    cost[graph.start] = 0;
    for (int step = 0; step < k; ++step) {
        std::vector<int> next = cost;
        for (std::size_t u = 0; u < n && u < graph.adjacency.size(); ++u) {
            if (cost[u] == kUnreachable) {
                continue;
            }
            for (const std::size_t v : graph.adjacency[u]) {
                if (v >= n || graph.kinds[v] == EscapeNodeKind::Closed) {
                    continue;
                }
                const int step_cost = graph.kinds[v] == EscapeNodeKind::Blocked ? 1 : 0;
                next[v] = std::min(next[v], cost[u] + step_cost);
            }
        }
        cost.swap(next);
    }
    int best = kUnreachable;
    for (std::size_t v = 0; v < n; ++v) {
        if (v != graph.start && graph.kinds[v] == EscapeNodeKind::Safe) {
            best = std::min(best, cost[v]);
        }
    }
    if (best == kUnreachable) {
        return std::nullopt;
    }
    return best;
}

} // namespace kadoka::akizawa
