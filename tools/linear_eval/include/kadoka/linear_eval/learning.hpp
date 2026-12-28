#pragma once
/* {
  "責務": ["教師棋譜の読込、候補手の PV 探索と葉特徴の抽出、pairwise 学習、対局単位の分割、再探索 runner と checkpoint を提供する（Issue #439）"],
  "依存": ["features.hpp", "kadoka_dataset_splitter", "kadoka_shogi_checkpoint_store"]
} */

#include "kadoka/dataset/dataset_splitter.hpp"
#include "kadoka/linear_eval/features.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::linear_eval {

/* {
  "責務": ["PvSearchOptions: 教師と代替手で共通の固定探索条件"],
  "フィールド": ["depth: 根の手を指した後も含む読みの深さ（1以上）", "quiescence_depth: 取る手だけの延長の上限", "node_limit: 根の1手あたりのノード上限"]
} */
struct PvSearchOptions {
    int depth = 2;
    int quiescence_depth = 4;
    std::uint64_t node_limit = 200000;
};

/* {
  "責務": ["PvResult: 1手の探索結果"],
  "フィールド": ["value: 根の手番側の視点の値", "pv: 指した手から葉まで", "leaf: PV 末端局面", "nodes: ノード数", "complete: 予算内で終えたか", "mate: 詰み値か"]
} */
struct PvResult {
    double value = 0.0;
    std::vector<shogi::Move> pv;
    shogi::Position leaf;
    std::uint64_t nodes = 0;
    bool complete = true;
    bool mate = false;
};

/* {
  "責務": ["search_move_pv: root で move を指した後を全幅の窓で探索し、値と PV 末端を返す（値は常に正確な値で bound ではない）"],
  "引数": ["model: 重み", "root: 根の局面", "move: 合法手", "options: 探索条件"],
  "戻り値": ["探索結果"],
  "エラー": ["depth が1未満なら invalid_argument"]
} */
PvResult search_move_pv(const LinearModel& model, const shogi::Position& root, const shogi::Move& move,
                        const PvSearchOptions& options);

/* {
  "責務": ["TeacherSource: 教師の由来と強さ。recipe ごとに分けて管理する"],
  "フィールド": ["recipe: professional / strong_ai / selfplay / other_ai", "origin: 出典", "license: 利用条件", "strength: 教師の強さ", "teacher_depth: 教師の探索深度（不明は0）", "confidence: 信頼度（0より大きく1以下）"]
} */
struct TeacherSource {
    std::string recipe;
    std::string origin;
    std::string license;
    std::string strength;
    int teacher_depth = 0;
    double confidence = 1.0;
};

/* {
  "責務": ["TeacherGame: 教師棋譜の1局"],
  "フィールド": ["game_id: 対局ID", "source: 由来", "start_sfen: 開始局面", "moves: USI の指し手列"]
} */
struct TeacherGame {
    std::string game_id;
    TeacherSource source;
    std::string start_sfen;
    std::vector<std::string> moves;
};

/* {
  "責務": ["parse_usi_position_line: USI の position 行を教師棋譜にする"],
  "引数": ["game_id: 対局ID", "line: position startpos|sfen ... [moves ...]", "source: 由来"],
  "戻り値": ["教師棋譜"],
  "エラー": ["形式違い、出典・利用条件の欠落、信頼度の範囲外は invalid_argument"]
} */
TeacherGame parse_usi_position_line(std::string_view game_id, std::string_view line, const TeacherSource& source);

/* {
  "責務": ["ExtractionOptions: 候補抽出の条件"],
  "フィールド": ["search: 固定探索条件", "hard_alternatives: 深さ1で強い代替手の数", "random_alternatives: 残りから無作為に選ぶ数", "seed: 抽選の種", "max_plies: 1局で使う手数の上限"]
} */
struct ExtractionOptions {
    PvSearchOptions search{};
    std::size_t hard_alternatives = 4;
    std::size_t random_alternatives = 2;
    std::uint64_t seed = 1;
    std::size_t max_plies = 256;
};

/* {
  "責務": ["Candidate: 1候補手の PV 葉特徴（根の手番側の視点へ符号をそろえた値）"],
  "フィールド": ["move: USI の手", "features: 葉特徴", "value: 抽出時の探索値"]
} */
struct Candidate {
    std::string move;
    KeyedFeatures features;
    double value = 0.0;
};

