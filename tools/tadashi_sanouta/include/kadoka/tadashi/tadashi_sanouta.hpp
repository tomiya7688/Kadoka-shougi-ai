#pragma once

// {
//   責務: [タダシサノウタ v1: 合法/違法の二値フィードバックだけで指し手提案の方策を学習し、提案・評価・保存を行う],
//   依存: [kadoka_shogi_core（Position・Move・合法手生成）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::tadashi {

using shogi::Move;
using shogi::Position;

// 技法名（#318 の pure_legality_learning_v1 の名前）。
inline constexpr std::string_view kTechniqueName = "pure_legality_learning_v1";
// 行動語彙の大きさ: 盤上の移動 81*81*2（成り有無）と駒打ち 7*81。
inline constexpr std::size_t kActionCount = 81 * 81 * 2 + 7 * 81;
// 観測の駒クラス数: 空 1 + 自駒 14 種 + 相手駒 14 種。
inline constexpr std::size_t kPieceClassCount = 29;
// 観測の次元: 81 マスの駒クラス one-hot と、自分と相手の持ち駒数 14。
inline constexpr std::size_t kObservationDim = 81 * kPieceClassCount + 14;
// 行動特徴の次元（定数 1 + 移動元 81 + 移動先 81 + 移動元と移動先の組 6561 + 成り 1 + 打つ駒種 7 + 打ちフラグ 1）。
inline constexpr std::size_t kFeatureCount = 1 + 81 + 81 + 81 * 81 + 1 + 7 + 1;

// {
//   責務: [ActionFeatures: 1つの行動トークンを表す疎な特徴の番号列],
//   処理: [1: 有効な特徴番号を count 個だけ indices に並べる] [2: 各特徴の値は 1.0 とする],
//   フィールド: [indices: 特徴番号（先頭 count 個が有効）] [count: 有効な特徴番号の数]
// }
struct ActionFeatures {
    std::array<std::size_t, 5> indices{};
    std::size_t count{0};
};

// {
//   責務: [LegalityBit: 学習器が受け取る唯一の教師信号（合法か違法か）を表す型],
//   補足: [数値から暗黙に変換できないため、勝敗・駒得・評価値を報酬として渡す呼び出しはコンパイルできない]
// }
enum class LegalityBit : std::uint8_t { Illegal = 0, Legal = 1 };

// {
//   責務: [to_legality_bit: 判定器の真偽を教師信号の型へ変換する],
//   処理: [1: 真なら Legal、偽なら Illegal を返す],
//   引数: [legal: 判定器の結果],
//   戻り値: [LegalityBit],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] constexpr LegalityBit to_legality_bit(bool legal) noexcept {
    return legal ? LegalityBit::Legal : LegalityBit::Illegal;
}

// {
//   責務: [legality_reward: 教師信号から報酬を決める（合法 +1、違法 -1）],
//   処理: [1: Legal なら +1 を返す] [2: それ以外は -1 を返す],
//   引数: [bit: 提案手の合否],
//   戻り値: [reward: +1 か -1],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [勝敗・駒取り・王手・評価値は入力に含めない。引数は合否だけ]
// }
[[nodiscard]] constexpr double legality_reward(LegalityBit bit) noexcept {
    return bit == LegalityBit::Legal ? 1.0 : -1.0;
}

// {
//   責務: [same_move: 2つの指し手が同じ着手かを、移動元・移動先・打つ駒・成りの全てで判定する],
//   処理: [1: 移動元（打ちは無し）を比べる] [2: 移動先・打つ駒・成りを比べる],
//   引数: [lhs: 比較する手] [rhs: 比較する手],
//   戻り値: [同じ着手なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool same_move(const Move& lhs, const Move& rhs) noexcept;

// {
//   責務: [encode_action: 指し手を行動語彙の番号へ変換する],
//   処理: [1: 打ちは盤上の番号の後ろに駒種と移動先で並べる] [2: 移動は移動元・移動先・成りで番号を作る],
//   引数: [move: 変換する指し手],
//   戻り値: [行動語彙の番号（0 以上 kActionCount 未満）],
//   副作用: [なし],
//   エラー: [不正な升や駒種は std::invalid_argument]
// }
[[nodiscard]] std::size_t encode_action(const Move& move);

