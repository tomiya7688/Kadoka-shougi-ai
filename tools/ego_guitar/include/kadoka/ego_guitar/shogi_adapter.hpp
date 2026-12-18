#pragma once

// エゴギターマシーンの根探索を実局面の将棋（engine の合法手生成・終局判定）へ接続する層。
// 評価は駒得に基づく純粋な静的評価で、NN ではない（NN 接続は #498 で扱う）。

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace kadoka::ego_guitar::shogi {

// {
//   責務: [RootChildren: 根の合法手と、各手を指した後の局面と事前確率をまとめる],
//   フィールド: [moves: 根の合法手（生成順）] [children: moves[i] を指した後の局面] [priors: 事前確率（駒得の softmax で作り、合計は1）]
// }
struct RootChildren {
    std::vector<kadoka::shogi::Move> moves;
    std::vector<kadoka::shogi::Position> children;
    std::vector<double> priors;
};

// {
//   責務: [piece_value: 駒種の価値（歩=1）を返す],
//   処理: [1: 駒種ごとの既定値を返す（成駒は元の駒に近い値、玉は0）],
//   引数: [type: 駒種],
//   戻り値: [value: 駒の価値（歩=1の単位）],
//   副作用: [なし],
//   エラー: [なし]
// }
double piece_value(kadoka::shogi::PieceType type);

// {
//   責務: [material_balance: 指定した側の駒得（盤上の駒と持駒の価値の差）を返す],
//   処理: [1: 盤上の駒を両側で合計する] [2: 持駒を両側で合計する] [3: 指定側から見た差を返す],
//   引数: [position: 局面] [side: 視点の手番],
//   戻り値: [balance: 歩=1の単位の駒得（指定側が多いと正）],
//   副作用: [なし],
//   エラー: [なし]
// }
double material_balance(const kadoka::shogi::Position& position, kadoka::shogi::Color side);

// {
//   責務: [position_value: 局面を指定側視点の評価値（-1以上1以下）にする],
//   処理: [1: 詰みなら勝者に +1、敗者に -1 を返す] [2: それ以外は駒得を10で割って -1〜1 に収める],
//   引数: [position: 局面] [side: 視点の手番],
//   戻り値: [value: 指定側視点の評価値],
//   副作用: [なし],
//   エラー: [なし]
// }
double position_value(const kadoka::shogi::Position& position, kadoka::shogi::Color side);

// {
//   責務: [root_children: 局面の合法手と各子局面、駒得の softmax による事前確率を作る],
//   処理: [1: 合法手を生成する] [2: 各手を指した後の局面を作る] [3: 手番側の駒得の softmax（温度1.0）で事前確率を作る],
//   引数: [root: 根の局面],
//   戻り値: [children: 根の合法手の情報],
//   副作用: [なし],
//   エラー: [不正な局面は engine の例外をそのまま送出する]
// }
RootChildren root_children(const kadoka::shogi::Position& root);

// {
//   責務: [find_mate_in_one: 根の手番側が1手で詰ませられる手の添字を探す],
//   処理: [1: 各子局面が手番側の勝ちの詰みかを調べる] [2: 最初に見つかった添字を返す],
//   引数: [children: 根の合法手の情報],
//   戻り値: [index: 詰みの手の添字（無ければ空）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<std::size_t> find_mate_in_one(const RootChildren& children, kadoka::shogi::Color root_side);

// {
//   責務: [tactical_candidates: 戦術救済に入れる手（詰み1手と駒取り）の添字を集める],
//   処理: [1: 詰み1手を先頭に入れる] [2: 行き先に相手の駒がある手（駒取り）を重複なしで加える],
//   引数: [root: 根の局面] [children: 根の合法手の情報],
//   戻り値: [indices: 強制候補の添字（重複なし、詰みを先頭）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::size_t> tactical_candidates(const kadoka::shogi::Position& root, const RootChildren& children);

// {
//   責務: [teacher_best_index: 深さ2（自手と相手の応手）の全幅 minimax で最善手の添字を求める（評価の正解の代わり）],
//   処理: [1: 各手について相手の全応手の最悪値（相手は最小化）を求める] [2: 詰みを見つけたら即座にその手を選ぶ] [3: 同点は添字の小さい方],
//   引数: [root: 根の局面] [children: 根の合法手の情報],
//   戻り値: [index: 最善手の添字（合法手が無ければ空）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<std::size_t> teacher_best_index(const kadoka::shogi::Position& root, const RootChildren& children);

// {
//   責務: [sampled_child_value: 根の合法手1つを指した後、相手の応手を駒得の softmax でサンプルして評価する（確率的な1回のシミュレーション）],
//   処理: [1: 子局面が終局ならその評価を返す] [2: 相手の応手を駒得の softmax（温度1.0）で1つ選ぶ] [3: 応手の後の局面を根の手番側視点で評価する],
//   引数: [children: 根の合法手の情報] [index: 根の合法手の添字] [root_side: 根の手番] [rng: 乱数器（進む）],
//   戻り値: [value: 根の手番側視点の評価値（-1〜1）],
//   副作用: [rng を進める],
//   エラー: [index が範囲外なら std::out_of_range]
// }
double sampled_child_value(const RootChildren& children, std::size_t index, kadoka::shogi::Color root_side,
                           std::mt19937_64& rng);

// 手ごとの特徴量の個数（学習器と評価で同じ順序・同じ定義を使う）。
inline constexpr std::size_t kMoveFeatureCount = 6;

// 手ごとの特徴量: [0 駒得の増分/10] [1 駒取り] [2 打ち] [3 成り] [4 詰み] [5 前進量/8]。
using MoveFeatures = std::array<double, kMoveFeatureCount>;

// {
//   責務: [move_features: 根の合法手1つの特徴量を作る（学習の入力と、学習済み事前確率の入力に使う）],
//   処理: [1: 駒得の増分を作る] [2: 駒取り・打ち・成りを見る] [3: 詰みかを見る] [4: 前進量を作る],
//   引数: [root: 根の局面] [children: 根の合法手の情報] [index: 根の合法手の添字],
//   戻り値: [features: 特徴量],
//   副作用: [なし],
//   エラー: [index が範囲外なら std::out_of_range]
// }
MoveFeatures move_features(const kadoka::shogi::Position& root, const RootChildren& children, std::size_t index);

// {
//   責務: [softmax_priors: 点数の softmax（温度1.0）を事前確率にする（合計は1）],
//   処理: [1: 最大値を引いて指数を取る] [2: 合計で割る],
//   引数: [scores: 点数（空可）],
//   戻り値: [priors: 事前確率（scores と同じ長さ）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> softmax_priors(const std::vector<double>& scores);

// {
//   責務: [build_corpus: 固定 seed の自己対局から、実局面（合法手生成の結果）を集める],
//   処理: [1: 平手から、駒得の softmax で手を選んで進める] [2: 手数が min_ply 以上 max_ply 以下で stride ごとに局面を集める] [3: 終局・上限で打ち切る],
//   引数: [seed: 乱数seed] [count: 集める局面数の上限] [min_ply: 集め始める手数] [max_ply: 集める最大の手数] [stride: 集める間隔（手数）],
//   戻り値: [positions: 集めた局面（終局していない局面のみ）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<kadoka::shogi::Position> build_corpus(std::uint64_t seed, std::size_t count, std::uint32_t min_ply,
                                                  std::uint32_t max_ply, std::uint32_t stride);

