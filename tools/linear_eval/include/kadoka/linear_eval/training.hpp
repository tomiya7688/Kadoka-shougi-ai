#pragma once

/* {
  "責務": ["教師棋譜の読み込み、対局単位のデータ分割、再探索学習、checkpoint、ablation、Champion の昇格と rollback を提供する"],
  "依存": ["pv_search.hpp", "kadoka_shogi_dataset_splitter", "kadoka_shogi_checkpoint_store", "kadoka_shogi_champion_gate"],
  "補足": ["Issue #439"]
} */

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/dataset/dataset_splitter.hpp"
#include "kadoka/linear_eval/pv_search.hpp"
#include "kadoka/training/checkpoint_store.hpp"

#include <cstdint>
#include <filesystem>
#include <istream>
#include <map>
#include <string>
#include <vector>

namespace kadoka::linear_eval {

/* {
  "責務": ["TeacherGame: 出典と利用条件を持つ教師棋譜1局を保持する"],
  "フィールド": ["game_id: 対局ID", "source: 出典の区分（recipe 名）", "license: 利用条件", "strength: 教師の強さの記録",
                 "confidence: 信頼度（0以上1以下）", "positions: 開始局面からの局面列（moves より1つ多い）", "moves: 指し手"]
} */
struct TeacherGame {
    std::string game_id;
    std::string source;
    std::string license;
    std::string strength;
    double confidence = 1.0;
    std::vector<shogi::Position> positions;
    std::vector<shogi::Move> moves;
};

/* {
  "責務": ["TeacherLoad: 読み込んだ棋譜と、除外した行の理由を保持する"],
  "フィールド": ["games: 読み込めた棋譜", "errors: 行番号つきの除外理由"]
} */
struct TeacherLoad {
    std::vector<TeacherGame> games;
    std::vector<std::string> errors;
};

/* {
  "責務": ["load_teacher_games: タブ区切り（game_id, source, license, strength, confidence, USI position の内容）を読む"],
  "処理": ["1: 空行と # の行を飛ばす 2: 項目と重複IDと信頼度を検査する 3: 全指し手を合法手と照合する"],
  "引数": ["input: 入力"],
  "戻り値": ["棋譜と除外理由（不正な行の対局は使わない）"]
} */
[[nodiscard]] TeacherLoad load_teacher_games(std::istream& input);

/* {
  "責務": ["DataSplit: 対局単位の学習・選抜・最終 holdout と、除いた重複局面数を保持する"],
  "フィールド": ["train: 学習局面", "validation: 選抜局面", "holdout: 最終評価局面", "duplicates_removed: 除いた数"]
} */
struct DataSplit {
    /* {
      "責務": ["Item: 1局面（対局の添字と手数の添字）を指す"],
      "フィールド": ["game: 棋譜の添字", "ply: 指し手の添字"]
    } */
    struct Item {
        std::size_t game = 0;
        std::size_t ply = 0;
    };
    std::vector<Item> train;
    std::vector<Item> validation;
    std::vector<Item> holdout;
    std::size_t duplicates_removed = 0;
};

/* {
  "責務": ["split_positions: 対局単位で分割し、他の分割にある局面を除いて教師漏洩を防ぐ"],
  "処理": ["1: split_by_game で分ける 2: holdout の局面を選抜と学習から、選抜の局面を学習から除く"],
  "引数": ["games: 棋譜", "seed: 分割の seed", "ratios: 比率"],
  "戻り値": ["分割"],
  "エラー": ["比率が不正なら invalid_argument"]
} */
[[nodiscard]] DataSplit split_positions(const std::vector<TeacherGame>& games, std::uint64_t seed,
                                        const dataset::SplitRatios& ratios = {});

/* {
  "責務": ["TrainerConfig: 再探索学習の設定を保持する"],
  "フィールド": ["spec: 特徴", "extraction: PV 抽出条件", "tau: 温度", "learning_rate: 学習率", "l2: 正則化係数",
                 "max_update_norm: 1回の更新量の上限（trust region）", "epochs: PV 固定の更新回数",
                 "split_seed: 分割の seed", "ratios: 分割比率"],
  "補足": ["数値の既定は仮の値で、pilot の後に固定する（Issue #439）"]
} */
struct TrainerConfig {
    FeatureSpec spec{};
    ExtractionConfig extraction{};
    double tau = 200.0;
    double learning_rate = 2000.0;
    double l2 = 1e-5;
    double max_update_norm = 50.0;
    int epochs = 4;
    std::uint64_t split_seed = 1;
    dataset::SplitRatios ratios{};
};

/* {
  "責務": ["DatasetMetrics: ある局面集合での教師との一致を保持する"],
  "フィールド": ["samples: 使えた標本数", "excluded: 除外数", "top1_agreement: 教師手が全代替手より高い割合",
                 "mean_loss: 標本あたりの softplus 損失（代替手平均、信頼度で重み付け）"]
} */
struct DatasetMetrics {
    std::size_t samples = 0;
    std::size_t excluded = 0;
    double top1_agreement = 0.0;
    double mean_loss = 0.0;
};

/* {
  "責務": ["GenerationReport: 1世代の学習結果を保持する"],
  "フィールド": ["generation: 世代番号", "train: 再探索後の学習集合", "validation: 再探索後の選抜集合",
                 "rank_flip_rate: 更新後の再探索で教師手の順位判定が変わった割合", "update_norm: 更新量の合計"]
} */
struct GenerationReport {
    std::uint64_t generation = 0;
    DatasetMetrics train;
    DatasetMetrics validation;
    double rank_flip_rate = 0.0;
    double update_norm = 0.0;
};

/* {
  "責務": ["material_weights: 標準の駒価値で初期化した重みを作る"],
  "引数": ["spec: 特徴の指定"],
  "戻り値": ["重み（KKP・KPP は0）"]
} */
[[nodiscard]] LinearEvaluator material_weights(const FeatureSpec& spec);

/* {
  "責務": ["Trainer: PV 固定の更新と再探索を交互に行う"],
  "フィールド": ["games_: 教師棋譜", "config_: 設定", "split_: データ分割", "weights_: 現在の重み",
                 "generation_: 完了した世代数"],
  "副作用": ["run_generation は重みと世代を変える"]
} */
class Trainer {
  public:
    /* {
      "責務": ["コンストラクタ: 分割を作り、駒価値から始める"],
      "引数": ["games: 教師棋譜", "config: 設定"],
      "エラー": ["設定が不正、または学習局面が無ければ invalid_argument"]
    } */
    Trainer(std::vector<TeacherGame> games, const TrainerConfig& config);