// {
//   責務: [decode_action: 行動語彙の番号を指し手へ戻す（合法かどうかは判定しない）],
//   処理: [1: 番号を盤上の移動か打ちに振り分ける] [2: 移動元・移動先・成り・打つ駒を復元する],
//   引数: [action: 行動語彙の番号],
//   戻り値: [復元した指し手],
//   副作用: [なし],
//   エラー: [範囲外の番号は std::out_of_range]
// }
[[nodiscard]] Move decode_action(std::size_t action);

// {
//   責務: [action_features: 行動語彙の番号から、方策が使う疎な特徴番号を求める],
//   処理: [1: 移動元・移動先・組・成り・打つ駒の特徴を番号で並べる],
//   引数: [action: 行動語彙の番号],
//   戻り値: [特徴番号の列],
//   副作用: [なし],
//   エラー: [範囲外の番号は std::out_of_range]
// }
[[nodiscard]] ActionFeatures action_features(std::size_t action);

// {
//   責務: [observe: 局面を、手番側から見た駒配置と持ち駒数の観測ベクトルへ変換する（移動規則・合法性は含めない）],
//   処理: [1: 各升の駒を空・自駒・相手駒の種類で one-hot にする] [2: 自分と相手の持ち駒数を正規化して並べる],
//   引数: [position: 観測する局面],
//   戻り値: [kObservationDim 次元の観測ベクトル],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [入力に合法手・違法理由・勝敗は含めない]
// }
[[nodiscard]] std::vector<double> observe(const Position& position);

// {
//   責務: [LegalityReferee: 正規の合法手判定器として、局面と指し手の合否だけを環境側から返す],
//   処理: [1: 合法手の一覧を Core の生成器で求める] [2: 提案手が一覧に含まれるかで合否を返す],
//   フィールド: [なし（状態を持たない）],
//   副作用: [なし],
//   補足: [学習器へは judge の結果（真偽）だけを渡す。legal_moves は環境と評価の側でだけ使う]
// }
class LegalityReferee {
  public:
    // {
    //   責務: [legal_moves: 局面の合法手の一覧を返す],
    //   引数: [position: 対象局面],
    //   戻り値: [合法手の列（終局なら空）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<Move> legal_moves(const Position& position) const;

    // {
    //   責務: [judge: 提案手が合法かどうかの二値を返す],
    //   引数: [position: 対象局面] [move: 提案手],
    //   戻り値: [合法なら true],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool judge(const Position& position, const Move& move) const;
};

// {
//   責務: [random_walk_position: 合法手の一様ランダムな進行で局面を作る（環境側の局面生成）],
//   処理: [1: 初期局面から指定手数だけ合法手をランダムに指す] [2: 合法手が無ければそこで止める],
//   引数: [rng: 乱数源] [plies: 指す手数] [referee: 合法手の判定器],
//   戻り値: [生成した局面],
//   副作用: [rng の状態を進める],
//   エラー: [なし]
// }
[[nodiscard]] Position random_walk_position(std::mt19937_64& rng, std::size_t plies, const LegalityReferee& referee);

// {
//   責務: [TadashiPolicy: 観測と行動特徴から行動語彙上の確率分布を作る方策（隠れ層つき双線形モデル）],
//   処理: [1: 観測を隠れ表現へ写す] [2: 行動特徴ごとの得点と特徴バイアスから各行動の logit を作る] [3: 合否の信号で方策勾配の更新を行う],
//   フィールド: [projection_: 観測から隠れ表現への重み] [feature_weights_: 隠れ表現から行動特徴得点への重み] [feature_bias_: 行動特徴のバイアス],
//   副作用: [update で重みを変える],
//   エラー: [入力の次元不一致は std::invalid_argument],
//   補足: [重みの初期値は seed から決まる。学習率と温度は呼び出し側が手で指定し、方策は自分では変えない]
// }
class TadashiPolicy {
  public:
    // 隠れ表現の次元（#318 初期値。実測後に定義する）。
    static constexpr std::size_t kHiddenDim = 16;

