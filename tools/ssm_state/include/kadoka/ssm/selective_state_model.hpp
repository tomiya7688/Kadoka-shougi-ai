#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::ssm {

// {
//   責務: [SelectiveStateConfig: 再帰状態の次元・入力次元・初期化seedを名前付きで指定し、引数の取り違えを防ぐ],
//   フィールド: [
//     state_dim: 再帰状態の次元 仮の値（#550）,
//     input_dim: 1手ごとの入力特徴の次元 仮の値（#550）,
//     seed: パラメータ初期化の固定seed 仮の値（#550）
//   ]
// }
struct SelectiveStateConfig {
    std::size_t state_dim = 16; // 仮の値（#550）
    std::size_t input_dim = 8;  // 仮の値（#550）
    std::uint64_t seed = 550;   // 仮の値（#550）
};

// {
//   責務: [SelectiveStateSnapshot: 再帰状態と更新回数を保存し、分岐後の復元に使う],
//   フィールド: [state: 保存時点の再帰状態] [steps: 保存時点までに受けた入力数]
// }
struct SelectiveStateSnapshot {
    std::vector<double> state;
    std::uint64_t steps = 0;
};

// {
//   責務: [SelectiveStateModel: 入力ごとに入力依存の減衰・ゲートで固定サイズの再帰状態を更新する選択的状態空間モデルの核。Policy/WDLの頭と学習は未実装（依存: #550 の学習 recipe、#315 の比較対象）],
//   処理: [1: 乱数初期化は固定seedから決定的に行う] [2: step は 1手の入力で状態を1回だけ更新する] [3: 状態は常に state_dim 個の要素のみを持つ],
//   フィールド: [
//     config_: 構築時の設定,
//     decay_w_, gate_w_, input_w_: 入力から減衰・ゲート・候補値を作る行列（行優先、state_dim x input_dim）,
//     decay_b_, gate_b_: 減衰・ゲートのバイアス,
//     state_: 固定サイズの再帰状態,
//     steps_: 受けた入力数
//   ],
//   副作用: [step と restore は状態を変更する] [コピーは値として独立した分岐（clone）になる],
//   エラー: [構築時に次元が0ならinvalid_argument] [step で入力次元が違う、または非有限値ならinvalid_argument] [restore で状態次元が違うならinvalid_argument],
//   補足: [減衰とゲートは sigmoid で (0,1) に収まるため、状態は入力に対して有界になる]
// }
class SelectiveStateModel {
  public:
    // {
    //   責務: [コンストラクタ: 設定を検査し、固定seedからパラメータを決定的に作り、状態を0で初期化する],
    //   処理: [1: 次元が0なら拒否する] [2: seedから行列とバイアスを作る] [3: 状態を0にする],
    //   引数: [config: 再帰状態と初期化の設定],
    //   戻り値: [なし],
    //   エラー: [次元が0ならinvalid_argument]
    // }
    explicit SelectiveStateModel(SelectiveStateConfig config);

    // {
    //   責務: [reset: 履歴が欠損した時に、再帰状態を初期値（0）へ戻す],
    //   処理: [1: 状態を0にする] [2: 更新回数を0にする],
    //   引数: [なし],
    //   戻り値: [なし],
    //   副作用: [状態と更新回数を変更する]
    // }
    void reset() noexcept;

    // {
    //   責務: [step: 1手の入力特徴で再帰状態を1回更新する],
    //   処理: [1: 入力次元と有限性を検査する] [2: 要素ごとに減衰・ゲート・候補値を計算する] [3: 新しい状態で置き換え、更新回数を1増やす],
    //   引数: [input: 1手の入力特徴（長さ input_dim）],
    //   戻り値: [なし],
    //   副作用: [状態と更新回数を変更する],
    //   エラー: [入力次元が違う、または非有限値を含むならinvalid_argument（状態は変更しない）]
    // }
    void step(std::span<const double> input);

    // {
    //   責務: [state: 現在の再帰状態を読み取り専用で返す],
    //   処理: [1: 内部の状態への参照を返す],
    //   引数: [なし],
    //   戻り値: [状態（長さ state_dim）],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::span<const double> state() const noexcept;

    // {
    //   責務: [steps: これまでに受けた入力数を返す],
    //   処理: [1: 更新回数を返す],
    //   引数: [なし],
    //   戻り値: [入力数],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::uint64_t steps() const noexcept;

    // {
    //   責務: [snapshot: 分岐点で後から戻せるように、現在の状態と更新回数を保存する],
    //   処理: [1: 状態と更新回数をコピーして返す],
    //   引数: [なし],
    //   戻り値: [保存した状態と更新回数],
    //   副作用: [なし]
    // }
    [[nodiscard]] SelectiveStateSnapshot snapshot() const;

    // {
    //   責務: [restore: 保存した時点の状態と更新回数へ戻す],
    //   処理: [1: 状態次元を検査する] [2: 状態と更新回数を置き換える],
    //   引数: [snapshot: snapshot() で得た保存値],
    //   戻り値: [なし],
    //   副作用: [状態と更新回数を変更する],
    //   エラー: [状態次元が違うならinvalid_argument（状態は変更しない）]
    // }
    void restore(const SelectiveStateSnapshot& snapshot);

    // {
    //   責務: [state_bytes: 再帰状態が占めるバイト数を返し、入力数に依存しない固定サイズを示す],
    //   処理: [1: state_dim に double のサイズを掛ける],
    //   引数: [なし],
    //   戻り値: [状態のバイト数],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::size_t state_bytes() const noexcept;

    // {
    //   責務: [config: 構築時の設定を読み取り専用で返す],
    //   処理: [1: 設定への参照を返す],
    //   引数: [なし],
    //   戻り値: [設定],
    //   副作用: [なし]
    // }
    [[nodiscard]] const SelectiveStateConfig& config() const noexcept;

  private:
    SelectiveStateConfig config_;
    std::vector<double> decay_w_; // 減衰の行列（行優先、state_dim x input_dim）
    std::vector<double> gate_w_;  // 入力ゲートの行列（行優先、state_dim x input_dim）
    std::vector<double> input_w_; // 候補値の行列（行優先、state_dim x input_dim）
    std::vector<double> decay_b_; // 減衰のバイアス（長さ state_dim）
    std::vector<double> gate_b_;  // 入力ゲートのバイアス（長さ state_dim）
    std::vector<double> state_;   // 固定サイズの再帰状態（長さ state_dim）
    std::uint64_t steps_ = 0;     // 受けた入力数
};

} // namespace kadoka::ssm
