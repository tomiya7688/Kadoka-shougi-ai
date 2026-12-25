#pragma once

// {
//   責務: [MuZero系の学習の単位（replay、target、unroll、損失値）の純粋ロジックを提供する。勾配計算と学習本体は含まない（Issue #221）],
//   依存: [raw_model.hpp] [標準ライブラリ]
// }

#include "kadoka/learned_world_model/raw_model.hpp"

#include <cstddef>
#include <deque>
#include <span>
#include <vector>

namespace kadoka::learned_world_model {

// {
//   責務: [TrajectoryStep: 1手分の記録を保持する],
//   フィールド: [observation: 行動前の局面の観測] [action: 指した行動の添字] [reward: 行動した側が得た即時 reward] [to_play: 行動した側の番号] [visit_counts: 探索の訪問回数（長さは policy_size）]
// }
struct TrajectoryStep {
    std::vector<double> observation;
    std::size_t action = 0;
    double reward = 0.0;
    int to_play = 0;
    std::vector<double> visit_counts;
};

// {
//   責務: [Trajectory: 1対局（1エピソード）分の記録を保持する],
//   フィールド: [steps: 開始から終局までの手の列],
//   補足: [終局まで記録した対局だけを扱う。1人または2人零和を対象にする]
// }
struct Trajectory {
    std::vector<TrajectoryStep> steps;
};

// {
//   責務: [UnrollTarget: unroll の1段分の教師値を保持する],
//   フィールド: [value: 終局までの reward の和（その局面の手番視点）] [reward: 直前の遷移の reward（段0は0で損失に使わない）] [policy: 訪問分布] [has_policy: 終局後の段は false]
// }
struct UnrollTarget {
    double value = 0.0;
    double reward = 0.0;
    std::vector<double> policy;
    bool has_policy = false;
};

// {
//   責務: [UnrollSample: 開始局面の観測、行動列、各段の教師値を保持する],
//   フィールド: [observation: 開始局面の観測] [actions: K 個の行動] [targets: K+1 個の教師値]
// }
struct UnrollSample {
    std::vector<double> observation;
    std::vector<std::size_t> actions;
    std::vector<UnrollTarget> targets;
};

// {
//   責務: [LossWeights: 損失の各項の重みを保持する],
//   フィールド: [policy: policy の交差エントロピーの重み] [value: value の二乗誤差の重み] [reward: reward の二乗誤差の重み]
// }
struct LossWeights {
    double policy = 1.0; // 仮の値（#221）。比較実験の後に見直す
    double value = 1.0;  // 仮の値（#221）。比較実験の後に見直す
    double reward = 1.0; // 仮の値（#221）。比較実験の後に見直す
};

// unroll の段数 K の既定値。仮の値（#221）。MuZero 論文の値を置き、比較実験の後に見直す
inline constexpr std::size_t kDefaultUnrollSteps = 5;

// {
//   責務: [UnrollPrediction: モデルを unroll した1段分の出力を保持する],
//   フィールド: [reward: 直前の遷移の予測 reward（段0は0）] [prediction: policy の logit と value]
// }
struct UnrollPrediction {
    double reward = 0.0;
    PredictionOutput prediction;
};

// {
//   責務: [ReplayLocation: replay 内の1局面の位置を保持する],
//   フィールド: [game: 古い順の対局の添字] [position: 対局内の局面の添字]
// }
struct ReplayLocation {
    std::size_t game = 0;
    std::size_t position = 0;
};

// {
//   責務: [ReplayBuffer: 対局単位で記録を保持し、上限を超えた古い対局を捨てる],
//   処理: [1: 追加時に記録を検証する] [2: 上限を超えたら先頭を捨てる] [3: 通し番号から局面を特定する],
//   フィールド: [shape: 検証に使う次元] [capacity: 保持する対局数の上限] [games: 古い順の対局] [position_count: 局面の総数]
// }
class ReplayBuffer {
  public:
    // {
    //   責務: [ReplayBuffer: 次元と上限を指定して空の replay を作る],
    //   引数: [shape: 次元の定義] [capacity: 対局数の上限],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [capacity が0、または shape に0の項目があれば invalid_argument]
    // }
    ReplayBuffer(RawModelShape shape, std::size_t capacity);

