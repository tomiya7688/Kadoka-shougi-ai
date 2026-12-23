#include "kadoka/ai_technique/game_adapter.hpp"
#include "kadoka/ai_technique/strategy.hpp"
#include "kadoka/ai_technique/trainer.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::ai_technique::Decision;
using kadoka::ai_technique::DecisionRequest;
using kadoka::ai_technique::Experience;
using kadoka::ai_technique::ExperienceSource;
using kadoka::ai_technique::FeatureSet;
using kadoka::ai_technique::GameAdapter;
using kadoka::ai_technique::GameContext;
using kadoka::ai_technique::Metrics;
using kadoka::ai_technique::Split;
using kadoka::ai_technique::Strategy;
using kadoka::ai_technique::Trainer;
using kadoka::ai_technique::TrainingBatch;
using kadoka::ai_technique::TrainingConfig;
using kadoka::ai_technique::TrainReport;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [expect_throw: 関数が std::invalid_argument を投げることを確かめる],
//   処理: [1: 関数を実行する] [2: invalid_argument を投げなければ失敗にする]
//   引数: [function: 実行する処理] [message: 失敗理由],
//   戻り値: []
// }
template <typename Function> void expect_throw(Function function, const std::string& message) {
    bool thrown = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, message);
}

// 検証用の小さなゲーム。石を1、2、3個ずつ取り、0個になった側が勝つ
// {
//   責務: [ToyAdapter: テスト用の Game Adapter。石の山を State とし、1から3個を取る手を合法手とする],
//   補足: [Side と Outcome は int（#208 テスト用の仮の型）]
// }
struct ToyAdapter {
    using State = int;
    using Move = int;
    using Side = int;
    using Outcome = int;

    // {
    //   責務: [legal_moves: 石の数以下の 1 から 3 を合法手として列挙する],
    //   引数: [state: 石の数],
    //   戻り値: [合法手の列]
    // }
    std::vector<Move> legal_moves(const State& state) const {
        std::vector<Move> moves{};
        for (int take = 1; take <= 3; ++take) {
            if (take <= state) {
                moves.push_back(take);
            }
        }
        return moves;
    }

    // {
    //   責務: [apply: 石を取った後継局面を返す。引数は変えない],
    //   引数: [state: 現在の石の数] [move: 取る数],
    //   戻り値: [後継局面]
    // }
    State apply(const State& state, const Move& move) const {
        return state - move;
    }

    // {
    //   責務: [outcome: 石が0なら終局とし結果 1 を返す],
    //   引数: [state: 局面],
    //   戻り値: [終局なら結果、未終局なら empty]
    // }
    std::optional<Outcome> outcome(const State& state) const {
        if (state == 0) {
            return 1;
        }
        return std::nullopt;
    }

    // {
    //   責務: [side_to_move: 手番は常に 0 とする],
    //   引数: [state: 局面],
    //   戻り値: [手番]
    // }
    Side side_to_move(const State& state) const {
        static_cast<void>(state);
        return 0;
    }

    // {
    //   責務: [state_key: 石の数を文字列にした局面キーを返す],
    //   引数: [state: 局面],
    //   戻り値: [局面キー]
    // }
    std::string state_key(const State& state) const {
        return std::to_string(state);
    }

    // {
    //   責務: [features: 石の数を1要素の特徴量として返す],
    //   引数: [state: 局面],
    //   戻り値: [特徴量と版]
    // }
    FeatureSet features(const State& state) const {
        return FeatureSet{1, {static_cast<double>(state)}};
    }
};

static_assert(GameAdapter<ToyAdapter>, "ToyAdapter must satisfy GameAdapter");

using ToyState = ToyAdapter::State;
using ToyMove = ToyAdapter::Move;
using ToyRequest = DecisionRequest<ToyState, ToyMove>;
using ToyDecision = Decision<ToyMove>;

// {
//   責務: [FirstLegalStrategy: 合法手の先頭を選ぶ軽量 Strategy],
//   補足: [Pure。checkpoint を持たない]
// }
class FirstLegalStrategy final : public Strategy<ToyState, ToyMove> {
  public:
    // {
    //   責務: [technique_id: 手法の識別子を返す],
    //   戻り値: [識別子]
    // }
    std::string technique_id() const override {
        return "test.first_legal@1";
    }

