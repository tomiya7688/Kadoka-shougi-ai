#pragma once

// {
//   責務: [ユキムラの実戦探索（差分更新の評価を使う反復深化の PVS、置換表、静止探索、aspiration、取消と締切）を提供する（Issue #305）],
//   依存: [yukimura.hpp（重み・差分更新・整数推論）] [kadoka_shogi_core（合法手・王手・千日手）]
// }

#include "kadoka/yukimura/yukimura.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::yukimura {

// {
//   責務: [SearchConfig: 1回の探索の上限・停止条件・探索要素を保持する],
//   フィールド: [max_depth: 反復深化の最大の深さ（1以上）] [node_limit: ノード数の上限（1以上）]
//   [soft_time_ms: これを過ぎたら次の深さを始めない（空なら制限なし）] [hard_time_ms: 締切。過ぎたら探索中でも打ち切る（空なら制限なし）]
//   [cancel: 取消の旗（nullptr 可。true になったら打ち切る。呼び出し側が寿命を保つ）]
//   [features: 個別に切り替える探索要素] [history: 現局面より前の対局の局面（古い順。千日手の判定に使う）]
// }
struct SearchConfig {
    int max_depth = 4;
    std::int64_t node_limit = 1000000;
    std::optional<std::int64_t> soft_time_ms{};
    std::optional<std::int64_t> hard_time_ms{};
    const std::atomic<bool>* cancel = nullptr;
    SearchFeatures features{};
    std::vector<shogi::Position> history{};
};

// {
//   責務: [search_move: 重みと設定で探索し、完了した最大の深さの結果を返す（いつ打ち切っても合法手を返す）],
//   処理: [1: 設定を検査する] [2: 根の隠れ層を全再計算し、子は差分更新する] [3: 深さ1から順に PVS で探索する]
//   [4: 取消・締切・ノード上限で打ち切った深さの結果は捨てる] [5: 深さ1も完了しなければ順序付けの先頭の合法手を返す],
//   引数: [network: 重み] [position: 局面（変更しない）] [config: 探索の設定],
//   戻り値: [result: 選択結果。合法手が無ければ best_move は空。profile は空],
//   副作用: [なし],
//   エラー: [max_depth・node_limit・指定した時間が 0 以下なら std::invalid_argument]
// }
[[nodiscard]] ChoiceResult search_move(const Network& network, const shogi::Position& position,
                                       const SearchConfig& config);

// {
//   責務: [position_key: 手数を含まない局面の64bit鍵（盤上・持駒・手番）を返す],
//   引数: [position: 局面（変更しない）],
//   戻り値: [key: 同じ盤上・持駒・手番なら同じ値],
//   副作用: [なし]
// }
[[nodiscard]] std::uint64_t position_key(const shogi::Position& position);

} // namespace kadoka::yukimura
