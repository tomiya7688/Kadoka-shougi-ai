#undef NDEBUG
#include "kadoka/ant_colony/ant_colony.hpp"
#include "kadoka/movegen.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::ant_colony;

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
//   責務: [test_layout_is_bijection: 合法手と餌 food_id が 1 対 1 で、餌同士が離れていることを検査する],
//   処理: [全合法手の餌を作り、food_id と手の対応、座標の範囲、最小間隔を確かめる]
// }
void test_layout_is_bijection() {
    const std::vector<Move> moves = generate_legal_moves(Position::startpos());
    const std::vector<FoodSite> sites = layout_foods(moves);
    assert(sites.size() == moves.size());
    for (std::size_t index = 0; index < sites.size(); ++index) {
        assert(sites[index].food_id == index);
        assert(same_move(sites[index].move, moves[index]));
        assert(sites[index].x >= 0.01 && sites[index].x <= 0.99);
        assert(sites[index].y >= 0.01 && sites[index].y <= 0.99);
    }
    // 異なる餌が重ならない（最小間隔は輪の半径 0.03 に従う）
    for (std::size_t lhs = 0; lhs < sites.size(); ++lhs) {
        for (std::size_t rhs = lhs + 1; rhs < sites.size(); ++rhs) {
            const double dx = sites[lhs].x - sites[rhs].x;
            const double dy = sites[lhs].y - sites[rhs].y;
            assert(std::sqrt(dx * dx + dy * dy) >= 0.02);
        }
    }
}

// {
//   責務: [test_select_food_rules: 同点は添字の小さい餌、空は 0 を選ぶことを検査する],
//   処理: [件数の並びを与えて select_food の結果を確かめる]
// }
void test_select_food_rules() {
    assert(select_food({}) == 0);
    assert(select_food({1, 3, 3, 2}) == 1);
    assert(select_food({0, 0, 0}) == 0);
    assert(select_food({2, 5, 1}) == 1);
}

// {
//   責務: [test_genome_text_round_trip: 遺伝子の書き出しと読込が往復で一致し、hash が安定することを検査する],
//   処理: [既定値を書き出して読み直し、各項目と hash を比べる。不正な入力を拒否する]
// }
void test_genome_text_round_trip() {
    const ColonyGenome defaults{};
    const std::string text = serialize_genome(defaults);
    const ColonyGenome parsed = parse_genome(text);
    assert(serialize_genome(parsed) == text);
    assert(genome_hash(parsed) == genome_hash(defaults));
    assert(genome_hash(defaults).size() == 16);

    bool rejected = false;
    try {
        static_cast<void>(parse_genome(text + "unknown=1\n"));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    rejected = false;
    try {
        static_cast<void>(parse_genome("speed=0.01\n"));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    // 範囲外の値は読込時に範囲内へ丸める
    ColonyGenome wide{};
    wide.speed = 5.0;
    wide.exploration = -1.0;
    const ColonyGenome clamped = clamp_genome(wide);
    assert(clamped.speed == 0.05);
    assert(clamped.exploration == 0.0);
}

// {
//   責務: [test_default_run_is_deterministic: 同じ局面・予算・seed なら同じ手と件数を返し、合法手を指すことを検査する],
//   処理: [同じ設定で 2 回探索し、結果を比べる。件数の合計は個体数を超えない]
// }
void test_default_run_is_deterministic() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    const AntColonyConfig config{};
    const std::atomic<bool> cancel{false};
    const AntColonyOutcome first = run_ant_colony(start, SearchLimits{}, config, cancel);
    const AntColonyOutcome second = run_ant_colony(start, SearchLimits{}, config, cancel);
    assert(contains_move(moves, first.result.best_move));
    assert(same_move(first.result.best_move, second.result.best_move));
    assert(first.food_counts == second.food_counts);
    assert(first.stop == "node_limit");
    assert(first.ticks_run == config.ticks);
    assert(first.food_counts.size() == moves.size());
    std::uint64_t total = 0;
    for (const std::uint32_t count : first.food_counts) {
        total += count;
    }
    // 1 匹は最大 1 つの餌にだけ数えられる（重複排除）
    assert(total <= config.ant_count);
    assert(first.result.info.find("pure_ant_colony stop=node_limit") == 0);
}

// {
//   責務: [test_ants_gather_at_food: 十分な tick の後にアリが餌へ集まり、件数が 0 でないことを検査する],
//   処理: [感覚範囲を広げ、tick を増やして探索し、いずれかの餌に件数が立つことを確かめる]
// }
void test_ants_gather_at_food() {
    AntColonyConfig config{};
    config.ticks = 1500;
    config.genome.sensing_radius = 0.4;
    const std::atomic<bool> cancel{false};
    const AntColonyOutcome outcome = run_ant_colony(Position::startpos(), SearchLimits{}, config, cancel);
    std::uint64_t total = 0;
    for (const std::uint32_t count : outcome.food_counts) {
        total += count;
    }
    assert(total > 0);
}

// {
//   責務: [test_zero_ticks_returns_first_move: 時間が 0 tick の探索は全件数 0 として先頭の合法手を返すことを検査する],
//   処理: [node_limit を 0 にして探索し、停止理由と先頭の手を確かめる。中断旗も同じ扱いになることを確かめる]
// }
void test_zero_ticks_returns_first_move() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    const std::atomic<bool> idle{false};
    SearchLimits limits{};
    limits.node_limit = 0;
    const AntColonyOutcome none = run_ant_colony(start, limits, AntColonyConfig{}, idle);
    assert(none.ticks_run == 0);
    assert(same_move(none.result.best_move, moves[0]));

    const std::atomic<bool> cancelled{true};
    const AntColonyOutcome cancel = run_ant_colony(start, SearchLimits{}, AntColonyConfig{}, cancelled);
    assert(cancel.stop == "cancel");
    assert(cancel.ticks_run == 0);
    assert(same_move(cancel.result.best_move, moves[0]));
}