    // {
    //   責務: [TadashiPolicy: seed から小さな乱数で重みを初期化する],
    //   引数: [seed: 初期化の乱数 seed],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit TadashiPolicy(std::uint64_t seed);

    // {
    //   責務: [Forward: 1回の前向き計算の中間結果],
    //   フィールド: [hidden: 隠れ表現] [feature_scores: 行動特徴ごとの得点] [logits: 行動語彙ごとの logit]
    // }
    struct Forward {
        std::vector<double> hidden{};
        std::vector<double> feature_scores{};
        std::vector<double> logits{};
    };

    // {
    //   責務: [forward: 観測から全行動語彙の logit を求める],
    //   引数: [observation: observe の結果],
    //   戻り値: [中間結果を含む Forward],
    //   副作用: [なし],
    //   エラー: [観測の次元が kObservationDim でなければ std::invalid_argument]
    // }
    [[nodiscard]] Forward forward(std::span<const double> observation) const;

    // {
    //   責務: [update: 1つの提案の合否で方策勾配を1歩進める],
    //   処理: [1: 温度つき softmax の確率を求める] [2: 報酬と (one-hot - 確率) から特徴得点の勾配を作る] [3: 特徴得点・隠れ層の順に重みを更新する],
    //   引数: [observation: 提案時の観測] [action: 提案された行動語彙の番号] [bit: 提案の合否] [learning_rate: 学習率（有限で正）] [temperature: 方策の温度（有限で正）],
    //   戻り値: [],
    //   副作用: [重みを変更する],
    //   エラー: [次元・番号・温度・学習率の不正は std::invalid_argument]
    // }
    void update(std::span<const double> observation, std::size_t action, LegalityBit bit, double learning_rate,
                double temperature);

    // {
    //   責務: [set_feature_bias: 行動特徴のバイアスを手で設定する（テストと手動調整の入口）],
    //   引数: [feature: 特徴番号] [value: 設定する値（有限）],
    //   副作用: [バイアスを変更する],
    //   エラー: [範囲外の特徴番号・非有限値は std::invalid_argument]
    // }
    void set_feature_bias(std::size_t feature, double value);

    // {
    //   責務: [projection: 観測から隠れ表現への重みを返す（保存・テスト用）],
    //   戻り値: [行優先の重み（kHiddenDim × kObservationDim）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::vector<double>& projection() const noexcept {
        return projection_;
    }

    // {
    //   責務: [feature_weights: 隠れ表現から行動特徴得点への重みを返す（保存・テスト用）],
    //   戻り値: [行優先の重み（kFeatureCount × kHiddenDim）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::vector<double>& feature_weights() const noexcept {
        return feature_weights_;
    }

    // {
    //   責務: [feature_bias: 行動特徴のバイアスを返す（保存・テスト用）],
    //   戻り値: [kFeatureCount 個のバイアス],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::vector<double>& feature_bias() const noexcept {
        return feature_bias_;
    }

    // {
    //   責務: [mutable_projection: 保存の読込用に重みを書き換え可能な参照を返す],
    //   戻り値: [projection の書き換え可能な参照],
    //   副作用: [呼び出し側で値を変えると方策が変わる],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<double>& mutable_projection() noexcept {
        return projection_;
    }

    // {
    //   責務: [mutable_feature_weights: 保存の読込用に重みを書き換え可能な参照を返す],
    //   戻り値: [feature_weights の書き換え可能な参照],
    //   副作用: [呼び出し側で値を変えると方策が変わる],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<double>& mutable_feature_weights() noexcept {
        return feature_weights_;
    }

    // {
    //   責務: [mutable_feature_bias: 保存の読込用にバイアスを書き換え可能な参照を返す],
    //   戻り値: [feature_bias の書き換え可能な参照],
    //   副作用: [呼び出し側で値を変えると方策が変わる],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<double>& mutable_feature_bias() noexcept {
        return feature_bias_;
    }

  private:
    std::vector<double> projection_{};
    std::vector<double> feature_weights_{};
    std::vector<double> feature_bias_{};
};