  protected:
    // {
    //   責務: [decide_impl: 合法手の先頭を選ぶ],
    //   引数: [request: 入力],
    //   戻り値: [選んだ手]
    // }
    ToyDecision decide_impl(const ToyRequest& request) override {
        return ToyDecision{request.legal_moves.front(), 0.0, std::nullopt, 0, 0, "first"};
    }
};

// {
//   責務: [LargestLegalStrategy: 合法手の最大を選ぶ軽量 Strategy],
//   補足: [Pure。checkpoint を持たない]
// }
class LargestLegalStrategy final : public Strategy<ToyState, ToyMove> {
  public:
    // {
    //   責務: [technique_id: 手法の識別子を返す],
    //   戻り値: [識別子]
    // }
    std::string technique_id() const override {
        return "test.largest_legal@1";
    }

  protected:
    // {
    //   責務: [decide_impl: 合法手の最大を選ぶ],
    //   引数: [request: 入力],
    //   戻り値: [選んだ手]
    // }
    ToyDecision decide_impl(const ToyRequest& request) override {
        ToyMove best = request.legal_moves.front();
        for (const ToyMove& move : request.legal_moves) {
            if (move > best) {
                best = move;
            }
        }
        return ToyDecision{best, 1.0, std::nullopt, 0, 0, "largest"};
    }
};

// {
//   責務: [SeededRandomStrategy: seed から決まる乱数で合法手を選ぶ軽量 Strategy],
//   補足: [同じ seed なら同じ手を返す（再現性）]
// }
class SeededRandomStrategy final : public Strategy<ToyState, ToyMove> {
  public:
    // {
    //   責務: [technique_id: 手法の識別子を返す],
    //   戻り値: [識別子]
    // }
    std::string technique_id() const override {
        return "test.seeded_random@1";
    }

  protected:
    // {
    //   責務: [decide_impl: seed から乱数を作り、合法手を一様に選ぶ],
    //   引数: [request: 入力（seed を使う）],
    //   戻り値: [選んだ手]
    // }
    ToyDecision decide_impl(const ToyRequest& request) override {
        std::mt19937_64 generator(request.seed);
        std::uniform_int_distribution<std::size_t> pick(0, request.legal_moves.size() - 1);
        return ToyDecision{request.legal_moves[pick(generator)], 2.0, std::nullopt, 0, 0, "random"};
    }
};

// {
//   責務: [BrokenStrategy: 合法手に無い手や不正な値を返す、検査の試験用の Strategy],
//   補足: [テスト専用]
// }
class BrokenStrategy final : public Strategy<ToyState, ToyMove> {
  public:
    // {
    //   責務: [BrokenStrategy: 返す値を指定して作る],
    //   引数: [move: 返す手] [score: 返す評価] [confidence: 返す確信度]
    // }
    BrokenStrategy(ToyMove move, double score, std::optional<double> confidence)
        : move_(move), score_(score), confidence_(confidence) {}

    // {
    //   責務: [technique_id: 手法の識別子を返す],
    //   戻り値: [識別子]
    // }
    std::string technique_id() const override {
        return "test.broken@1";
    }

  protected:
    // {
    //   責務: [decide_impl: 指定された値をそのまま返す],
    //   引数: [request: 入力],
    //   戻り値: [指定された決定]
    // }
    ToyDecision decide_impl(const ToyRequest& request) override {
        static_cast<void>(request);
        return ToyDecision{move_, score_, confidence_, 0, 0, "broken"};
    }

  private:
    ToyMove move_;
    double score_;
    std::optional<double> confidence_;
};