    /* {
      "責務": ["run_generation: PV 抽出、固定 PV の更新、再探索を1回行う"],
      "戻り値": ["世代の報告"]
    } */
    GenerationReport run_generation();

    /* {
      "責務": ["evaluate_split: 現在の重みで局面集合を再探索して指標を返す（学習しない）"],
      "引数": ["items: 局面の集合"],
      "戻り値": ["指標"]
    } */
    [[nodiscard]] DatasetMetrics evaluate_split(const std::vector<DataSplit::Item>& items) const;

    /* {
      "責務": ["save: 重み・世代・設定と dataset の hash を checkpoint に保存する"],
      "引数": ["path: 新規ファイル"],
      "エラー": ["checkpoint_store の定義に従う"]
    } */
    void save(const std::filesystem::path& path) const;

    /* {
      "責務": ["load: 同じ設定と dataset の checkpoint から再開する"],
      "引数": ["path: checkpoint"],
      "エラー": ["設定・dataset の不一致や破損は runtime_error"]
    } */
    void load(const std::filesystem::path& path);

    /* {
      "責務": ["weights: 現在の重みを返す"],
      "戻り値": ["重み"]
    } */
    [[nodiscard]] const LinearEvaluator& weights() const noexcept {
        return weights_;
    }

    /* {
      "責務": ["split: データ分割を返す"],
      "戻り値": ["分割"]
    } */
    [[nodiscard]] const DataSplit& split() const noexcept {
        return split_;
    }

  private:
    /* {
      "責務": ["extract: 局面集合を現在の重みで標本にする"],
      "引数": ["items: 局面の集合"],
      "戻り値": ["標本"]
    } */
    [[nodiscard]] std::vector<TrainingSample> extract(const std::vector<DataSplit::Item>& items) const;