// {
//   責務: [SelectionMode: 合法手の確率から提案を選ぶ方式],
//   補足: [Sample は確率に従って引く。Greedy は最大の logit を選ぶ（同点は番号の小さい方）]
// }
enum class SelectionMode { Sample, Greedy };

// {
//   責務: [SelectionConfig: 提案の選び方の設定],
//   フィールド: [mode: 選択方式] [temperature: softmax の温度（Sample で使う、有限で正）]
// }
struct SelectionConfig {
    SelectionMode mode = SelectionMode::Sample;
    double temperature = 1.0;
};

// {
//   責務: [select_action: 観測から行動語彙の番号を1つ選ぶ],
//   処理: [1: 前向き計算で logit を得る] [2: 選択方式に従って番号を選ぶ],
//   引数: [policy: 方策] [observation: 観測] [selection: 選び方] [rng: 乱数源（Greedy では使わない）],
//   戻り値: [行動語彙の番号],
//   副作用: [rng の状態を進める（Sample のとき）],
//   エラー: [温度が有限で正でなければ std::invalid_argument]
// }
[[nodiscard]] std::size_t select_action(const TadashiPolicy& policy, std::span<const double> observation,
                                        const SelectionConfig& selection, std::mt19937_64& rng);

// {
//   責務: [action_probabilities: 観測に対する全行動語彙の提案確率を返す],
//   処理: [1: 前向き計算で logit を得る] [2: 温度つき softmax を適用する],
//   引数: [policy: 方策] [observation: 観測] [temperature: 温度（有限で正）],
//   戻り値: [kActionCount 個の確率（総和は 1）],
//   副作用: [なし],
//   エラー: [観測の次元や温度が不正なら std::invalid_argument]
// }
[[nodiscard]] std::vector<double> action_probabilities(const TadashiPolicy& policy, std::span<const double> observation,
                                                       double temperature);

// {
//   責務: [TrainConfig: 学習の手動設定（自動では変えない）],
//   フィールド: [learning_rate: 学習率] [temperature: 学習時の方策の温度] [proposals_per_position: 1局面あたりの提案の予算]
//              [positions_per_stage: 段階ごとの局面数] [curriculum_plies: 段階ごとの局面の手数（順に進む）] [seed: 乱数 seed]
// }
struct TrainConfig {
    double learning_rate = 0.05;             // #318 初期値（実測後に手動で更新する）
    double temperature = 1.0;                // #318 初期値（実測後に手動で更新する）
    std::size_t proposals_per_position = 16; // #318 初期値（拒否予算。実測後に手動で更新する）
    std::size_t positions_per_stage = 100;   // #318 初期値（実測後に手動で更新する）
    std::vector<std::size_t> curriculum_plies{0, 4, 12}; // #318 初期値（分布の段階。局面の数だけを変える）
    std::uint64_t seed = 318;
};

// {
//   責務: [TrainStats: 学習で得た合否の件数（報酬の内訳）],
//   フィールド: [positions: 使った局面数] [steps: 更新回数] [legal_feedback: 合法の提案数] [illegal_feedback: 違法の提案数]
//   補足: [勝敗・駒取りの件数は持たない]
// }
struct TrainStats {
    std::size_t positions = 0;
    std::size_t steps = 0;
    std::size_t legal_feedback = 0;
    std::size_t illegal_feedback = 0;
};

// {
//   責務: [train: 段階的な局面分布で、提案の合否だけを報酬として方策を学習する],
//   処理: [1: 段階ごとに環境側でランダムな局面を作る] [2: 方策に提案させ判定器の合否を得る] [3: 合否の報酬で更新する] [4: 終局局面は使わない],
//   引数: [policy: 更新する方策] [referee: 合否の判定器] [config: 学習の手動設定],
//   戻り値: [学習で得た合否の件数],
//   副作用: [policy の重みを変更する]
//   エラー: [設定値が不正なら std::invalid_argument]
// }
TrainStats train(TadashiPolicy& policy, const LegalityReferee& referee, const TrainConfig& config);