/* {
  "責務": ["TrainingSample: 1局面の教師手と代替手の比較データ"],
  "フィールド": ["game_id: 対局ID", "position_key: 手数を除く SFEN", "teacher: 教師手", "alternatives: 代替手", "weight: 信頼度と比較できた割合の積", "search_version: 評価器世代と探索条件", "legal_moves: 合法手数（抽出条件の記録）"]
} */
struct TrainingSample {
    std::string game_id;
    std::string position_key;
    Candidate teacher;
    std::vector<Candidate> alternatives;
    double weight = 1.0;
    std::string search_version;
    std::size_t legal_moves = 0;
};

/* {
  "責務": ["Exclusion: 除外した局面の理由"],
  "フィールド": ["game_id: 対局ID", "ply: 開始からの手番号", "reason: illegal_teacher / teacher_incomplete / teacher_mate / no_alternative"]
} */
struct Exclusion {
    std::string game_id;
    std::size_t ply = 0;
    std::string reason;
};

/* {
  "責務": ["ExtractionResult: 抽出した比較データと除外の一覧"],
  "フィールド": ["samples: 比較データ", "exclusions: 除外"]
} */
struct ExtractionResult {
    std::vector<TrainingSample> samples;
    std::vector<Exclusion> exclusions;
};

/* {
  "責務": ["extract_samples: 現在の重みで教師手と代替手を探索し、比較データを作る"],
  "処理": ["1: 教師手の合法性を確認する（不合法ならその局を打ち切る） 2: 深さ1の値で hard な代替手と無作為の代替手を選ぶ 3: 同じ条件で PV を探索し、詰み値と未完了の候補を外す"],
  "引数": ["model: 重み", "games: 教師棋譜", "options: 抽出条件", "generation: 評価器の世代"],
  "戻り値": ["比較データと除外"],
  "エラー": ["開始局面が不正なら Position の例外"]
} */
ExtractionResult extract_samples(const LinearModel& model, const std::vector<TeacherGame>& games,
                                 const ExtractionOptions& options, std::uint64_t generation);

/* {
  "責務": ["TrainOptions: PV 固定区間の学習条件"],
  "フィールド": ["epochs: PV を固定する更新回数の上限", "learning_rate: 学習率", "tau: 温度", "lambda: L2 係数", "trust_radius: 再探索までの重み1個の変化の上限"],
  "補足": ["数値は pilot 前の仮の初期値（Issue #439）"]
} */
struct TrainOptions {
    std::size_t epochs = 4;
    double learning_rate = 10.0; // 仮の値 (Issue #439)
    double tau = 100.0;          // 仮の値 (Issue #439)
    double lambda = 1e-6;        // 仮の値 (Issue #439)
    double trust_radius = 50.0;  // 仮の値 (Issue #439)
};

/* {
  "責務": ["SampleMetrics: 固定 PV 上の指標"],
  "フィールド": ["loss: 重み付き平均の softplus 損失", "top1_rate: 教師手が全代替手を上回る割合", "mean_rank: 教師手の平均順位（1が最良）", "samples: 件数"]
} */
struct SampleMetrics {
    double loss = 0.0;
    double top1_rate = 0.0;
    double mean_rank = 0.0;
    std::size_t samples = 0;
};

/* {
  "責務": ["evaluate_samples: 固定 PV の比較データで損失と順位を測る"],
  "引数": ["model: 重み", "samples: 比較データ", "tau: 正の温度"],
  "戻り値": ["指標（0件なら全て0）"]
} */
SampleMetrics evaluate_samples(const LinearModel& model, const std::vector<TrainingSample>& samples, double tau);

/* {
  "責務": ["train_fixed_pv: PV を固定して勾配降下を行う"],
  "処理": ["1: 特徴を索引へ登録する 2: 組ごとの勾配を重み付き平均し L2 項を足す 3: 開始時の重みから trust_radius 以内へ切り詰める"],
  "引数": ["model: 更新する重み", "samples: 比較データ", "options: 学習条件"],
  "戻り値": ["実行した更新回数"],
  "副作用": ["model を変更する"]
} */
std::size_t train_fixed_pv(LinearModel& model, const std::vector<TrainingSample>& samples, const TrainOptions& options);

