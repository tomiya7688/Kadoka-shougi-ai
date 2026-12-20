#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/random_forest/random_forest.hpp"
#include "kadoka/random_forest/random_forest_engine.hpp"
#include "kadoka/random_forest/random_forest_league.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::random_forest;

namespace {

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手なら true]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [contains_move: 合法手の列に指定の手があるかを判定する],
//   引数: [moves: 合法手の列] [move: 探す手],
//   戻り値: [含まれれば true]
// }
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [find_step: 盤上の駒の移動（from から to）を合法手の中から探す],
//   引数: [position: 局面] [from_file: 元の筋] [from_rank: 元の段] [to_file: 先の筋] [to_rank: 先の段],
//   戻り値: [見つかった手。無ければ例外]
// }
Move find_step(const Position& position, std::uint8_t from_file, std::uint8_t from_rank, std::uint8_t to_file,
               std::uint8_t to_rank) {
    for (const Move& move : generate_legal_moves(position)) {
        if (move.from && move.from->file == from_file && move.from->rank == from_rank && move.to.file == to_file &&
            move.to.rank == to_rank) {
            return move;
        }
    }
    throw std::logic_error("expected step is not legal in the fixture");
}

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [constant_model: 全ての局面の教師値が同じ値の1本の森を作る（符号と終端の確認用）],
//   引数: [value: 教師値],
//   戻り値: [model: 葉が1つだけの森]
// }
std::shared_ptr<const RandomForest> constant_model(double value) {
    std::vector<TrainingSample> samples;
    for (std::uint64_t game = 0; game < 4; ++game) {
        TrainingSample sample;
        sample.game_id = game;
        sample.features = extract_features(Position::startpos());
        sample.target = value;
        samples.push_back(sample);
    }
    ForestTrainOptions options;
    options.trees = 1;
    return std::make_shared<RandomForest>(train_random_forest(samples, options));
}

// {
//   責務: [threshold_samples: 全特徴が同じ値 i%10 の学習データを作る（教師は値が 5 以上で +1、未満で -1）],
//   戻り値: [samples: 対局 20 件・200 局面の学習データ]
// }
std::vector<TrainingSample> threshold_samples() {
    std::vector<TrainingSample> samples;
    for (std::size_t index = 0; index < 200; ++index) {
        TrainingSample sample;
        sample.game_id = index / 10;
        const double value = static_cast<double>(index % 10);
        sample.features.fill(value);
        sample.target = value >= 5.0 ? 1.0 : -1.0;
        samples.push_back(sample);
    }
    return samples;
}

// {
//   責務: [small_config: 試験用に小さい学習設定を作る（既定の 64 本は重いため）],
//   戻り値: [config: 4 本・深さ 6・自己対局 8 件・手数 40 の設定]
// }
RandomForestConfig small_config() {
    RandomForestConfig config;
    config.trees = 4;
    config.max_depth = 6;
    config.self_play_games = 8;
    config.self_play_max_plies = 40;
    return config;
}