// {
//   責務: [LinearPriorCheckpoint: 学習済みの線形 softmax 事前確率の版付きチェックポイントを保持する],
//   処理: [1: 版（version）が対応する値か確かめる（読込時）] [2: 特徴量の個数が一致するか確かめる（読込時）],
//   フィールド: [version: チェックポイントの版（現在は "v1"）] [weights: 特徴量ごとの重み] [fingerprint: 学習側が書いた内容の指紋（sha256 の16進）]
// }
struct LinearPriorCheckpoint {
    std::string version;
    std::array<double, kMoveFeatureCount> weights{};
    std::string fingerprint;
};

// {
//   責務: [load_linear_prior: 学習済み重みのテキストファイル（version / features / weight / fingerprint 行）を読み、版と特徴量数を検証する],
//   処理: [1: 行を読み、version が v1 か確かめる] [2: features が特徴量数と一致するか確かめる] [3: 全特徴量の weight が揃うか確かめる] [4: fingerprint を取り出す],
//   引数: [path: 重みファイルのパス],
//   戻り値: [checkpoint: 読み込んだチェックポイント],
//   副作用: [ファイルを読む],
//   エラー: [読めない・版違い・特徴量数違い・欠けた行・未知の行は std::runtime_error]
// }
LinearPriorCheckpoint load_linear_prior(const std::string& path);

// {
//   責務: [linear_prior_priors: 学習済み重みで根の合法手の事前確率（線形 softmax）を作る],
//   処理: [1: 各合法手の特徴量と重みの内積を点数にする] [2: softmax_priors で事前確率にする],
//   引数: [root: 根の局面] [children: 根の合法手の情報] [weights: 特徴量ごとの重み],
//   戻り値: [priors: 根の合法手ごとの事前確率（合計1）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> linear_prior_priors(const kadoka::shogi::Position& root, const RootChildren& children,
                                        const std::array<double, kMoveFeatureCount>& weights);

} // namespace kadoka::ego_guitar::shogi