    // {
    //   責務: [add: 1対局を追加する],
    //   処理: [1: 記録を検証する] [2: 末尾に加える] [3: 上限を超えたら最古の対局を捨てる],
    //   引数: [trajectory: 終局までの記録],
    //   戻り値: [なし],
    //   副作用: [保持する対局が変わる],
    //   エラー: [記録が不正なら invalid_argument（replay は変わらない）]
    // }
    void add(Trajectory trajectory);

    // {
    //   責務: [game_count: 保持する対局数を返す],
    //   引数: [なし],
    //   戻り値: [count: 対局数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t game_count() const noexcept;

    // {
    //   責務: [position_count: 保持する局面の総数を返す],
    //   引数: [なし],
    //   戻り値: [count: 局面数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t position_count() const noexcept;

    // {
    //   責務: [locate: 通し番号を対局と局面の添字に変える],
    //   処理: [1: 古い対局から局面数を引いていく],
    //   引数: [index: 0 以上 position_count 未満の通し番号。一様抽出は呼び出し側が行う],
    //   戻り値: [location: 対局と局面の添字],
    //   副作用: [なし],
    //   エラー: [範囲外は invalid_argument]
    // }
    [[nodiscard]] ReplayLocation locate(std::size_t index) const;

    // {
    //   責務: [game: 指定した対局の記録を返す],
    //   引数: [index: 古い順の対局の添字],
    //   戻り値: [trajectory: 記録の参照（次の add まで有効）],
    //   副作用: [なし],
    //   エラー: [範囲外は invalid_argument]
    // }
    [[nodiscard]] const Trajectory& game(std::size_t index) const;

  private:
    RawModelShape shape_;
    std::size_t capacity_;
    std::deque<Trajectory> games_;
    std::size_t position_count_ = 0;
};

// {
//   責務: [make_unroll_sample: 開始局面から K 段の行動列と教師値を作る],
//   処理: [1: 各段の value を終局までの reward の和にする] [2: policy を訪問分布にする] [3: 終局後の段は value と reward を0、policy なしにする],
//   引数: [trajectory: 検証済みの記録] [position: 開始局面の添字] [unroll_steps: 段数 K] [absorbing_action: 終局後の段に使う行動（呼び出し側が選ぶ）],
//   戻り値: [sample: unroll の入力と教師値],
//   副作用: [なし],
//   エラー: [position が範囲外、または訪問回数の和が正でなければ invalid_argument]
// }
[[nodiscard]] UnrollSample make_unroll_sample(const Trajectory& trajectory, std::size_t position,
                                              std::size_t unroll_steps, std::size_t absorbing_action);

// {
//   責務: [unroll_model: 観測と行動列で Raw Model を展開する],
//   処理: [1: 初期推論を行う] [2: 行動ごとに再帰推論を行い、潜在状態を引き継ぐ],
//   引数: [model: 合成済みモデル] [observation: 開始局面の観測] [actions: 行動列],
//   戻り値: [predictions: 行動数+1 個の出力],
//   副作用: [なし],
//   エラー: [RawModel の検証に失敗すれば invalid_argument]
// }
[[nodiscard]] std::vector<UnrollPrediction> unroll_model(const RawModel& model, std::span<const double> observation,
                                                         std::span<const std::size_t> actions);

// {
//   責務: [unroll_loss: 予測と教師値から損失値を計算する（勾配は計算しない）],
//   処理: [1: 段ごとに value と reward の二乗誤差と policy の交差エントロピーを重み付きで足す] [2: 段0はそのまま、段1以降の和は 1/K 倍する],
//   引数: [predictions: 各段の出力] [targets: 各段の教師値] [weights: 損失の重み],
//   戻り値: [loss: 損失値],
//   副作用: [なし],
//   エラー: [段数や policy の長さの不一致、空の入力は invalid_argument]
// }
[[nodiscard]] double unroll_loss(std::span<const UnrollPrediction> predictions, std::span<const UnrollTarget> targets,
                                 const LossWeights& weights);

} // namespace kadoka::learned_world_model