// {
//   責務: [test_strategies_are_swappable: 同じ入力で Strategy を差し替えても同じ I/F で決定できることを確かめる],
//   処理: [1: 基底ポインタの配列に3種類を入れる] [2: 各 Strategy の手と手法の識別子を確かめる]
// }
void test_strategies_are_swappable() {
    std::vector<std::unique_ptr<Strategy<ToyState, ToyMove>>> strategies{};
    strategies.push_back(std::make_unique<FirstLegalStrategy>());
    strategies.push_back(std::make_unique<LargestLegalStrategy>());
    strategies.push_back(std::make_unique<SeededRandomStrategy>());

    const ToyState state = 5;
    const ToyAdapter adapter{};
    const std::vector<ToyMove> legal = adapter.legal_moves(state);

    ToyRequest request{state};
    request.legal_moves = legal;
    request.seed = 7;

    require(strategies[0]->decide(request).move == 1, "first legal must pick the head of legal moves");
    require(strategies[1]->decide(request).move == 3, "largest legal must pick the maximum move");
    require(strategies[0]->technique_id() != strategies[1]->technique_id(), "technique ids must differ");
    require(!strategies[2]->checkpoint_id().has_value(), "pure strategy must not have a checkpoint");
}

// {
//   責務: [test_same_seed_is_reproducible: 同じ seed なら同じ手、違う seed でも合法手の中の値を返すことを確かめる],
//   処理: [1: 同じ seed で2回決定する] [2: 手が一致することを確かめる] [3: 結果が合法手であることを確かめる]
// }
void test_same_seed_is_reproducible() {
    SeededRandomStrategy strategy{};
    const ToyState state = 3;
    const ToyAdapter adapter{};
    const std::vector<ToyMove> legal = adapter.legal_moves(state);

    ToyRequest request{state};
    request.legal_moves = legal;
    request.seed = 42;

    const ToyDecision first = strategy.decide(request);
    const ToyDecision second = strategy.decide(request);
    require(first.move == second.move, "same seed must give the same move");

    request.seed = 43;
    const ToyDecision other = strategy.decide(request);
    bool is_legal = false;
    for (const ToyMove& move : legal) {
        is_legal = is_legal || move == other.move;
    }
    require(is_legal, "decision under another seed must still be legal");
}

// {
//   責務: [test_decide_rejects_invalid_input_and_output: 空の合法手と不正な決定を例外にすることを確かめる],
//   処理: [1: 合法手が空なら拒否] [2: 合法手に無い手を拒否] [3: 確信度と評価の範囲外を拒否] [4: 範囲内なら通す]
// }
void test_decide_rejects_invalid_input_and_output() {
    FirstLegalStrategy first{};
    const std::vector<ToyMove> empty{};
    ToyRequest empty_request{0};
    empty_request.legal_moves = empty;
    expect_throw([&] { static_cast<void>(first.decide(empty_request)); }, "empty legal moves must be rejected");

    const ToyAdapter adapter{};
    const ToyState state = 2;
    const std::vector<ToyMove> legal = adapter.legal_moves(state);
    ToyRequest request{state};
    request.legal_moves = legal;

    BrokenStrategy illegal_move{9, 0.0, std::nullopt};
    expect_throw([&] { static_cast<void>(illegal_move.decide(request)); },
                 "a move outside legal moves must be rejected");

    BrokenStrategy bad_confidence{1, 0.0, 1.5};
    expect_throw([&] { static_cast<void>(bad_confidence.decide(request)); }, "confidence above 1 must be rejected");

    BrokenStrategy nan_score{1, std::nan(""), std::nullopt};
    expect_throw([&] { static_cast<void>(nan_score.decide(request)); }, "non-finite score must be rejected");

    BrokenStrategy valid{2, 0.5, 0.25};
    const ToyDecision accepted = valid.decide(request);
    require(accepted.move == 2, "valid decision must be returned as is");
    require(accepted.confidence.has_value() && *accepted.confidence == 0.25, "valid confidence must be kept");
}

// {
//   責務: [test_reset_game_and_checkpoint_defaults: 既定の reset_game と checkpoint_id を確かめる],
//   処理: [1: reset_game が例外を投げないことを確かめる] [2: checkpoint_id が empty であることを確かめる]
// }
void test_reset_game_and_checkpoint_defaults() {
    LargestLegalStrategy strategy{};
    strategy.reset_game(GameContext{"game-1"});
    require(!strategy.checkpoint_id().has_value(), "default checkpoint id must be empty");
}