// {
//   責務: [FeedbackRecord: 学習中の1回の提案と合否の記録（拒否ログを含む）],
//   フィールド: [position: 渡した局面列の番号] [action: 提案された行動語彙の番号] [bit: 合否]
// }
struct FeedbackRecord {
    std::size_t position = 0;
    std::size_t action = 0;
    LegalityBit bit = LegalityBit::Illegal;
};

// {
//   責務: [train_on_positions: 呼び出し側が用意した局面列（小さな合成局面など）で、提案の合否だけから学習する],
//   処理: [1: 合法手が無い局面は飛ばす] [2: 局面ごとに予算の回数だけ提案させる] [3: 判定器の合否で更新し記録する],
//   引数: [policy: 更新する方策] [referee: 判定器] [positions: 学習局面] [config: learning_rate・temperature・proposals_per_position・seed を使う]
//         [log: 提案の記録の追記先（不要なら nullptr）],
//   戻り値: [学習で得た合否の件数],
//   副作用: [policy の重みと log を変更する],
//   エラー: [学習率・温度が不正なら std::invalid_argument]
// }
TrainStats train_on_positions(TadashiPolicy& policy, const LegalityReferee& referee,
                              std::span<const Position> positions, const TrainConfig& config,
                              std::vector<FeedbackRecord>* log = nullptr);

// {
//   責務: [EvalConfig: 評価の手動設定],
//   フィールド: [temperature: 評価時の方策の温度] [samples_per_position: 1局面あたりのサンプル数] [prediction_threshold: 確率がこの値以上の行動を合法と予測する閾値（#318 初期値。実測後に手動で更新）]
// }
struct EvalConfig {
    double temperature = 1.0;
    std::size_t samples_per_position = 8;
    double prediction_threshold = 0.01; // #318 初期値（実測後に手動で更新する）
};

// {
//   責務: [EvalStats: 合法性の評価結果（提案の合法率と、合法の予測の精度・再現率）],
//   フィールド: [positions] [proposals] [legal_proposals] [legality_rate] [legal_total] [predicted_total] [predicted_legal]
//              [precision] [recall] [illegal_total] [illegal_rejected] [illegal_rejection_rate] [legal_mass],
//   補足: [precision と recall はマイクロ平均。0 件の分母は 0 とする。legal_mass は合法手に割り当てた確率の局面平均]
// }
struct EvalStats {
    std::size_t positions = 0;
    std::size_t proposals = 0;
    std::size_t legal_proposals = 0;
    double legality_rate = 0.0;
    std::size_t legal_total = 0;
    std::size_t predicted_total = 0;
    std::size_t predicted_legal = 0;
    double precision = 0.0;
    double recall = 0.0;
    std::size_t illegal_total = 0;
    std::size_t illegal_rejected = 0;
    double illegal_rejection_rate = 0.0;
    double legal_mass = 0.0;
};

// {
//   責務: [evaluate: 固定の局面集合で合法率・合法の precision と recall・違法の棄却率を測る],
//   処理: [1: 各局面で方策から提案を引き合法かを判定する] [2: 確率の閾値で合法と予測した行動を、真の合法手と比べる],
//   引数: [policy: 評価する方策] [referee: 判定器] [positions: 評価局面] [config: 評価の設定] [rng: 乱数源],
//   戻り値: [評価結果],
//   副作用: [rng の状態を進める],
//   エラー: [温度・閾値が不正なら std::invalid_argument]
// }
[[nodiscard]] EvalStats evaluate(const TadashiPolicy& policy, const LegalityReferee& referee,
                                 std::span<const Position> positions, const EvalConfig& config, std::mt19937_64& rng);

// {
//   責務: [LeagueMode: 対局での指し手の扱い方],
//   補足: [RawLegality は違法手を反則として記録する。SafeAdapter は再提案し、予算超過時だけ合法手で補う（補った分は別指標）]
// }
enum class LeagueMode { RawLegality, SafeAdapter };