// {
//   責務: [test_features: 特徴の添字（手番側・相手側の駒と持ち駒）が仕様どおりに数えられることを確かめる],
//   処理: [1: 初期局面の歩と玉の数 2: 持ち駒の手番側・相手側への割り当て 3: 手番を変えると側が入れ替わることを確かめる]
// }
void test_features() {
    const FeatureVector start = extract_features(Position::startpos());
    assert(start.size() == kFeatureCount);
    assert(start[0] == 9.0);  // 手番側の歩
    assert(start[14] == 9.0); // 相手側の歩
    assert(start[7] == 1.0);  // 手番側の玉（種類 8 → 添字 7）
    assert(start[21] == 1.0); // 相手側の玉

    const FeatureVector held = extract_features(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1"));
    assert(held[28] == 1.0); // 手番側（先手）の持ち歩
    assert(held[35] == 0.0);

    const FeatureVector flipped = extract_features(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w P 1"));
    assert(flipped[28] == 0.0);
    assert(flipped[35] == 1.0); // 手番が後手なので、先手の持ち歩は相手側
}

// {
//   責務: [test_cart_learns_threshold: 回帰木と森が分岐のしきい値を学び、平均値が符号を保つことを確かめる],
//   処理: [1: 閾値の両側で森を作る 2: 予測の平均が -1 と +1 になることを確かめる 3: 分散が 0 であることを確かめる]
// }
void test_cart_learns_threshold() {
    ForestTrainOptions options;
    options.seed = 3;
    options.trees = 8;
    options.max_depth = 3;
    options.min_leaf = 2;
    const RandomForest forest = train_random_forest(threshold_samples(), options);
    assert(forest.tree_count() == 8);

    FeatureVector low{};
    low.fill(0.0);
    FeatureVector high{};
    high.fill(9.0);
    const ForestPrediction low_prediction = forest.predict(low);
    const ForestPrediction high_prediction = forest.predict(high);
    assert(low_prediction.mean == -1.0);
    assert(high_prediction.mean == 1.0);
    assert(low_prediction.variance == 0.0);
    assert(high_prediction.variance == 0.0);
}

// {
//   責務: [test_training_determinism: 同じ seed の学習は同じ森になり、seed が違えば森も変わることを確かめる],
//   処理: [1: 同じ設定の既定学習を 2 回行い指紋を比べる 2: seed を変えて指紋が変わることを確かめる]
// }
void test_training_determinism() {
    const RandomForestConfig config = small_config();
    const TrainedRandomForest first = train_default_model(config);
    const TrainedRandomForest second = train_default_model(config);
    assert(first.forest.fingerprint() == second.forest.fingerprint());
    assert(first.forest.node_count() == second.forest.node_count());
    assert(first.heldout_samples > 0);
    assert(first.heldout_mse >= 0.0);

    RandomForestConfig other = config;
    other.seed = 2;
    const TrainedRandomForest different = train_default_model(other);
    assert(different.forest.fingerprint() != first.forest.fingerprint());
}

// {
//   責務: [test_sign_convention: 森の平均は後継の手番視点なので、根視点へ符号を反転して使うことを確かめる],
//   処理: [1: 教師値 0.5 の森で初期局面を探索し、全手の値が -500 cp になることを確かめる 2: 分散が 0 であることを確かめる]
// }
void test_sign_convention() {
    RandomForestEngine engine(small_config(), constant_model(0.5));
    const SearchResult result = engine.search(Position::startpos(), SearchLimits{});
    assert(contains_move(generate_legal_moves(Position::startpos()), result.best_move));
    assert(result.score_cp == -500);
    assert(result.nodes == generate_legal_moves(Position::startpos()).size());

    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::atomic<bool> cancel{false};
    const RandomForestOutcome outcome = run_random_forest(start, std::span<const Position>(history), SearchLimits{},
                                                          *constant_model(0.5), small_config(), cancel);
    for (const RandomForestArmStats& arm : outcome.arms) {
        assert(arm.evaluated);
        assert(arm.mean == -0.5);
        assert(arm.variance == 0.0);
    }
}

// {
//   責務: [test_terminal_mate_selected: 詰みの手は森の値に関係なく +1 として選ばれることを確かめる],
//   処理: [1: 教師値 -0.5 の森（全ての手が不利に見える）で詰み局面を探索する 2: 詰みの手が選ばれ 1000 cp になることを確かめる]
// }
void test_terminal_mate_selected() {
    // 後手玉 5a、先手金 6c・歩 5c。金を 5b へ動かすと詰み
    const Position mate_position = Position::from_sfen("4k4/9/3GP4/9/9/9/9/9/4K4 b - 1");
    RandomForestEngine engine(small_config(), constant_model(-0.5));
    const SearchResult result = engine.search(mate_position, SearchLimits{});
    // 同じ局面で詰む手は複数あり得るため、選ばれた手が詰みであることと、金の手の内訳が +1 であることを確かめる
    const TerminalPositionResult after = adjudicate_terminal_position(mate_position.after_move(result.best_move));
    assert(after.loser == Color::White);
    assert(result.score_cp == 1000);
    const Move mate = find_step(mate_position, 6, 3, 5, 2);
    const std::vector<Position> history{mate_position};
    const RandomForestOutcome outcome =
        run_random_forest(mate_position, std::span<const Position>(history), SearchLimits{}, *constant_model(-0.5),
                          small_config(), std::atomic<bool>{false});
    for (const RandomForestArmStats& arm : outcome.arms) {
        if (same_move(arm.move, mate)) {
            assert(arm.mean == 1.0);
        }
    }
}

// {
//   責務: [test_repetition_uses_core: 4 回目の千日手になる後継は Core の判定で 0 と評価されることを確かめる],
//   処理: [
//     1: 玉の往復で初期局面が 4 回出る履歴（13 局面）を作る
//     2: 教師値 0.5 の森（通常の後継は -0.5）で探索する
//     3: 千日手になる手は 0 と評価され、その手が選ばれることを確かめる
//   ]
// }
void test_repetition_uses_core() {
    std::vector<Position> history{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
    for (int cycle = 0; cycle < 3; ++cycle) {
        // 先手 5i→5h、後手 5a→5b、先手 5h→5i、後手 5b→5a の 4 手で初期局面へ戻る
        const std::uint8_t steps[4][4] = {{5, 9, 5, 8}, {5, 1, 5, 2}, {5, 8, 5, 9}, {5, 2, 5, 1}};
        for (const auto& step : steps) {
            const Position& current = history.back();
            history.push_back(current.after_move(find_step(current, step[0], step[1], step[2], step[3])));
        }
    }
    assert(history.size() == 13);
    const Position& root = history.back();

    const std::atomic<bool> cancel{false};
    const RandomForestOutcome outcome = run_random_forest(root, std::span<const Position>(history), SearchLimits{},
                                                          *constant_model(0.5), small_config(), cancel);
    const Move repeat_move = find_step(root, 5, 9, 5, 8);
    bool found = false;
    for (const RandomForestArmStats& arm : outcome.arms) {
        if (same_move(arm.move, repeat_move)) {
            found = true;
            assert(arm.mean == 0.0); // Core の千日手判定（引き分け）
        } else {
            assert(arm.mean == -0.5);
        }
    }
    assert(found);
    assert(same_move(outcome.result.best_move, repeat_move));
}

// {
//   責務: [test_budget_cancel_and_time: 評価数の上限・中断・時間切れで、合法な手と停止理由を返すことを確かめる],
//   処理: [
//     1: node_limit 1 で評価を 1 手に制限する
//     2: 中断旗が立っていれば 1 手も評価せず、先頭の合法手を返す
//     3: 時間上限 0 ならすぐに止まる
//   ]
// }
void test_budget_cancel_and_time() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const std::vector<Move> moves = generate_legal_moves(start);
    const std::shared_ptr<const RandomForest> model = constant_model(0.5);
    const RandomForestConfig config = small_config();
    const std::atomic<bool> idle{false};
    const std::atomic<bool> cancel{true};

    SearchLimits one_node;
    one_node.node_limit = 1;
    const RandomForestOutcome limited =
        run_random_forest(start, std::span<const Position>(history), one_node, *model, config, idle);
    assert(limited.stop == "node_limit");
    assert(limited.result.nodes == 1);
    assert(limited.arms.front().evaluated);
    assert(contains_move(moves, limited.result.best_move));

    const RandomForestOutcome cancelled =
        run_random_forest(start, std::span<const Position>(history), SearchLimits{}, *model, config, cancel);
    assert(cancelled.stop == "cancel");
    assert(cancelled.result.nodes == 0);
    assert(same_move(cancelled.result.best_move, moves.front()));

    SearchLimits no_time;
    no_time.time_limit = std::chrono::milliseconds(0);
    const RandomForestOutcome timed =
        run_random_forest(start, std::span<const Position>(history), no_time, *model, config, idle);
    assert(timed.stop == "time_limit");
    assert(contains_move(moves, timed.result.best_move));

    RandomForestEngine engine(config, model);
    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult stopped = engine.search(start, SearchLimits{});
    assert(contains_move(moves, stopped.best_move));
    engine.clear_cancel();
    assert(!engine.cancel_requested());
}

// {
//   責務: [test_terminal_and_rejections: 終局では指さず、不正な入力を拒否することを確かめる],
//   処理: [
//     1: 詰まされた局面で terminal を返す
//     2: 履歴の末尾が違う要求を拒否する
//     3: score_scale_cp が 0 の設定と空の学習データ・木 0 本を拒否する
//   ]
// }
void test_terminal_and_rejections() {
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    const std::vector<Position> history{mated};
    const std::atomic<bool> cancel{false};
    const RandomForestOutcome outcome = run_random_forest(mated, std::span<const Position>(history), SearchLimits{},
                                                          *constant_model(0.5), small_config(), cancel);
    assert(outcome.stop == "terminal");
    assert(outcome.result.nodes == 0);

    const Position start = Position::startpos();
    const std::vector<Position> other_history{mated};
    expect_throws([&] {
        (void)run_random_forest(start, std::span<const Position>(other_history), SearchLimits{}, *constant_model(0.5),
                                small_config(), cancel);
    });
    RandomForestConfig bad = small_config();
    bad.score_scale_cp = 0;
    expect_throws([&] { (void)RandomForestEngine(bad, constant_model(0.5)); });
    expect_throws([&] {
        (void)run_random_forest(start, std::span<const Position>(std::vector<Position>{start}), SearchLimits{},
                                *constant_model(0.5), bad, cancel);
    });
    expect_throws([&] { (void)train_random_forest({}, ForestTrainOptions{}); });
    ForestTrainOptions no_trees;
    no_trees.trees = 0;
    expect_throws([&] { (void)train_random_forest(threshold_samples(), no_trees); });
    ForestTrainOptions no_leaf;
    no_leaf.min_leaf = 0;
    expect_throws([&] { (void)train_random_forest(threshold_samples(), no_leaf); });
}

// {
//   責務: [test_default_engine_legal_and_registry: 既定の学習で作った Engine が合法手を返し、Registry に登録できることを確かめる],
//   処理: [1: 既定の学習で Engine を作り、名前と held-out の誤差を確かめる 2: 探索結果が合法手であることを確かめる 3: Registry 登録と ID の安定を確かめる]
// }
void test_default_engine_legal_and_registry() {
    RandomForestEngine engine(small_config());
    assert(engine.name() == "pure_random_forest");
    assert(engine.history_aware());
    assert(engine.heldout_mse().has_value());
    assert(engine.model().tree_count() == 4);

    const Position start = Position::startpos();
    const SearchResult result = engine.search(start, SearchLimits{});
    assert(contains_move(generate_legal_moves(start), result.best_move));
    const SearchResult again = engine.search(start, SearchLimits{});
    assert(same_move(result.best_move, again.best_move) && result.score_cp == again.score_cp);
    assert(result.info == again.info);

    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_random_forest_participant(registry);
    assert(registered.family == "pure_random_forest");
    assert(registered.model_id == "pure_random_forest");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_random_forest_participant().id == registered.id);
    assert(kadoka::best::validate_participant(registered).empty());

    RandomForestConfig other;
    other.trees = 128;
    assert(!(make_random_forest_participant(other).id == registered.id));
    expect_throws([&] { (void)register_random_forest_participant(registry); });
}

} // namespace

int main() {
    test_features();
    test_cart_learns_threshold();
    test_training_determinism();
    test_sign_convention();
    test_terminal_mate_selected();
    test_repetition_uses_core();
    test_budget_cancel_and_time();
    test_terminal_and_rejections();
    test_default_engine_legal_and_registry();
    return 0;
}
