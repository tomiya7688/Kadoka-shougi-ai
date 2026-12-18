#pragma once

#include <cstddef>
#include <cstdint>

namespace kadoka::episodic::shogi {

// {
//   責務: [AbConfig: 同一計算量の A/B 検査の条件を保持する],
//   フィールド: [
//     train_games: 記憶を作るための、基本 AI 同士の自己対局の局数,
//     test_games: 評価の局数（色を入れ替えて対戦する）,
//     opening_plies: ランダムに指す序盤の手数（局ごとに seed から決まる）,
//     max_plies: 手数上限（超えたら引き分け）,
//     node_limit: 1手あたりの探索ノード上限（両者で同じ値）,
//     max_depth: 探索の深さ（両者で同じ値）,
//     seed: 乱数の基点,
//     keep_threshold: 記憶へ保存する重要度の下限（初期値は提案、#498 で実測して定める）,
//     top_k: 1手あたりに検索する経験の件数,
//     nprobe: 近似索引で探す分割数,
//     ann_lists: 近似索引の分割数（経験数以下に丸める）,
//     merge_cosine: 冗長な経験を統合するコサイン類似度の下限
//   ]
// }
struct AbConfig {
    std::size_t train_games = 20;
    std::size_t test_games = 20;
    std::size_t opening_plies = 6;
    std::size_t max_plies = 100;
    std::int64_t node_limit = 1000;
    int max_depth = 3;
    std::uint64_t seed = 314;
    double keep_threshold = 0.3;
    std::size_t top_k = 8;
    std::size_t nprobe = 4;
    std::size_t ann_lists = 16;
    double merge_cosine = 0.995;
};

// {
//   責務: [AbReport: A/B 検査の結果を保持する],
//   フィールド: [
//     memory_entries: 統合後の経験数, merged: 統合で消した経験数,
//     games: 評価局数, memory_wins / base_wins / draws: 記憶あり側から見た勝ち・負け・引き分け,
//     memory_score: 記憶あり側の得点率（勝ち 1、引き分け 0.5）, score_low / score_high: 95% Wilson 区間,
//     memory_moves / base_moves: 手数の合計, memory_nodes / base_nodes: 探索ノードの合計,
//     memory_decisions: 記憶を使った手の数, games_with_memory: 記憶を使った局の数,
//     losses_with_memory: 記憶を使った局のうち記憶あり側が負けた数
//   ]
// }
struct AbReport {
    std::size_t memory_entries = 0;
    std::size_t merged = 0;
    std::size_t games = 0;
    std::size_t memory_wins = 0;
    std::size_t base_wins = 0;
    std::size_t draws = 0;
    double memory_score = 0.0;
    double score_low = 0.0;
    double score_high = 0.0;
    std::uint64_t memory_moves = 0;
    std::uint64_t base_moves = 0;
    std::uint64_t memory_nodes = 0;
    std::uint64_t base_nodes = 0;
    std::uint64_t memory_decisions = 0;
    std::size_t games_with_memory = 0;
    std::size_t losses_with_memory = 0;
};

// {
//   責務: [run_shogi_ab: 基本 AI の自己対局から記憶を作り、同一計算量で記憶あり・なしを対局させる],
//   処理: [
//     1: 基本 AI 同士の自己対局を train_games 局指し、Memory Writer で記憶へ書く,
//     2: 記憶を統合し、近似索引を作る,
//     3: 評価局ごとに色を入れ替え、記憶あり（根の延長）と基本の探索を同じ node_limit で対局させる,
//     4: 勝敗・ノード・記憶の使用を集計し、Wilson 区間を求める
//   ],
//   引数: [config: 条件],
//   戻り値: [結果],
//   副作用: [なし（記憶はこの検査の中だけに作る）],
//   エラー: [設定が不正なら std::invalid_argument]
// }
AbReport run_shogi_ab(const AbConfig& config);

} // namespace kadoka::episodic::shogi