// {
//   責務: [LeagueConfig: 対局での指し手提案の設定],
//   フィールド: [mode: 扱い方] [retry_budget: SafeAdapter で再提案できる回数（#318 初期値。実測後に手動で更新）] [selection: 選び方]
// }
struct LeagueConfig {
    LeagueMode mode = LeagueMode::RawLegality;
    std::size_t retry_budget = 2; // #318 初期値（実測後に手動で更新する）
    SelectionConfig selection{};
};

// {
//   責務: [ProposalRecord: 1回の提案の記録（telemetry）],
//   フィールド: [action: 提案された行動語彙の番号] [legal: 合法だったか]
// }
struct ProposalRecord {
    std::size_t action = 0;
    bool legal = false;
};

// {
//   責務: [MoveDecision: 1手の決定結果（指し手・反則・補った有無・提案の記録）],
//   フィールド: [move: 指した手（無ければ空）] [forfeit: 違法手による反則] [fallback_used: 合法手で補ったか] [no_legal_move: 合法手が無い終局か]
//              [telemetry: 提案の記録（順序どおり）]
// }
struct MoveDecision {
    std::optional<Move> move{};
    bool forfeit = false;
    bool fallback_used = false;
    bool no_legal_move = false;
    std::vector<ProposalRecord> telemetry{};
};

// {
//   責務: [decide_move: 方策の提案を対局の扱いに従って1手に決める],
//   処理: [1: 合法手が無ければ終局とする] [2: RawLegality は1回の提案をそのまま判定する] [3: SafeAdapter は予算内で再提案し、超過時だけ先頭の合法手で補う],
//   引数: [policy: 方策] [referee: 判定器] [position: 局面] [config: 対局の設定] [rng: 乱数源],
//   戻り値: [決定結果],
//   副作用: [rng の状態を進める],
//   エラー: [設定値が不正なら std::invalid_argument]
// }
[[nodiscard]] MoveDecision decide_move(const TadashiPolicy& policy, const LegalityReferee& referee,
                                       const Position& position, const LeagueConfig& config, std::mt19937_64& rng);

// {
//   責務: [RawStats: 提案の生の合法率（補った手は含めない）と反則・補いの件数],
//   フィールド: [proposals] [legal] [forfeits] [fallbacks]
// }
struct RawStats {
    std::size_t proposals = 0;
    std::size_t legal = 0;
    std::size_t forfeits = 0;
    std::size_t fallbacks = 0;
};

// {
//   責務: [accumulate_raw: 1手の決定を生の提案統計へ加える],
//   処理: [1: 提案の記録から件数を数える] [2: 反則と補いの有無を加える],
//   引数: [stats: 加算先] [decision: 1手の決定],
//   戻り値: [],
//   副作用: [stats を変更する],
//   エラー: [なし]
// }
void accumulate_raw(RawStats& stats, const MoveDecision& decision) noexcept;

// {
//   責務: [serialize_checkpoint: 方策の重みを検査可能な文字列へ変換する（%a で丸めなく保存）],
//   戻り値: [チェックポイントの文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string serialize_checkpoint(const TadashiPolicy& policy);

// {
//   責務: [deserialize_checkpoint: チェックポイント文字列から方策を復元する],
//   引数: [text: serialize_checkpoint の出力],
//   戻り値: [復元した方策],
//   副作用: [なし],
//   エラー: [形式・次元が合わなければ std::runtime_error]
// }
[[nodiscard]] TadashiPolicy deserialize_checkpoint(std::string_view text);

// {
//   責務: [save_checkpoint: 方策をファイルへ保存する],
//   引数: [path: 保存先] [policy: 保存する方策],
//   副作用: [ファイルを書く],
//   エラー: [書けなければ std::runtime_error]
// }
void save_checkpoint(const std::string& path, const TadashiPolicy& policy);

// {
//   責務: [load_checkpoint: ファイルから方策を読み込む],
//   引数: [path: 読込元],
//   戻り値: [読み込んだ方策],
//   副作用: [ファイルを読む],
//   エラー: [読めなければ std::runtime_error]
// }
[[nodiscard]] TadashiPolicy load_checkpoint(const std::string& path);

} // namespace kadoka::tadashi