// {
//   責務: [test_engine_wraps_run: Engine の名前と探索結果が本体と一致し、中断の旗を扱えることを検査する],
//   処理: [Engine を作り、名前、探索、中断要求と取消を確かめる]
// }
void test_engine_wraps_run() {
    AntColonyEngine engine(AntColonyConfig{});
    assert(engine.name() == "pure_ant_colony");
    const SearchResult result = engine.search(Position::startpos(), SearchLimits{});
    assert(contains_move(generate_legal_moves(Position::startpos()), result.best_move));
    engine.request_cancel();
    const SearchResult cancelled = engine.search(Position::startpos(), SearchLimits{});
    assert(cancelled.info.find("stop=cancel") != std::string::npos);
    engine.clear_cancel();
    assert(!engine.cancel_requested());
}

// {
//   責務: [test_invalid_config_rejected: 範囲外の設定を例外で拒否することを検査する],
//   処理: [ant_count・ticks・count_radius・score_scale_cp をそれぞれ不正にして例外を確かめる]
// }
void test_invalid_config_rejected() {
    const std::atomic<bool> cancel{false};
    const Position start = Position::startpos();
    AntColonyConfig config{};
    config.ant_count = 0;
    bool rejected = false;
    try {
        static_cast<void>(run_ant_colony(start, SearchLimits{}, config, cancel));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    config = AntColonyConfig{};
    config.ticks = 0;
    rejected = false;
    try {
        static_cast<void>(run_ant_colony(start, SearchLimits{}, config, cancel));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    config = AntColonyConfig{};
    config.count_radius = 0.0;
    rejected = false;
    try {
        static_cast<void>(run_ant_colony(start, SearchLimits{}, config, cancel));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    config = AntColonyConfig{};
    config.score_scale_cp = 0;
    rejected = false;
    try {
        AntColonyEngine engine(config);
        (void)engine;
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [test_reproduction_is_explicit_and_bounded: 世代交代の 1 回分が seed で決まり、範囲と親の記録を守ることを検査する],
//   処理: [同じ入力で 2 回作って一致を確かめ、子の値が範囲内で親の hash を持つことを確かめる。不正な strength を拒否する]
// }
void test_reproduction_is_explicit_and_bounded() {
    ColonySnapshot parent_a;
    parent_a.generation = 0;
    parent_a.genome = ColonyGenome{};
    parent_a.genome_hash = genome_hash(parent_a.genome);
    ColonySnapshot parent_b = parent_a;
    parent_b.genome.speed = 0.03;
    parent_b.genome_hash = genome_hash(parent_b.genome);

    const ColonySnapshot first = reproduce_child(parent_a, parent_b, 1, 7, 0.1);
    const ColonySnapshot second = reproduce_child(parent_a, parent_b, 1, 7, 0.1);
    assert(first.genome_hash == second.genome_hash);
    assert(first.generation == 1);
    assert(first.parent_hashes.size() == 2);
    assert(first.parent_hashes[0] == parent_a.genome_hash);
    assert(first.parent_hashes[1] == parent_b.genome_hash);
    assert(first.genome.speed >= 0.001 && first.genome.speed <= 0.05);
    assert(first.genome.exploration >= 0.0 && first.genome.exploration <= 1.5);
    assert(first.genome_hash == genome_hash(first.genome));

    bool rejected = false;
    try {
        static_cast<void>(reproduce_child(parent_a, parent_b, 1, 7, 1.5));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [test_seed_robustness_counts: seed を変えた一致度の集計が件数と整合し、空の seed を拒否することを検査する],
//   処理: [3 つの seed で小さい tick の探索を行い、一致数と平均・分散の関係、空の入力の拒否を確かめる]
// }
void test_seed_robustness_counts() {
    AntColonyConfig config{};
    config.ticks = 60;
    const std::atomic<bool> cancel{false};
    const SeedRobustness robustness =
        measure_seed_robustness(Position::startpos(), SearchLimits{}, config, {1, 2, 3}, cancel);
    assert(robustness.seed_count == 3);
    assert(robustness.majority_count >= 1 && robustness.majority_count <= 3);
    assert(robustness.agreement >= 1.0 / 3.0 - 1e-12 && robustness.agreement <= 1.0);
    assert(robustness.winning_count_variance >= 0.0);
    assert(robustness.winning_count_mean >= 0.0);
    // 同じ seed を並べれば、全 seed が同じ選択になる
    const SeedRobustness same = measure_seed_robustness(Position::startpos(), SearchLimits{}, config, {7, 7}, cancel);
    assert(same.majority_count == 2);
    assert(std::fabs(same.agreement - 1.0) < 1e-12);
    assert(std::fabs(same.winning_count_variance) < 1e-12);
    bool rejected = false;
    try {
        (void)measure_seed_robustness(Position::startpos(), SearchLimits{}, config, {}, cancel);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

} // namespace

int main() {
    test_layout_is_bijection();
    test_select_food_rules();
    test_genome_text_round_trip();
    test_default_run_is_deterministic();
    test_ants_gather_at_food();
    test_zero_ticks_returns_first_move();
    test_engine_wraps_run();
    test_invalid_config_rejected();
    test_reproduction_is_explicit_and_bounded();
    test_seed_robustness_counts();
    return 0;
}
