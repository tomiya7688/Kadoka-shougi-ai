#pragma once

// {
//   責務: [SVM（サポートベクター回帰）の特徴量・学習・推論を提供する。Issue #479 の名前なしReference AI の純粋な学習部],
//   依存: [kadoka_shogi_core（局面・合法手）] [kadoka_shogi_alpha_beta（教師値の MaterialEvaluator）]
// }

#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::svm {

// 固定盤面特徴量の次元数（手番側・相手側の盤上枚数・持ち駒・成駒・玉の筋と段）
inline constexpr std::size_t kSvmFeatureCount = 44;

// 推論時に使えるサポートベクターの上限（#479 暫定。推論コストの上限として使う）
inline constexpr std::size_t kDefaultMaxSupportVectors = 4096;

/*
{
  "責務": { "SvmKernel": "SVR のカーネルの種類を表す" },
  "値": { "Linear": "線形カーネル（重みベクトルに畳み込めるため推論は特徴量の次元数に比例する）", "Rbf": "RBFカーネル（サポートベクターの数に比例する）" }
}
*/
enum class SvmKernel : std::uint8_t {
    Linear,
    Rbf,
};

/*
{
  "責務": { "SvmModel": "学習済みSVRの固定パラメータ（対局中は変更しない checkpoint）を保持する" },
  "フィールド": {
    "kernel": "カーネルの種類",
    "gamma": "RBFカーネルの幅。線形では使わない",
    "feature_mean": "学習データの特徴量の平均（標準化用、訓練データのみで計算）",
    "feature_scale": "学習データの特徴量の標準偏差（定数列は 1.0 に置き換える）",
    "target_scale_cp": "教師値を割る尺度（cp）。推論値に掛けて cp に戻す（暫定値 #479）",
    "weights": "線形カーネル時の重み（標準化後の空間）",
    "support_vectors": "RBF時のサポートベクター（標準化後、行ごとに特徴量を持つ）",
    "coefficients": "RBF時の各サポートベクターの係数（双対変数の差）",
    "bias": "バイアス（双対変数の総和。カーネルに+1を加えて定数項を吸収した結果）"
  },
  "補足": ["線形時は weights を使い support_vectors は空。RBF時は weights を使わない"]
}
*/
struct SvmModel {
    SvmKernel kernel{SvmKernel::Linear};
    double gamma{0.0};
    std::vector<double> feature_mean{};
    std::vector<double> feature_scale{};
    double target_scale_cp{1000.0}; // 暫定値 #479
    std::vector<double> weights{};
    std::vector<std::vector<double>> support_vectors{};
    std::vector<double> coefficients{};
    double bias{0.0};
};

/*
{
  "責務": { "board_features": "局面を手番側の視点の固定特徴量（44次元）にする" },
  "処理": [
    "盤上の基本駒7種（歩〜飛、玉を除く）の手番側・相手側の枚数を数える",
    "持ち駒7種の手番側・相手側の枚数を数える",
    "成駒6種の手番側・相手側の枚数を数える",
    "玉の筋と段を手番側・相手側の順で入れる（玉が無ければ0）"
  ],
  "引数": { "position": "特徴量を作る局面（変更しない）" },
  "戻り値": { "features": "kSvmFeatureCount 個の数値。並びは 0-6 盤上の手番側, 7-13 盤上の相手側, 14-20 持ち駒の手番側, 21-27 持ち駒の相手側, 28-33 成駒の手番側, 34-39 成駒の相手側, 40-41 手番側の玉の筋・段, 42-43 相手側の玉の筋・段" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
std::vector<double> board_features(const shogi::Position& position);

/*
{
  "責務": { "predict_value_cp": "生の特徴量から、手番側の評価値（cp）を推論する" },
  "処理": [
    "特徴量の個数が kSvmFeatureCount と一致するか確かめる",
    "学習時の平均と尺度で標準化する",
    "線形なら重みとの内積、RBFならサポートベクターごとのカーネル値の和を求める",
    "バイアスを足し、教師値の尺度を掛けて cp に戻す"
  ],
  "引数": { "model": "学習済みモデル", "raw_features": "board_features の出力" },
  "戻り値": { "value_cp": "手番側の評価値（cp）" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "特徴量の個数が違う、またはモデルの次元が合わない場合" }
}
*/
double predict_value_cp(const SvmModel& model, const std::vector<double>& raw_features);

/*
{
  "責務": { "SvrOptions": "SVR の学習設定を保持する" },
  "フィールド": {
    "kernel": "カーネルの種類",
    "c": "箱制約 C（既定 1.0。仕様 #479）",
    "epsilon": "不感帯 epsilon（既定 0.1。仕様 #479）",
    "gamma": "RBFカーネルの幅（既定は 1/特徴量数。#479 暫定）",
    "max_sweeps": "座標降下の掃引回数の上限（#479 暫定）",
    "tolerance": "1回の掃引での最大変化量がこれ未満なら収束とみなす（#479 暫定）",
    "max_support_vectors": "サポートベクターの上限。超えたら学習を拒否する（推論上限）"
  }
}
*/
struct SvrOptions {
    SvmKernel kernel{SvmKernel::Linear};
    double c{1.0};
    double epsilon{0.1};
    double gamma{1.0 / static_cast<double>(kSvmFeatureCount)}; // 暫定値 #479
    int max_sweeps{2000};   // 暫定値 #479（RBFは約1500掃引で収束を確認）
    double tolerance{1e-5}; // 暫定値 #479
    std::size_t max_support_vectors{kDefaultMaxSupportVectors};
};