// 学習の試験用の Trainer。学習と検証の件数だけを数える
// {
//   責務: [CountingTrainer: 件数だけを数える試験用の Trainer],
//   補足: [checkpoint の保存と復元は #208 の範囲外のため、試験では使わない]
// }
class CountingTrainer final : public Trainer<Experience<int, int, int>> {
  public:
    using Item = Experience<int, int, int>;

    // {
    //   責務: [train: 学習に渡された件数を報告する],
    //   引数: [batch: 学習用の経験] [config: 学習の設定],
    //   戻り値: [件数と checkpoint の識別子]
    // }
    TrainReport train(const TrainingBatch<Item>& batch, const TrainingConfig& config) override {
        static_cast<void>(config);
        trained_ = batch.items.size();
        return TrainReport{trained_, "counting-1"};
    }

    // {
    //   責務: [evaluate: 検証用の件数を指標として返す],
    //   引数: [heldout: 検証用の経験],
    //   戻り値: [指標]
    // }
    Metrics evaluate(const TrainingBatch<Item>& heldout) const override {
        return Metrics{{"heldout_count", static_cast<double>(heldout.items.size())}};
    }

    // {
    //   責務: [save_checkpoint: 試験では保存しない。保存は #208 の範囲外],
    //   引数: [path: 保存先]
    // }
    void save_checkpoint(const std::filesystem::path& path) const override {
        static_cast<void>(path);
        throw std::logic_error("save_checkpoint is out of scope for #208");
    }

    // {
    //   責務: [load_checkpoint: 試験では復元しない。復元は #208 の範囲外],
    //   引数: [path: 読み込み元]
    // }
    void load_checkpoint(const std::filesystem::path& path) override {
        static_cast<void>(path);
        throw std::logic_error("load_checkpoint is out of scope for #208");
    }

  private:
    std::uint64_t trained_{0};
};

// {
//   責務: [test_trainer_contract: Trainer の学習と検証の I/F、および対局単位の分割規則を確かめる],
//   処理: [1: 学習の件数を確かめる] [2: 検証の指標を確かめる] [3: 同じ対局が train と heldout にあれば拒否する]
// }
void test_trainer_contract() {
    std::vector<Experience<int, int, int>> train_items{};
    train_items.push_back(Experience<int, int, int>{"game-1", 1, "1", 0, 1, std::nullopt, ExperienceSource::SelfPlay,
                                                    std::nullopt, Split::Train});
    train_items.push_back(
        Experience<int, int, int>{"game-2", 1, "2", 0, 2, 1, ExperienceSource::League, 1500.0, Split::Train});
    std::vector<Experience<int, int, int>> heldout_items{};
    heldout_items.push_back(
        Experience<int, int, int>{"game-3", 1, "3", 0, 3, 1, ExperienceSource::External, std::nullopt, Split::Heldout});

    CountingTrainer trainer{};
    const TrainingBatch<Experience<int, int, int>> train{train_items};
    const TrainingBatch<Experience<int, int, int>> heldout{heldout_items};
    const TrainReport report = trainer.train(train, TrainingConfig{});
    require(report.samples == 2, "train must report the number of samples used");
    require(report.checkpoint_id == "counting-1", "train must report the checkpoint id");

    const Metrics metrics = trainer.evaluate(heldout);
    require(metrics.at("heldout_count") == 1.0, "evaluate must report the heldout count");

    require(!trainer.evaluate(heldout).empty(), "evaluate must report at least one metric");

    kadoka::ai_technique::require_game_disjoint(train, heldout);

    std::vector<Experience<int, int, int>> leaked{};
    leaked.push_back(
        Experience<int, int, int>{"game-1", 2, "4", 0, 1, 1, ExperienceSource::SelfPlay, std::nullopt, Split::Heldout});
    const TrainingBatch<Experience<int, int, int>> leaked_batch{leaked};
    expect_throw([&] { kadoka::ai_technique::require_game_disjoint(train, leaked_batch); },
                 "a game shared by train and heldout must be rejected");
}

} // namespace

int main() {
    try {
        test_strategies_are_swappable();
        test_same_seed_is_reproducible();
        test_decide_rejects_invalid_input_and_output();
        test_reset_game_and_checkpoint_defaults();
        test_trainer_contract();
    } catch (const std::exception& error) {
        std::cerr << "ai_technique_contract_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
