#pragma once

// {
//   責務: [玉の逃走可能性を graph として表し、k手以内の逃走升の数・最も狭い層の幅・逃走準備の最小コストを計算する純粋関数を提供する],
//   依存: [なし（盤面や探索に依存しない。graph は呼び出し側が作って与える）]
// }

#include <cstddef>
#include <optional>
#include <vector>

namespace kadoka::akizawa {

// {
//   責務: [EscapeNodeKind: graph の1つの升が逃走の観点でどの種類かを表す],
//   補足: [Safe は玉が今いける安全な升。Blocked は1手の準備で開けられる一時的に塞がった升。Closed は開けられず通れない升]
// }
enum class EscapeNodeKind : unsigned char {
    Safe,
    Blocked,
    Closed,
};

// {
//   責務: [EscapeGraph: 玉の逃走の graph（升の種類と隣接関係）を保持する],
//   フィールド: [kinds: 各升の種類（添字は升の番号）] [adjacency: 各升から合法に移れる升の番号の一覧] [start: 玉のいる升の番号],
//   副作用: [なし],
//   補足: [盤面からの変換は box_analysis の build_escape_graph が行う。辺の向きは from から to への移動を表す。範囲外の番号は無視する]
// }
struct EscapeGraph {
    std::vector<EscapeNodeKind> kinds;
    std::vector<std::vector<std::size_t>> adjacency;
    std::size_t start{0};
};

// {
//   責務: [kEscapeHorizonDefault: 逃走の数え方で使う既定の手数の上限（仮の値 #340）],
//   補足: [仮の値 #340。箱入り娘の逃走は2手以内を見る案を既定にする。根拠と退けた案は doc/ai/AKIZAWA_AINA_V1.md に書く]
// }
inline constexpr int kEscapeHorizonDefault = 2; // 仮の値 #340

// {
//   責務: [k_step_escape_volume: 玉から k 手以内に、安全な升だけを通って届く升の数を数える（k-step escape volume）],
//   処理: [1: 開始升から Safe 升だけを通る幅優先探索を k 手まで行う] [2: 開始升を除き、到達した Safe 升の数を数える],
//   引数: [graph: 逃走の graph] [k: 手数の上限（0以下なら 0 を返す）],
//   戻り値: [到達できる Safe 升の数。graph が空・開始升が範囲外なら 0],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] int k_step_escape_volume(const EscapeGraph& graph, int k) noexcept;

// {
//   責務: [bottleneck_width: 安全な逃走の層のうち最も狭い層の升の数を返す（bottleneck width の仮の定義 #340）],
//   処理: [1: Safe 升だけを通る幅優先探索で各升の距離を求める] [2: 距離 1 から k までの各層の Safe 升の数を数える] [3: 最小の層の数を返す。途中に空の層があれば 0],
//   引数: [graph: 逃走の graph] [k: 手数の上限],
//   戻り値: [最も狭い層の Safe 升の数。k が 1 未満なら 0],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [仮の定義 #340。逃走の出口が一層でも途切れたら 0 になり、dead-end の判定に使える]
// }
[[nodiscard]] int bottleneck_width(const EscapeGraph& graph, int k) noexcept;

// {
//   責務: [is_dead_end: k手以内に安全な逃走升が1つも無いかを判定する（dead-end の決定的な版）],
//   処理: [1: k_step_escape_volume を求める] [2: 0 なら dead-end とする],
//   引数: [graph: 逃走の graph] [k: 手数の上限],
//   戻り値: [k手以内に安全な逃走升が無ければ true],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [確率の版（dead-end probability）は学習や対局の結果が必要なため未実装。#340 の未達項目]
// }
[[nodiscard]] bool is_dead_end(const EscapeGraph& graph, int k) noexcept;

// {
//   責務: [escape_preparation_cost: k手以内に安全な升へ届くまでに開ける必要がある Blocked 升の最小数を返す],
//   処理: [1: Safe 升の移動は費用 0、Blocked 升の移動は費用 1、Closed 升は通らない重み付き幅優先探索を行う] [2: k手以内に届く Safe 升の最小費用を返す],
//   引数: [graph: 逃走の graph] [k: 手数の上限],
//   戻り値: [最小の準備数。届かない時は std::nullopt],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [準備手1回で1升開けると仮定する。1手で複数升開ける場合は未対応 #340]
// }
[[nodiscard]] std::optional<int> escape_preparation_cost(const EscapeGraph& graph, int k) noexcept;

} // namespace kadoka::akizawa