/*
{
  "責務": { "SvrDataset": "学習用の特徴量・教師値・対局IDを保持する" },
  "フィールド": {
    "features": "行ごとの生の特徴量（board_features の出力）",
    "targets_cp": "行ごとの教師値（手番側の視点の cp）",
    "game_ids": "行ごとの対局ID（train/heldout の分割単位）"
  }
}
*/
struct SvrDataset {
    std::vector<std::vector<double>> features{};
    std::vector<double> targets_cp{};
    std::vector<std::size_t> game_ids{};
};

/*
{
  "責務": { "SvrTrainResult": "SVR 学習の結果を保持する" },
  "フィールド": {
    "model": "学習済みモデル",
    "sweeps": "使った掃引回数",
    "converged": "収束したかどうか",
    "support_count": "非零の双対変数の数（サポートベクターの数）"
  }
}
*/
struct SvrTrainResult {
    SvmModel model{};
    int sweeps{0};
    bool converged{false};
    std::size_t support_count{0};
};

/*
{
  "責務": { "SvmTrainConfig": "自己生成データと学習の設定をまとめる（参加者の設定 hash の入力にもなる）" },
  "フィールド": {
    "seed": "自己生成の乱数 seed（固定 seed で同じデータになる）",
    "games": "自己生成する対局数（暫定値 #479）",
    "train_games": "学習に使う対局数（先頭から。残りは heldout）（暫定値 #479）",
    "max_plies": "1対局で記録する最大手数（暫定値 #479）",
    "target_scale_cp": "教師値の尺度（cp）（暫定値 #479）",
    "svr": "SVR の学習設定"
  },
  "補足": ["教師値は同じ局面の MaterialEvaluator の値（手番側の視点）。外部棋譜は使わない"]
}
*/
struct SvmTrainConfig {
    std::uint64_t seed{479};
    std::size_t games{32};
    std::size_t train_games{24};
    std::size_t max_plies{40};
    double target_scale_cp{1000.0}; // 暫定値 #479
    SvrOptions svr{};
};

/*
{
  "責務": { "SvmTrainingReport": "自己生成データで学習した結果と heldout の誤差を保持する" },
  "フィールド": {
    "model": "学習済みモデル",
    "train_rows": "学習に使った局面数",
    "heldout_rows": "評価に使った局面数（学習と対局単位で分かれる）",
    "heldout_mae_cp": "heldout の平均絶対誤差（cp）。予測誤差の記録に使う",
    "sweeps": "使った掃引回数",
    "converged": "収束したかどうか",
    "support_count": "非零の双対変数の数"
  }
}
*/
struct SvmTrainingReport {
    SvmModel model{};
    std::size_t train_rows{0};
    std::size_t heldout_rows{0};
    double heldout_mae_cp{0.0};
    int sweeps{0};
    bool converged{false};
    std::size_t support_count{0};
};

/*
{
  "責務": { "build_self_play_dataset": "固定 seed の合法手ランダム対局を自己生成し、局面ごとの特徴量と教師値を作る" },
  "処理": [
    "対局ごとに対局IDから派生 seed を作る",
    "開始局面から合法手を seed 付きの乱数で1つずつ選んで指す",
    "合法手が無くなるか max_plies に達したら対局を終える",
    "各局面の特徴量と MaterialEvaluator の値（手番側の cp）を記録する"
  ],
  "引数": { "config": "自己生成の設定（seed・対局数・最大手数）" },
  "戻り値": { "dataset": "特徴量・教師値・対局ID" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
SvrDataset build_self_play_dataset(const SvmTrainConfig& config);

/*
{
  "責務": { "train_svr": "訓練データで標準化と SVR（線形または RBF）の双対座標降下を行い、固定モデルを作る" },
  "処理": [
    "訓練データだけで特徴量の平均と標準偏差を求める（定数列は尺度 1.0）",
    "教師値を target_scale_cp で割る",
    "カーネルに +1 を加えて定数項を吸収し、双対変数を座標降下で更新する（箱制約 C と不感帯 epsilon の軟閾値）",
    "非零の双対変数をサポートベクターとして保存し、線形なら重みに畳み込む"
  ],
  "引数": { "rows": "訓練データ", "options": "SVR の学習設定", "target_scale_cp": "教師値の尺度（cp）" },
  "戻り値": { "result": "学習済みモデルと収束情報" },
  "副作用": { "なし": "" },
  "エラー": {
    "std::invalid_argument": "行が空、行ごとの次元が揃わない、C や epsilon が不正、尺度が0以下の場合",
    "std::runtime_error": "サポートベクターの数が max_support_vectors を超える場合（推論上限）"
  }
}
*/
SvrTrainResult train_svr(const SvrDataset& rows, const SvrOptions& options, double target_scale_cp);

/*
{
  "責務": { "train_svm_from_self_play": "自己生成データを対局単位で train/heldout に分け、訓練データで学習して heldout の誤差を測る" },
  "処理": [
    "build_self_play_dataset で局面を作る",
    "game_id が train_games 未満の局面を訓練データ、残りを heldout にする",
    "訓練データで train_svr を実行する",
    "heldout の平均絶対誤差（cp）を求める"
  ],
  "引数": { "config": "自己生成と学習の設定" },
  "戻り値": { "report": "学習済みモデルと heldout の誤差" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "train_games が 1 未満または games を超える場合" }
}
*/
SvmTrainingReport train_svm_from_self_play(const SvmTrainConfig& config);

} // namespace kadoka::svm
