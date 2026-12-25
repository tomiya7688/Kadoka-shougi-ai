#include "kadoka/ai_technique/contract.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ai_technique::checked_decide;
using kadoka::ai_technique::checked_evaluate;
using kadoka::ai_technique::checked_train;
using kadoka::ai_technique::Decision;
using kadoka::ai_technique::DecisionRequest;
using kadoka::ai_technique::Experience;
using kadoka::ai_technique::ExperienceSource;
using kadoka::ai_technique::GameAdapterLike;
using kadoka::ai_technique::is_valid_technique_id;
using kadoka::ai_technique::Metrics;
using kadoka::ai_technique::Split;
using kadoka::ai_technique::StrategyLike;
using kadoka::ai_technique::TrainerLike;
using kadoka::ai_technique::TrainingConfig;
using kadoka::ai_technique::TrainReport;
using kadoka::ai_technique::validate_splits;
using kadoka::ai_technique::validate_training_config;

// {
//   責務: [expect: 失敗した契約検証を例外としてテスト失敗へ変換する]
//   引数: [condition: 成立を期待する条件] [message: 失敗理由]
//   処理: [1: 条件が偽なら例外を送出する]
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [expect_throw: 指定の例外が送出されることを確かめる]
//   引数: [fn: 呼び出す処理] [message: 例外が出なかった時の失敗理由]
//   処理: [1: fn を呼ぶ 2: Exception が出れば正常として戻る 3: 出なければ失敗を送出する]
//   戻り値: [なし]
// }
template <class Exception, class Fn> void expect_throw(Fn&& fn, const char* message) {
    try {
        fn();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [NimState: 石の数だけを持つ試験用の局面（1〜3個取るゲーム）]
// }
using NimState = int;

// {
//   責務: [CoinRowState: 値の並びを持つ試験用の局面（正の値の位置を選ぶゲーム）]
// }
using CoinRowState = std::vector<int>;

// {
//   責務: [legal_nim: 石の数から合法手（取る数）を作る]
//   引数: [stones: 残りの石の数]
//   戻り値: [1〜min(3, stones) の取る数の列]
// }
std::vector<int> legal_nim(int stones) {
    std::vector<int> moves;
    for (int take = 1; take <= 3 && take <= stones; ++take) {
        moves.push_back(take);
    }
    return moves;
}

// {
//   責務: [legal_coin_row: 値が正の位置を合法手として作る]
//   引数: [row: 値の並び]
//   戻り値: [値が正の位置の列]
// }
std::vector<std::size_t> legal_coin_row(const CoinRowState& row) {
    std::vector<std::size_t> moves;
    for (std::size_t index = 0; index < row.size(); ++index) {
        if (row[index] > 0) {
            moves.push_back(index);
        }
    }
    return moves;
}

// {
//   責務: [UniformRandom: 合法手から種に従って一様に1手を選ぶ軽量な代表手法]
//   処理: [1: 種から mt19937_64 を作る 2: 合法手の個数で剰余を取って選ぶ]
//   補足: [同じ入力と種で同じ手を返す（DecisionRequest::seed の規則）]
// }
class UniformRandom {
  public:
    // {
    //   責務: [name: 手法の識別子を返す]
    //   戻り値: [family.technique@version 形式の文字列]
    // }
    std::string name() const {
        return "test_random.uniform@v1";
    }

    // {
    //   責務: [decide: 合法手から種に従って1手を選ぶ]
    //   引数: [request: 局面、合法手、制限、種]
    //   戻り値: [選んだ手を含む Decision]
    //   補足: [合法手が空の場合は checked_decide が事前に拒否する]
    // }
    template <class State, class Move> Decision<Move> decide(const DecisionRequest<State, Move>& request) const {
        std::mt19937_64 rng(request.seed);
        const std::size_t index = static_cast<std::size_t>(rng() % request.legal_moves.size());
        Decision<Move> decision;
        decision.move = request.legal_moves[index];
        decision.nodes = 1;
        decision.info = "uniform random";
        return decision;
    }
};

// {
//   責務: [OnePly: 各合法手の評価値を1手先で比べて最大の手を選ぶ（Greedy / 1-ply）]
//   フィールド: [eval: 局面と手から評価値を返す呼び出し可能な値]
//   補足: [評価関数はゲームの Adapter が与える。同点は先に現れた手を選ぶ]
// }
template <class Eval> class OnePly {
  public:
    // {
    //   責務: [OnePly: 評価関数を受け取って構築する]
    //   引数: [eval: 局面と手から評価値を返す関数]
    // }
    explicit OnePly(Eval eval) : eval_(eval) {}

    // {
    //   責務: [name: 手法の識別子を返す]
    //   戻り値: [family.technique@version 形式の文字列]
    // }
    std::string name() const {
        return "test_greedy.one_ply@v1";
    }

    // {
    //   責務: [decide: 合法手の中で評価値が最大の手を選ぶ]
    //   引数: [request: 局面、合法手、制限、種]
    //   戻り値: [評価値が最大の手を含む Decision]
    //   処理: [1: 各合法手の評価値を求める 2: 先に現れた最大値の手を選ぶ]
    // }
    template <class State, class Move> Decision<Move> decide(const DecisionRequest<State, Move>& request) {
        Decision<Move> decision;
        bool first = true;
        for (const Move& move : request.legal_moves) {
            const double value = eval_(request.state, move);
            if (first || value > decision.score) {
                decision.move = move;
                decision.score = value;
                first = false;
            }
        }
        decision.nodes = request.legal_moves.size();
        decision.info = "one ply";
        return decision;
    }

  private:
    Eval eval_;
};

// {
//   責務: [BrokenMove: 合法手に無い手を返す不正な手法（契約違反の検出を試す）]
// }
class BrokenMove {
  public:
    std::string name() const {
        return "test_broken.move@v1";
    }

    template <class State, class Move> Decision<Move> decide(const DecisionRequest<State, Move>&) const {
        Decision<Move> decision;
        decision.move = Move{99};
        return decision;
    }
};

// {
//   責務: [BrokenConfidence: 確信度が範囲外の不正な手法]
// }
class BrokenConfidence {
  public:
    std::string name() const {
        return "test_broken.confidence@v1";
    }

    template <class State, class Move> Decision<Move> decide(const DecisionRequest<State, Move>& request) const {
        Decision<Move> decision;
        decision.move = request.legal_moves.front();
        decision.confidence = 1.5;
        return decision;
    }
};

// {
//   責務: [BrokenName: 識別子の形式が不正な手法]
// }
class BrokenName {
  public:
    std::string name() const {
        return "Broken Name";
    }

    template <class State, class Move> Decision<Move> decide(const DecisionRequest<State, Move>& request) const {
        Decision<Move> decision;
        decision.move = request.legal_moves.front();
        return decision;
    }
};

// {
//   責務: [CountingTrainer: 学習件数を数えるだけの試験用 Trainer（checkpoint は件数）]
//   フィールド: [count_: これまでに学習した経験の数]
// }
class CountingTrainer {
  public:
    // {
    //   責務: [train: 経験の件数を加算し、報告を返す]
    //   引数: [batch: 学習用の経験の列] [config: 学習の設定]
    //   戻り値: [件数と checkpoint の識別子を含む報告]
    //   副作用: [count_ を更新する]
    // }
    template <class Move> TrainReport train(std::span<const Experience<Move>> batch, const TrainingConfig& config) {
        count_ += batch.size();
        TrainReport report;
        report.samples = batch.size();
        report.steps = 1;
        report.loss = 0.5;
        report.checkpoint_id = "test_counting.trainer@v1:" + std::to_string(count_ + config.seed);
        return report;
    }

    // {
    //   責務: [evaluate: 検証用の経験の結果の平均を指標として返す]
    //   引数: [batch: 検証用の経験の列]
    //   戻り値: [mean_outcome を含む指標]
    //   補足: [outcome が無い経験は平均に入れない。全て無ければ 0]
    // }
    template <class Move> Metrics evaluate(std::span<const Experience<Move>> batch) const {
        double sum = 0.0;
        std::size_t used = 0;
        for (const auto& experience : batch) {
            if (experience.outcome.has_value()) {
                sum += *experience.outcome;
                ++used;
            }
        }
        Metrics metrics;
        metrics["mean_outcome"] = used == 0 ? 0.0 : sum / static_cast<double>(used);
        return metrics;
    }

    // {
    //   責務: [save_checkpoint: 件数を出力に書く]
    //   引数: [out: 出力先の stream]
    // }
    void save_checkpoint(std::ostream& out) const {
        out << count_;
    }

    // {
    //   責務: [load_checkpoint: 入力から件数を読み込む]
    //   引数: [in: 入力元の stream]
    // }
    void load_checkpoint(std::istream& in) {
        in >> count_;
    }

    // {
    //   責務: [count: 学習した経験の数を返す]
    //   戻り値: [これまでの経験の数]
    // }
    std::uint64_t count() const {
        return count_;
    }

  private:
    std::uint64_t count_{0};
};

// 契約の概念を満たすことをコンパイル時に確かめる
static_assert(StrategyLike<UniformRandom, NimState, int>);
static_assert(StrategyLike<UniformRandom, CoinRowState, std::size_t>);
static_assert(TrainerLike<CountingTrainer, int>);
static_assert(TrainerLike<CountingTrainer, std::size_t>);

// {
//   責務: [test_technique_id: 手法の識別子の形式を検証する]
//   処理: [1: 正しい形式が通ることを確かめる 2: 誤った形式が拒否されることを確かめる]
// }
void test_technique_id() {
    expect(is_valid_technique_id("alpha_beta.search@v1"), "valid id must pass");
    expect(is_valid_technique_id("td.lambda@2.0-rc"), "version with dot and dash must pass");
    expect(!is_valid_technique_id("alpha_beta.search"), "missing version must fail");
    expect(!is_valid_technique_id("alphabeta@v1"), "missing technique separator must fail");
    expect(!is_valid_technique_id("a.b.c@v1"), "two dots must fail");
    expect(!is_valid_technique_id("Alpha.beta@v1"), "upper case family must fail");
    expect(!is_valid_technique_id("a.b@v1@v2"), "two at signs must fail");
    expect(!is_valid_technique_id("a.b@"), "empty version must fail");
}

// {
//   責務: [test_nim_uniform_random: 1つ目のゲームで一様ランダム手法が合法手だけを選び、同じ種で再現することを検証する]
//   処理: [1: 種ごとに合法手を選ぶ 2: 同じ種で同じ手になることを確かめる 3: ゲームを終局まで進めて合法性を確かめる]
// }
void test_nim_uniform_random() {
    UniformRandom strategy;
    NimState stones = 10;
    std::uint64_t seed = 1;
    while (stones > 0) {
        const std::vector<int> legal = legal_nim(stones);
        DecisionRequest<NimState, int> request{stones, legal, {}, seed};
        const Decision<int> first = checked_decide(strategy, request);
        const Decision<int> second = checked_decide(strategy, request);
        expect(first.move == second.move, "same seed must give the same move");
        stones -= first.move;
        ++seed;
    }
    expect(stones == 0, "nim game must end at zero stones");
}

// {
//   責務: [test_nim_one_ply: 1ply 手法が評価値の最大の手を選ぶことを検証する]
//   処理: [1: 評価を取る数とする 2: 残り5個なら3を選ぶことを確かめる 3: 評価と情報が入ることを確かめる]
// }
void test_nim_one_ply() {
    OnePly strategy([](const NimState&, int take) { return static_cast<double>(take); });
    const std::vector<int> legal = legal_nim(5);
    const DecisionRequest<NimState, int> request{5, legal, {}, 0};
    const Decision<int> decision = checked_decide(strategy, request);
    expect(decision.move == 3, "one ply must pick the largest evaluated take");
    expect(decision.score == 3.0, "score must be the evaluated value");
    expect(decision.nodes == legal.size(), "nodes must count evaluated moves");
}

// {
//   責務: [test_coin_row_two_games: 別の局面型と手の型でも同じ契約が動くことを検証する]
//   処理: [1: 1ply で最大値の位置を選ぶ 2: 一様ランダムで合法手だけを選ぶ 3: 値が無い位置が選ばれないことを確かめる]
// }
void test_coin_row_two_games() {
    const CoinRowState row{0, 4, 0, 2, 7};
    const std::vector<std::size_t> legal = legal_coin_row(row);
    OnePly greedy([](const CoinRowState& state, std::size_t index) { return static_cast<double>(state[index]); });
    const DecisionRequest<CoinRowState, std::size_t> request{row, legal, {}, 3};
    expect(checked_decide(greedy, request).move == 4, "one ply must pick the largest coin value");

    UniformRandom random;
    for (std::uint64_t seed = 0; seed < 20; ++seed) {
        const DecisionRequest<CoinRowState, std::size_t> seeded{row, legal, {}, seed};
        const std::size_t move = checked_decide(random, seeded).move;
        expect(row[move] > 0, "uniform random must pick a position with a positive value");
    }
}

// {
//   責務: [test_checked_decide_rejects: checked_decide が契約違反を例外にすることを検証する]
//   処理: [1: 空の合法手 2: 非合法手 3: 範囲外の確信度 4: 不正な識別子 をそれぞれ拒否させる]
// }
void test_checked_decide_rejects() {
    const std::vector<int> legal = legal_nim(3);
    const DecisionRequest<NimState, int> request{3, legal, {}, 0};
    const std::vector<int> empty;
    const DecisionRequest<NimState, int> empty_request{3, empty, {}, 0};

    UniformRandom good;
    BrokenMove broken_move;
    BrokenConfidence broken_confidence;
    BrokenName broken_name;

    expect_throw<std::invalid_argument>([&] { checked_decide(good, empty_request); },
                                        "empty legal moves must be rejected");
    expect_throw<std::logic_error>([&] { checked_decide(broken_move, request); }, "illegal move must be rejected");
    expect_throw<std::logic_error>([&] { checked_decide(broken_confidence, request); },
                                   "confidence above 1 must be rejected");
    expect_throw<std::logic_error>([&] { checked_decide(broken_name, request); },
                                   "invalid technique name must be rejected");
}

// {
//   責務: [test_training_config: 学習の比率の検査を確かめる]
//   処理: [1: 合計 1 の比率が通ることを確かめる 2: 合計が 1 でない比率が拒否されることを確かめる]
// }
void test_training_config() {
    TrainingConfig good;
    good.self_play_ratio = 0.6;
    good.league_ratio = 0.3;
    good.external_ratio = 0.1;
    validate_training_config(good);

    TrainingConfig bad = good;
    bad.external_ratio = 0.5;
    expect_throw<std::invalid_argument>([&] { validate_training_config(bad); },
                                        "ratios that do not sum to 1 must be rejected");
}

// {
//   責務: [test_splits: 学習用と検証用の対局の分割を確かめる]
//   処理: [1: 分割された対局が通ることを確かめる 2: 同じ対局が両方に入ると拒否されることを確かめる]
// }
void test_splits() {
    std::vector<Experience<int>> batch(2);
    batch[0].game_id = "game-a";
    batch[0].split = Split::train;
    batch[1].game_id = "game-b";
    batch[1].split = Split::heldout;
    validate_splits(std::span<const Experience<int>>(batch));

    batch[1].game_id = "game-a";
    expect_throw<std::invalid_argument>([&] { validate_splits(std::span<const Experience<int>>(batch)); },
                                        "same game in train and heldout must be rejected");
}

// {
//   責務: [test_trainer_contract: Trainer の学習・評価・checkpoint の往復と分割の強制を確かめる]
//   処理: [1: 学習件数と報告を確かめる 2: 評価に heldout だけを使うことを確かめる 3: checkpoint の往復を確かめる 4: 誤った分割を拒否する]
// }
void test_trainer_contract() {
    std::vector<Experience<int>> train_batch(3);
    for (std::size_t index = 0; index < train_batch.size(); ++index) {
        train_batch[index].game_id = "train-" + std::to_string(index);
        train_batch[index].source = ExperienceSource::self_play;
        train_batch[index].split = Split::train;
    }
    TrainingConfig config;
    CountingTrainer trainer;
    const TrainReport report = checked_train(trainer, std::span<const Experience<int>>(train_batch), config);
    expect(report.samples == 3, "report must count the trained experiences");
    expect(trainer.count() == 3, "trainer must count the trained experiences");

    std::vector<Experience<int>> heldout_batch(1);
    heldout_batch[0].game_id = "heldout-0";
    heldout_batch[0].split = Split::heldout;
    heldout_batch[0].outcome = 0.25;
    const Metrics metrics = checked_evaluate(trainer, std::span<const Experience<int>>(heldout_batch));
    expect(metrics.at("mean_outcome") == 0.25, "evaluate must average outcomes");

    std::stringstream stream;
    trainer.save_checkpoint(stream);
    CountingTrainer restored;
    restored.load_checkpoint(stream);
    expect(restored.count() == 3, "checkpoint round trip must keep the count");

    expect_throw<std::invalid_argument>(
        [&] { checked_train(trainer, std::span<const Experience<int>>(heldout_batch), config); },
        "checked_train must reject heldout experiences");
    expect_throw<std::invalid_argument>(
        [&] { checked_evaluate(trainer, std::span<const Experience<int>>(train_batch)); },
        "checked_evaluate must reject train experiences");
}

// {
//   責務: [NimAdapter: Nim の局面を扱う試験用 Game Adapter（GameAdapterLike の検査用）]
// }
struct NimAdapter {
    // {
    //   責務: [legal_moves: 残りの石から合法手の列を返す]
    //   戻り値: [1〜min(3, stones) の取る数]
    // }
    std::vector<int> legal_moves(const NimState& stones) const { return legal_nim(stones); }

    // {
    //   責務: [apply: 取る数を適用した後継局面を返す（引数は変更しない）]
    // }
    NimState apply(const NimState& stones, const int& take) const { return stones - take; }

    // {
    //   責務: [outcome: 石が0なら手番側の負け（0.0）を返す。未終局は empty]
    // }
    std::optional<double> outcome(const NimState& stones) const {
        if (stones == 0) {
            return 0.0;
        }
        return std::nullopt;
    }

    // {
    //   責務: [side_to_move: Nim は1人の手番のみを持つため、常に 0 を返す]
    // }
    int side_to_move(const NimState&) const { return 0; }

    // {
    //   責務: [state_key: 石の数を文字列のキーにする]
    // }
    std::string state_key(const NimState& stones) const { return std::to_string(stones); }

    // {
    //   責務: [features: 石の数を1要素の特徴量にする]
    // }
    std::vector<double> features(const NimState& stones) const { return {static_cast<double>(stones)}; }
};

// {
//   責務: [BrokenAdapter: apply を持たない不完全な Adapter（GameAdapterLike が拒否することの検査用）]
// }
struct BrokenAdapter {
    std::vector<int> legal_moves(const NimState& stones) const { return legal_nim(stones); }
    std::optional<double> outcome(const NimState&) const { return std::nullopt; }
    int side_to_move(const NimState&) const { return 0; }
    std::string state_key(const NimState& stones) const { return std::to_string(stones); }
    std::vector<double> features(const NimState& stones) const { return {static_cast<double>(stones)}; }
};

static_assert(GameAdapterLike<NimAdapter, NimState, int>);
static_assert(!GameAdapterLike<BrokenAdapter, NimState, int>);

// {
//   責務: [test_game_adapter_contract: Nim の Adapter で合法手、後継局面、終局、特徴量を確かめる]
// }
void test_game_adapter_contract() {
    const NimAdapter adapter;
    expect(adapter.legal_moves(2) == std::vector<int>({1, 2}), "legal moves must be 1 and 2 with two stones");
    expect(adapter.apply(5, 3) == 2, "apply must return the successor state");
    expect(!adapter.outcome(3).has_value(), "unfinished state must have no outcome");
    expect(adapter.outcome(0).has_value(), "finished state must have an outcome");
    expect(adapter.state_key(7) == "7", "state key must be the stone count");
    expect(adapter.features(4) == std::vector<double>({4.0}), "features must be the stone count");
}

} // namespace

int main() {
    try {
        test_technique_id();
        test_nim_uniform_random();
        test_nim_one_ply();
        test_coin_row_two_games();
        test_checked_decide_rejects();
        test_training_config();
        test_splits();
        test_trainer_contract();
        test_game_adapter_contract();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