    /* {
      "責務": ["compatibility: 設定と dataset の hash を返す"],
      "戻り値": ["checkpoint の照合条件"]
    } */
    [[nodiscard]] training::CheckpointCompatibility compatibility() const;

    std::vector<TeacherGame> games_;
    TrainerConfig config_;
    DataSplit split_;
    LinearEvaluator weights_;
    std::uint64_t generation_ = 0;
};

/* {
  "責務": ["AblationResult: 特徴の段階ごとの holdout 指標と費用を保持する"],
  "フィールド": ["version: 特徴の版", "holdout: holdout の指標", "nonzero_weights: 0でない重みの数",
                 "microseconds_per_eval: 1局面の評価時間（実測）"]
} */
struct AblationResult {
    std::string version;
    DatasetMetrics holdout;
    std::size_t nonzero_weights = 0;
    double microseconds_per_eval = 0.0;
};

/* {
  "責務": ["run_ablation: 同じ教師と設定で3段階の特徴を学習し holdout を比べる"],
  "引数": ["games: 教師棋譜", "config: 共通の設定（spec.set は置き換える）", "generations: 世代数"],
  "戻り値": ["駒価値・KKP・KPP の順の結果"]
} */
[[nodiscard]] std::vector<AblationResult> run_ablation(const std::vector<TeacherGame>& games,
                                                       const TrainerConfig& config, int generations);

/* {
  "責務": ["ChampionLineage: Champion の版の履歴を持ち、独立評価を満たす候補だけ昇格し、戻せるようにする"],
  "フィールド": ["versions_: 版の列（末尾が現 Champion）", "history_: 昇格ゲートの決定履歴"]
} */
class ChampionLineage {
  public:
    /* {
      "責務": ["コンストラクタ: 最初の Champion の版を置く"],
      "引数": ["initial_version: 版"],
      "エラー": ["空なら invalid_argument"]
    } */
    explicit ChampionLineage(std::string initial_version);

    /* {
      "責務": ["champion: 現 Champion の版を返す"],
      "戻り値": ["版"]
    } */
    [[nodiscard]] const std::string& champion() const noexcept;

    /* {
      "責務": ["try_promote: 昇格ゲートと holdout の改善幅を両方満たす場合だけ昇格する"],
      "処理": ["1: 版の一致を確認する 2: 共通の champion gate を評価して記録する 3: holdout の改善幅を確認する"],
      "引数": ["input: 独立対局の結果と閾値（champion.model.version は現版）", "champion_holdout: 現版の holdout 一致率",
               "candidate_holdout: 候補の holdout 一致率", "min_holdout_gain: 必要な改善幅"],
      "戻り値": ["昇格したら true"],
      "エラー": ["版の不一致やゲート入力の不正は invalid_argument"]
    } */
    bool try_promote(const best::GateInput& input, double champion_holdout, double candidate_holdout,
                     double min_holdout_gain);

    /* {
      "責務": ["rollback: 直前の Champion へ戻す"],
      "戻り値": ["戻せたら true（最初の版なら false）"]
    } */
    bool rollback() noexcept;

    /* {
      "責務": ["serialize: 版の列を1行1版の文字列にする"],
      "戻り値": ["文字列"]
    } */
    [[nodiscard]] std::string serialize() const;

    /* {
      "責務": ["deserialize: serialize の文字列から版の列を復元する"],
      "引数": ["text: 文字列"],
      "戻り値": ["系譜（ゲートの決定履歴は別に保存する）"],
      "エラー": ["版が無ければ invalid_argument"]
    } */
    [[nodiscard]] static ChampionLineage deserialize(const std::string& text);

    /* {
      "責務": ["history: ゲートの決定履歴を返す"],
      "戻り値": ["決定履歴"]
    } */
    [[nodiscard]] const best::ChampionGateHistory& history() const noexcept {
        return history_;
    }

  private:
    std::vector<std::string> versions_;
    best::ChampionGateHistory history_;
};

} /* namespace kadoka::linear_eval */