/* {
  "責務": ["DataSplit: 対局単位の学習・選抜・最終 holdout"],
  "フィールド": ["training: 学習", "validation: 選抜", "holdout: 最終確認"]
} */
struct DataSplit {
    std::vector<TeacherGame> training;
    std::vector<TeacherGame> validation;
    std::vector<TeacherGame> holdout;
};

/* {
  "責務": ["split_games: 対局ID単位で再現可能に分割する"],
  "引数": ["games: 教師棋譜（ID は一意）", "seed: 抽選の種", "ratios: 分割比率"],
  "戻り値": ["分割"],
  "エラー": ["ID の重複や比率の不正は invalid_argument"]
} */
DataSplit split_games(const std::vector<TeacherGame>& games, std::uint64_t seed, const dataset::SplitRatios& ratios);

/* {
  "責務": ["remove_seen_positions: 学習側にある局面を評価側から除く（局面重複による漏洩防止）"],
  "引数": ["samples: 評価側の比較データ", "seen: 除く基準の比較データ"],
  "戻り値": ["残った比較データ"]
} */
std::vector<TrainingSample> remove_seen_positions(std::vector<TrainingSample> samples,
                                                  const std::vector<TrainingSample>& seen);

/* {
  "責務": ["RunnerOptions: 再探索学習 runner の条件"],
  "フィールド": ["generations: 到達する世代数", "extraction: 抽出条件", "train: 学習条件", "checkpoint_dir: 保存先（空なら保存しない）", "dataset_version: データ版"]
} */
struct RunnerOptions {
    std::uint64_t generations = 2;
    ExtractionOptions extraction{};
    TrainOptions train{};
    std::filesystem::path checkpoint_dir;
    std::string dataset_version = "unversioned";
};

/* {
  "責務": ["GenerationReport: 1世代の結果"],
  "フィールド": ["generation: 完了した世代番号", "training_before: 再探索直後の指標", "training_after: 固定 PV 学習後の指標", "validation: 再探索した選抜データの指標", "rank_flips: 前世代から教師手の順位が変わった学習局面数", "excluded: 除外数"]
} */
struct GenerationReport {
    std::uint64_t generation = 0;
    SampleMetrics training_before;
    SampleMetrics training_after;
    SampleMetrics validation;
    std::size_t rank_flips = 0;
    std::size_t excluded = 0;
};

/* {
  "責務": ["training_config_hash: 抽出と学習の条件と特徴群のハッシュ（再開の互換性検査用。世代数は含めない）"],
  "引数": ["model: 特徴群の参照元", "options: runner 条件"],
  "戻り値": ["SHA-256 の設定ハッシュ"]
} */
std::string training_config_hash(const LinearModel& model, const RunnerOptions& options);

/* {
  "責務": ["run_training: 再探索→固定 PV 学習→選抜データ評価を世代ごとに繰り返し、checkpoint を保存する"],
  "処理": ["1: start_generation から options.generations まで実行する 2: 世代ごとに gen-N.ckpt を保存する"],
  "引数": ["model: 更新する重み", "split: 分割済みの棋譜（holdout は使わない）", "options: 条件", "start_generation: 再開する世代"],
  "戻り値": ["世代ごとの結果"],
  "副作用": ["model の変更と checkpoint の作成"],
  "補足": ["rank_flips は再開直後の世代では0になる。optimizer は状態を持たない SGD、抽選は seed と対局IDと手番号だけで決まる"]
} */
std::vector<GenerationReport> run_training(LinearModel& model, const DataSplit& split, const RunnerOptions& options,
                                           std::uint64_t start_generation = 0);

/* {
  "責務": ["ResumeState: checkpoint から復元した状態"],
  "フィールド": ["model: 重み", "generation: 完了した世代数"]
} */
struct ResumeState {
    LinearModel model;
    std::uint64_t generation = 0;
};

/* {
  "責務": ["resume_training_state: 条件とデータ版が一致する checkpoint を読み込む"],
  "引数": ["path: checkpoint", "options: runner 条件", "expected_groups: 特徴群を持つモデル"],
  "戻り値": ["復元状態"],
  "エラー": ["不一致や破損は runtime_error"]
} */
ResumeState resume_training_state(const std::filesystem::path& path, const RunnerOptions& options,
                                  const LinearModel& expected_groups);

} /* namespace kadoka::linear_eval */
