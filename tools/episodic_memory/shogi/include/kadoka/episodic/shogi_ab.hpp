#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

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
//     keep_threshold: 記憶へ保存する重要度の下限（提案の初期値。#314 の残件）,
//     top_k: 1手あたりに検索する経験の件数,
//     nprobe: 近似索引で探す分割数,
//     ann_lists: 近似索引の分割数（経験数以下に丸める）,
//     merge_cosine: 冗長な経験を統合するコサイン類似度の下限,
//     min_similarity: 検証の類似度の閾値（キャリブレーションで決める）,
//     extension_plies: 採用された手に与える根の延長（手数）,
//     deadline_ms: 1手あたりの検索に許す締切（ミリ秒。キャリブレーションで決める）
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
    double min_similarity = 0.80; // 仮の値（設計本文の提案値。キャリブレーションで被覆の条件を満たさず、#498 で再測定）
    int extension_plies = 1; // 仮の値（A/B の腕の値。キャリブレーションの推奨は 0 で、#498 で再測定）
    double deadline_ms = 9.14; // 実測（キャリブレーション p99 4.57 ms の2倍。#314）
};

// {
//   責務: [AbReport: A/B 検査の結果と、記憶の使用・有害監視の集計を保持する],
//   フィールド: [
//     memory_entries: 統合後の経験数, merged: 統合で消した経験数,
//     games: 評価局数, memory_wins / base_wins / draws: 記憶あり側から見た勝ち・負け・引き分け,
//     memory_score: 記憶あり側の得点率（勝ち 1、引き分け 0.5）, score_low / score_high: 95% Wilson 区間,
//     memory_moves / base_moves: 手数の合計, memory_nodes / base_nodes: 探索ノードの合計,
//     memory_decisions: 記憶を使った手の数, hit_decisions: 検索で候補が1件以上あった手の数,
//     accepted_decisions: 検証を通った経験が1件以上あった手の数, games_with_memory: 記憶を使った局の数,
//     losses_with_memory: 記憶を使った局のうち記憶あり側が負けた数,
//     recorded_outcomes: エントリごとに有益・有害を記録した回数, harmful_rate: 全体の有害率,
//     flagged_entries: 有害率が 0.5 を超えたエントリ数（判定 3 回以上）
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
    std::uint64_t hit_decisions = 0;
    std::uint64_t accepted_decisions = 0;
    std::size_t games_with_memory = 0;
    std::size_t losses_with_memory = 0;
    std::uint64_t recorded_outcomes = 0;
    double harmful_rate = 0.0;
    std::size_t flagged_entries = 0;
};

// {
//   責務: [CalibrationConfig: キャリブレーションの条件（記憶の作り方は AbConfig と同じ）を保持する],
//   フィールド: [
//     base: 記憶の作成と探索の条件,
//     calibration_games: 検証用の自己対局の局数（評価局とは別の乱数）,
//     max_positions: 測る局面の上限（対局の手順から等間隔に取る）,
//     thresholds: 検証の類似度閾値の候補,
//     min_coverage: 閾値を選ぶ時に必要な、経験が1件以上採用された局面の割合
//   ]
// }
struct CalibrationConfig {
    AbConfig base{};
    std::size_t calibration_games = 10;
    std::size_t max_positions = 200;
    std::vector<double> thresholds{0.80, 0.85, 0.90, 0.95, 0.98};
    double min_coverage = 0.10;
};

// {
//   責務: [ThresholdPoint: 類似度閾値1つの、採用された経験の精度と被覆を保持する],
//   フィールド: [threshold: 閾値, accepted_total: 採用された経験の総数, agree_total: そのうち基本AIの選んだ手と一致した数,
//     precision: agree_total / accepted_total, coverage: 1件以上採用された局面の割合]
// }
struct ThresholdPoint {
    double threshold = 0.0;
    std::size_t accepted_total = 0;
    std::size_t agree_total = 0;
    double precision = 0.0;
    double coverage = 0.0;
};

// {
//   責務: [ExtensionPoint: 根の延長の手数1つの、基準探索との一致を保持する],
//   フィールド: [plies: 延長の手数（0 は延長なし＝基本）, positions_used: 記憶を使った局面数, agrees_reference: 基準探索（深さ+1、ノード4倍）と一致した数]
// }
struct ExtensionPoint {
    int plies = 0;
    std::size_t positions_used = 0;
    std::size_t agrees_reference = 0;
};

// {
//   責務: [CalibrationReport: キャリブレーションの測定値と決めた値を保持する],
//   フィールド: [
//     memory_entries: 記憶の件数, positions: 測った局面数, top1_similarity_mean: 最も近い経験の類似度の平均,
//     thresholds: 閾値ごとの精度と被覆, chosen_threshold: 選んだ閾値,
//     extensions: 延長の手数ごとの一致, chosen_extension: 選んだ延長の手数,
//     advise_ms_mean / advise_ms_p99: 助言（検索・検証・融合）の時間, search_ms_mean: 探索1回の時間,
//     recommended_deadline_ms: 助言の時間の p99 の2倍（下限 1 ms）
//   ]
// }
struct CalibrationReport {
    std::size_t memory_entries = 0;
    std::size_t positions = 0;
    double top1_similarity_mean = 0.0;
    std::vector<ThresholdPoint> thresholds;
    double chosen_threshold = 0.0;
    std::vector<ExtensionPoint> extensions;
    int chosen_extension = 0;
    double advise_ms_mean = 0.0;
    double advise_ms_p99 = 0.0;
    double search_ms_mean = 0.0;
    double recommended_deadline_ms = 0.0;
};

// {
//   責務: [run_shogi_ab: 基本 AI の自己対局から記憶を作り、同一計算量で記憶あり・なしを対局させ、エントリごとの有害を監視する],
//   処理: [
//     1: 基本 AI 同士の自己対局を指し、Memory Writer で記憶へ書く,
//     2: 記憶を統合し、近似索引を作る,
//     3: 評価局ごとに色を入れ替え、記憶あり（根の延長）と基本の探索を同じ node_limit で対局させる,
//     4: 記憶あり側が指した手と一致した採用経験に、その局の結果（勝ち 1、負け 2、引き分け 0）を記録する,
//     5: 勝敗・ノード・記憶の使用・有害率を集計し、Wilson 区間を求める
//   ],
//   引数: [config: 条件],
//   戻り値: [結果],
//   副作用: [なし（記憶はこの検査の中だけに作る）],
//   エラー: [設定が不正なら std::invalid_argument]
// }
AbReport run_shogi_ab(const AbConfig& config);

// {
//   責務: [run_calibration: 検証用の局面で、類似度閾値・延長の手数・締切を測って決める（評価局とは別の乱数）],
//   処理: [
//     1: 記憶を作る（run_shogi_ab と同じ）,
//     2: 検証用の自己対局から局面を等間隔に取る,
//     3: 各局面で基本探索・基準探索（深さ+1、ノード4倍）・検索候補の検証を行い、閾値ごとの精度と被覆を集計する,
//     4: 精度最大の閾値（被覆が下限以上のもの）を選ぶ,
//     5: 選んだ閾値で記憶を使う局面について、延長 0・1・2 の基準探索との一致を比べて延長を選ぶ,
//     6: 助言の時間を測り、締切の推奨値を決める
//   ],
//   引数: [config: 条件],
//   戻り値: [測定値と決めた値],
//   副作用: [なし],
//   エラー: [設定が不正なら std::invalid_argument]
// }
CalibrationReport run_calibration(const CalibrationConfig& config);

} // namespace kadoka::episodic::shogi
