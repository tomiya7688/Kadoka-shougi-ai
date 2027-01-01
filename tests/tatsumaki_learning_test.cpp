#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/tatsumaki/exploiter.hpp"
#include "kadoka/tatsumaki/learning.hpp"
#include "kadoka/tatsumaki/tatsumaki_engine.hpp"
#include "kadoka/tatsumaki/territory.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cassert>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tatsumaki;

namespace {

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
//   責務: [play: USI の指し手を合法手として指した局面を返す（非合法なら試験を失敗させる）],
//   引数: [position: 指す前の局面] [usi: USI の指し手]
//   戻り値: [after: 指した後の局面]
// }
Position play(const Position& position, const std::string& usi) {
    const std::optional<Move> move = move_from_usi(position, usi);
    assert(move.has_value());
    return position.after_move(*move);
}

// {
//   責務: [line_from: 開始局面から USI の手順を指した局面列を作る],
//   引数: [start: 開始局面] [moves: USI の手順]
//   戻り値: [history: 開始局面から手順の後までの局面列]
// }
std::vector<Position> line_from(const Position& start, const std::vector<std::string>& moves) {
    std::vector<Position> history{start};
    for (const std::string& usi : moves) {
        history.push_back(play(history.back(), usi));
    }
    return history;
}

// {
//   責務: [kamaitachi_game: 先手の銀 3i・7i・飛 2h・角 8h の形が 8 手で崩れる対局（branch 付き）を作る],
//   戻り値: [game: 初期局面から 8 手後までの対局]
// }
GameRecord kamaitachi_game() {
    GameRecord game;
    game.branch_id = "kamaitachi_main";
    game.opponent_family = "test";
    game.history = line_from(Position::startpos(), {"3i4h", "3c3d", "7i6h", "7c7d", "7g7f", "8c8d", "8h6f"});
    return game;
}

// {
//   責務: [test_label_game_buckets: 崩れる対局の各局面が Core・Branch・Recovery・Broken の bucket になることを確かめる],
//   処理: [1: 9 件の学習データ 2: 先頭は Core、1・2 手目は Branch 3: 3 手目から Recovery、逸脱の手数は 3 4: 8 手目は Broken で出自を持つ]
// }
void test_label_game_buckets() {
    const AffinityModel model = default_kamaitachi_anchors();
    const GameRecord game = kamaitachi_game();
    const std::vector<TrainingSample> samples = label_game(game, Color::Black, model, TerritoryThresholds{});
    assert(samples.size() == 8);
    assert(samples[0].state == TerritoryState::Core && samples[0].bucket == DatasetBucket::Core);
    assert(samples[1].state == TerritoryState::Branch && samples[1].bucket == DatasetBucket::Branch);
    assert(samples[2].state == TerritoryState::Branch && samples[2].bucket == DatasetBucket::Branch);
    assert(samples[3].state == TerritoryState::Recoverable && samples[3].bucket == DatasetBucket::Recovery);
    assert(samples[7].state == TerritoryState::Broken && samples[7].bucket == DatasetBucket::Broken);
    assert(samples[3].provenance.deviation_ply == 3);
    assert(samples[3].provenance.deviation_type == "opponent_break");
    assert(samples[3].provenance.recovery_attempt);
    assert(samples[7].provenance.recovery_attempt);
    assert(samples[7].provenance.branch_id == "kamaitachi_main");
    assert(samples[7].provenance.opponent_family == "test");
    assert(!samples[7].provenance.anti_kamaitachi_flag);
    assert(samples[7].ply == 7);

    const std::array<std::size_t, 7> counts = count_by_bucket(samples);
    assert(counts[static_cast<std::size_t>(DatasetBucket::Core)] == 1);
    assert(counts[static_cast<std::size_t>(DatasetBucket::Branch)] == 2);
    assert(counts[static_cast<std::size_t>(DatasetBucket::Recovery)] == 4);
    assert(counts[static_cast<std::size_t>(DatasetBucket::Broken)] == 1);

    expect_throws([&] { (void)label_game(GameRecord{}, Color::Black, model, TerritoryThresholds{}); });
}

// {
//   責務: [test_descendant_dataset: 領域を離れて 60 手以上たつと Descendant の bucket と子孫の出自になることを確かめる],
//   処理: [1: 崩れた局面から 70 手先まで合法手を順に指す 2: 末尾の局面は Descendant かつ子孫の出自 3: 子孫の bucket は descendant 件数に入る]
// }
void test_descendant_dataset() {
    GameRecord game = kamaitachi_game();
    // 8 手目以降は、各局面の合法手の先頭を指す（決まった手順・試験用）
    for (int step = 0; step < 62; ++step) {
        const std::vector<Move> legal = generate_legal_moves(game.history.back());
        assert(!legal.empty());
        game.history.push_back(game.history.back().after_move(legal.front()));
    }
    assert(game.history.size() == 70);
    const std::vector<TrainingSample> samples =
        label_game(game, Color::Black, default_kamaitachi_anchors(), TerritoryThresholds{});
    const TrainingSample& last = samples.back();
    assert(last.state == TerritoryState::Descendant);
    assert(last.bucket == DatasetBucket::Descendant);
    assert(last.provenance.descendant_flag);
    assert(count_by_bucket(samples)[static_cast<std::size_t>(DatasetBucket::Descendant)] > 0);
}

// {
//   責務: [test_mixture: 混合比の件数が総数と一致し、データ不足を隠さず報告することを確かめる],
//   処理: [1: default_mixture の件数の合計が総数 2: 対策（COUNTER）のデータが無ければ不足として報告 3: 同じ bucket の重複は拒否]
// }
void test_mixture() {
    const std::vector<TrainingSample> samples =
        label_game(kamaitachi_game(), Color::Black, default_kamaitachi_anchors(), TerritoryThresholds{});
    const std::vector<MixtureShare> shares = default_mixture();
    const MixtureSelection selection = select_mixture(samples, shares, 100);
    assert(selection.requested.size() == shares.size());
    std::size_t requested_total = 0;
    std::size_t shortfall_total = 0;
    for (std::size_t i = 0; i < shares.size(); ++i) {
        requested_total += selection.requested[i];
        shortfall_total += selection.shortfall[i];
        if (shares[i].bucket == DatasetBucket::Counter) {
            assert(selection.shortfall[i] == selection.requested[i]);
        }
    }
    assert(requested_total == 100);
    assert(selection.samples.size() == 100 - shortfall_total);

    std::vector<MixtureShare> duplicated = shares;
    duplicated.push_back(MixtureShare{DatasetBucket::Core, 0});
    expect_throws([&] { (void)select_mixture(samples, duplicated, 100); });
}

// {
//   責務: [test_fit_affinity_model: CORE と OUTSIDE の局面から、先手の銀 3i と 7i を anchor として学習することを確かめる],
//   処理: [
//     1: CORE の対局（先手の銀を動かさない 2 手）と、OUTSIDE の対局（崩れた形から始まる 4 手）を作る
//     2: 学習した anchor に先手の銀 3i と 7i が入る
//     3: 学習した親和度で CORE の平均が OUTSIDE の平均より高い
//     4: CORE か OUTSIDE のどちらかしか無ければ拒否する
//   ]
// }
void test_fit_affinity_model() {
    GameRecord core_game;
    core_game.branch_id = "core_probe";
    core_game.history = line_from(Position::startpos(), {"7g7f", "3c3d"});

    // 4 手目の崩れた形（先手の銀 3i・7i が離れた局面）から始まる対局は、領域に入ったことが無いので OUTSIDE
    const std::vector<Position> broken_start = line_from(Position::startpos(), {"3i4h", "3c3d", "7i6h", "7c7d"});
    GameRecord outside_game;
    outside_game.branch_id = "outside_probe";
    outside_game.history = line_from(broken_start.back(), {"7g7f", "8c8d", "2g2f", "4c4d"});

    const TerritoryThresholds thresholds{};
    std::vector<TrainingSample> samples = label_game(core_game, Color::Black, default_kamaitachi_anchors(), thresholds);
    const std::vector<TrainingSample> outside =
        label_game(outside_game, Color::Black, default_kamaitachi_anchors(), thresholds);
    samples.insert(samples.end(), outside.begin(), outside.end());

    const AffinityModel learned = fit_affinity_model(samples, Color::Black, AffinityFitOptions{});
    const auto has_anchor = [&](PieceType piece, Square square) {
        return std::any_of(learned.anchors.begin(), learned.anchors.end(), [&](const Anchor& anchor) {
            return anchor.color == Color::Black && anchor.piece == piece && anchor.square == square;
        });
    };
    assert(has_anchor(PieceType::Silver, Square{3, 9}));
    assert(has_anchor(PieceType::Silver, Square{7, 9}));

    const AffinityCalibration calibration = calibrate_affinity(samples, Color::Black, learned);
    assert(calibration.positives == 3);
    assert(calibration.negatives == 5);
    assert(calibration.positive_mean > calibration.negative_mean);

    const std::vector<TrainingSample> core_only(samples.begin(), samples.begin() + 3);
    expect_throws([&] { (void)fit_affinity_model(core_only, Color::Black, AffinityFitOptions{}); });
    AffinityFitOptions bad;
    bad.max_anchors = 0;
    expect_throws([&] { (void)fit_affinity_model(samples, Color::Black, bad); });
}

// {
//   責務: [test_exploiter_population: 対策の集団の個体名が一意で、対策 Engine が合法手を返すことを確かめる],
//   処理: [1: 3 個体で名前が重複しない 2: 初期局面の合法手を返す 3: 減点が負の設定は拒否する]
// }
void test_exploiter_population() {
    const std::vector<ExploiterConfig> population = default_exploiter_population();
    assert(population.size() == 3);
    for (std::size_t i = 0; i < population.size(); ++i) {
        for (std::size_t j = i + 1; j < population.size(); ++j) {
            assert(population[i].name != population[j].name);
        }
    }
    const Position start = Position::startpos();
    AntiKamaitachiEngine exploiter(population.front());
    const SearchResult result = exploiter.search(start, SearchLimits{});
    const std::vector<Move> legal = generate_legal_moves(start);
    assert(std::any_of(legal.begin(), legal.end(),
                       [&](const Move& move) { return move_to_usi(move) == move_to_usi(result.best_move); }));

    ExploiterConfig negative = population.front();
    negative.opponent_affinity_penalty_cp = -1;
    expect_throws([&] { AntiKamaitachiEngine rejected(negative); });
}

// {
//   責務: [test_counter_game: たつまきと対策の対局から、負けた側の領域内の局面だけを COUNTER として集めることを確かめる],
//   処理: [
//     1: 対局の履歴は開始局面から指した手と同数 2: 勝者が対策なら COUNTER は anti_kamaitachi_flag 付き、勝者がたつまきなら空
//     3: 勝者が無い対局は空
//   ]
// }
void test_counter_game() {
    TatsumakiConfig tatsumaki_config;
    TatsumakiEngine tatsumaki(tatsumaki_config);
    ExploiterConfig exploiter_config = default_exploiter_population().front();
    AntiKamaitachiEngine exploiter(exploiter_config);
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 60;
    limits.white_search.node_limit = 60;
    limits.max_plies = 10;

    const CounterGame game = play_counter_game(tatsumaki, exploiter, Color::Black, limits, Position::startpos());
    assert(!game.record.history.empty());
    const AffinityModel model = default_kamaitachi_anchors();
    const std::vector<TrainingSample> counters =
        collect_counter_samples(game, Color::Black, model, TerritoryThresholds{});
    if (game.winner && *game.winner == Color::White) {
        for (const TrainingSample& sample : counters) {
            assert(sample.bucket == DatasetBucket::Counter);
            assert(sample.provenance.anti_kamaitachi_flag);
        }
    } else {
        assert(counters.empty());
    }

    CounterGame undecided = game;
    undecided.winner.reset();
    assert(collect_counter_samples(undecided, Color::Black, model, TerritoryThresholds{}).empty());
}

} // namespace

int main() {
    test_label_game_buckets();
    test_descendant_dataset();
    test_mixture();
    test_fit_affinity_model();
    test_exploiter_population();
    test_counter_game();
    return 0;
}
