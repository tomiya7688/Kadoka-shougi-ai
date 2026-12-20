#undef NDEBUG
#include "kadoka/gbm/gradient_boosting.hpp"
#include "kadoka/gbm/gradient_boosting_league.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::gbm;

namespace {

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手ならtrue]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [contains_move: 合法手の列に指定の手があるかを判定する],
//   引数: [moves: 合法手の列] [move: 探す手],
//   戻り値: [含まれればtrue]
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
//   責務: [make_parity_samples: 特徴0だけで結果が決まる合成標本を作る（対局 ID は 4 局面ごと）],
//   引数: [count: 標本数] [first_game: 最初の対局 ID]
// }
std::vector<TrainingSample> make_parity_samples(std::size_t count, std::uint64_t first_game) {
    std::vector<TrainingSample> samples;
    for (std::size_t i = 0; i < count; ++i) {
        TrainingSample sample;
        sample.features[0] = (i % 2) ? 1.0 : 0.0;
        sample.features[1] = static_cast<double>(i % 7);
        sample.label = (i % 2) ? 1.0 : 0.0;
        sample.game_id = first_game + i / 4;
        samples.push_back(sample);
    }
    return samples;
}

// {
//   責務: [make_noise_samples: 特徴と結果が無関係な乱数標本を作る（過学習の試験用）],
//   引数: [count: 標本数] [seed: 乱数の種] [first_game: 最初の対局 ID]
// }
std::vector<TrainingSample> make_noise_samples(std::size_t count, std::uint64_t seed, std::uint64_t first_game) {
    std::mt19937_64 rng(seed);
    std::vector<TrainingSample> samples;
    for (std::size_t i = 0; i < count; ++i) {
        TrainingSample sample;
        for (double& value : sample.features) {
            value = static_cast<double>(rng() % 1000) / 1000.0;
        }
        sample.label = (rng() % 2) ? 1.0 : 0.0;
        sample.game_id = first_game + i / 2;
        samples.push_back(sample);
    }
    return samples;
}

// {
//   責務: [selfplay_model: 自己生成の標本で既定設定の学習を行い、モデルを作る（試験用）],
//   戻り値: [学習済みモデル]
// }
GradientBoostingModel selfplay_model() {
    // 80 手では打ち切りの引分ばかりで目的変数が全て 0.5 になるため、512 手まで指す
    const std::vector<TrainingSample> samples = generate_selfplay_samples(3, 12, 512);
    const TrainHeldoutSplit split = split_by_game(samples, 3);
    const GradientBoostingModel model = train_gradient_boosting(split.train, split.heldout).model;
    assert(!model.trees.empty());
    return model;
}

// {
//   責務: [test_feature_extraction: 固定特徴が駒数・持ち駒・手番相対を正しく数えることを確かめる],
//   処理: [1: 平手の盤上の駒数 40 と持ち駒 0 を確かめる 2: 手番を変えても対称な平手では特徴が同じことを確かめる 3: 持ち駒が自・相手の欄に入ることを確かめる]
// }
void test_feature_extraction() {
    const Position black_to_move = Position::startpos();
    const Position white_to_move =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    const FeatureVector black_features = extract_features(black_to_move);
    const FeatureVector white_features = extract_features(white_to_move);

    double piece_total = 0.0;
    for (std::size_t i = 0; i < 28; ++i) {
        piece_total += black_features[i];
    }
    assert(piece_total == 40.0);
    for (std::size_t i = 28; i < kFeatureCount; ++i) {
        assert(black_features[i] == 0.0);
    }
    for (std::size_t i = 0; i < kFeatureCount; ++i) {
        assert(black_features[i] == white_features[i]);
    }

    const Position with_hand = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1");
    const FeatureVector hand_features = extract_features(with_hand);
    assert(hand_features[28] == 1.0); // 自分（先手）の歩の持ち駒
    assert(hand_features[29] == 0.0);
}

// {
//   責務: [test_value_perspective_sign: 終端・千日手・後継の値が視点ごとに符号反転することを確かめる],
//   処理: [1: 勝敗の視点を入れ替えて 1 - v になることを確かめる 2: 千日手の視点を確かめる 3: 後継の予測を根視点へ写す]
// }
void test_value_perspective_sign() {
    TerminalPositionResult win;
    win.status = TerminalPositionStatus::Checkmate;
    win.winner = Color::Black;
    win.loser = Color::White;
    assert(terminal_value_for(win, Color::Black) == 1.0);
    assert(terminal_value_for(win, Color::White) == 0.0);
    assert(terminal_value_for(win, Color::Black) + terminal_value_for(win, Color::White) == 1.0);

    const TerminalPositionResult none{};
    assert(terminal_value_for(none, Color::Black) == 0.5);

    assert(!repetition_value_for(RepetitionStatus::None, Color::Black).has_value());
    assert(repetition_value_for(RepetitionStatus::Draw, Color::White) == 0.5);
    assert(repetition_value_for(RepetitionStatus::BlackLosesPerpetualCheck, Color::Black) == 0.0);
    assert(repetition_value_for(RepetitionStatus::BlackLosesPerpetualCheck, Color::White) == 1.0);
    assert(repetition_value_for(RepetitionStatus::WhiteLosesPerpetualCheck, Color::White) == 0.0);

    assert(std::abs(root_value_of_successor(0.8) - 0.2) < 1e-12);
    assert(std::abs(root_value_of_successor(root_value_of_successor(0.3)) - 0.3) < 1e-12);
}

// {
//   責務: [test_residual_reduction: 木を足すと訓練・heldout の二乗誤差が下がり、木数と停止理由が整合することを確かめる],
//   処理: [1: 合成標本で既定の学習を行う 2: 誤差が学習前より小さいことを確かめる 3: 停止理由と木数の整合を確かめる]
// }
void test_residual_reduction() {
    const std::vector<TrainingSample> train = make_parity_samples(40, 1);
    const std::vector<TrainingSample> heldout = make_parity_samples(40, 100);
    const TrainResult result = train_gradient_boosting(train, heldout);
    const TrainReport& report = result.report;
    assert(report.train_mse_after < report.train_mse_before * 0.1);
    assert(report.heldout_mse_after < 0.01);
    assert(report.best_round > 0);
    assert(result.model.trees.size() == report.best_round);
    assert(report.rounds_trained <= 100);
    assert(report.stop_reason == "rounds" || report.stop_reason == "early_stop");
    assert(result.model.learning_rate == 0.05);
}

// {
//   責務: [test_early_stopping_on_noise: 特徴と無関係な標本では heldout 改善が止まり、早期停止することを確かめる],
//   処理: [1: 乱数の標本で木数上限 100・忍耐 3 の学習を行う 2: 早期停止と最良木数への切り詰めを確かめる]
// }
void test_early_stopping_on_noise() {
    const std::vector<TrainingSample> train = make_noise_samples(60, 5, 1);
    const std::vector<TrainingSample> heldout = make_noise_samples(60, 9, 1000);
    GradientBoostingTrainConfig config;
    config.min_leaf_samples = 2;
    config.early_stopping_patience = 3;
    const TrainResult result = train_gradient_boosting(train, heldout, config);
    const TrainReport& report = result.report;
    assert(report.stop_reason == "early_stop");
    assert(report.rounds_trained < 100);
    assert(result.model.trees.size() == report.best_round);
    assert(report.best_round < report.rounds_trained);
    assert(report.train_mse_after < report.train_mse_before);
    assert(report.heldout_mse_after <= report.heldout_mse_before);
}

// {
//   責務: [test_serialize_round_trip: 保存形式が学習順・η・特徴版を保ち、読み戻すと同じ予測になることを確かめる],
//   処理: [1: 学習して保存し読み戻す 2: 予測と再保存の文字列が一致することを確かめる 3: 壊れた形式を拒否することを確かめる]
// }
void test_serialize_round_trip() {
    const std::vector<TrainingSample> train = make_parity_samples(40, 1);
    const std::vector<TrainingSample> heldout = make_parity_samples(40, 100);
    const GradientBoostingModel model = train_gradient_boosting(train, heldout).model;
    const std::string text = serialize_model(model);
    const GradientBoostingModel parsed = parse_model(text);
    assert(parsed.trees.size() == model.trees.size());
    assert(parsed.learning_rate == model.learning_rate);
    assert(parsed.feature_schema_version == kFeatureSchemaVersion);
    for (const TrainingSample& sample : heldout) {
        assert(parsed.predict(sample.features) == model.predict(sample.features));
    }
    assert(serialize_model(parsed) == text);

    expect_throws([] { (void)parse_model("gbm_model v2\n"); });
    std::string wrong_count = text;
    wrong_count.replace(wrong_count.find("feature_count 42"), 16, "feature_count 41");
    expect_throws([&] { (void)parse_model(wrong_count); });
    expect_throws([] {
        (void)parse_model("gbm_model v1\nfeature_schema_version 1\nfeature_count 42\nlearning_rate 0.05\nbase 0.5\n"
                          "trees 1\ntree 1\nsplit 0 0 5 0\n");
    });
}

// {
//   責務: [test_selfplay_and_split: 自己生成は seed で再現し、対局単位の分割が対局をまたがないことを確かめる],
//   処理: [1: 同じ seed で 2 回生成して一致を確かめる 2: 標本の結果値を確かめる 3: 対局 ID の集合が train と heldout で重ならないことを確かめる]
// }
void test_selfplay_and_split() {
    const std::vector<TrainingSample> first = generate_selfplay_samples(11, 8, 512);
    const std::vector<TrainingSample> second = generate_selfplay_samples(11, 8, 512);
    assert(!first.empty());
    assert(first.size() == second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        assert(first[i].label == second[i].label);
        assert(first[i].game_id == second[i].game_id);
        assert(first[i].features == second[i].features);
        assert(first[i].label == 0.0 || first[i].label == 0.5 || first[i].label == 1.0);
    }

    const TrainHeldoutSplit split = split_by_game(first, 4);
    assert(!split.train.empty());
    assert(!split.heldout.empty());
    std::set<std::uint64_t> train_games;
    std::set<std::uint64_t> heldout_games;
    for (const TrainingSample& sample : split.train) {
        train_games.insert(sample.game_id);
    }
    for (const TrainingSample& sample : split.heldout) {
        heldout_games.insert(sample.game_id);
    }
    for (const std::uint64_t game : heldout_games) {
        assert(train_games.count(game) == 0);
    }
    expect_throws([&] { (void)split_by_game(first, 1); });
}

// {
//   責務: [test_engine_legal_and_budget: 学習済み個体が合法手を返し、node 予算と決定性を守ることを確かめる],
//   処理: [1: node_limit 10 で 2 回探索する 2: 合法性・評価数・同一結果を確かめる 3: 予算の打ち切り理由を確かめる]
// }
void test_engine_legal_and_budget() {
    GradientBoostingEngine engine(selfplay_model());
    assert(engine.name() == "pure_gradient_boosting");
    assert(engine.history_aware());

    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    SearchLimits limits;
    limits.node_limit = 10;
    const SearchResult first = engine.search(start, limits);
    const SearchResult second = engine.search(start, limits);
    assert(contains_move(legal, first.best_move));
    assert(first.nodes == 10);
    assert(first.info.find("stop=node_limit") != std::string::npos);
    assert(same_move(first.best_move, second.best_move));
    assert(first.score_cp == second.score_cp);
    assert(first.info == second.info);
}

// {
//   責務: [test_engine_matches_manual_argmax: 全合法手の根視点の値を手で求め、Engine の選択と一致することを確かめる],
//   処理: [1: 各後継の予測から 1 - 予測を求める 2: 最大（同値は先頭）の手を選ぶ 3: Engine の手と比べる]
// }
void test_engine_matches_manual_argmax() {
    const GradientBoostingModel model = selfplay_model();
    GradientBoostingEngine engine(model);
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);

    std::size_t best_index = 0;
    double best_value = -1e300;
    for (std::size_t i = 0; i < legal.size(); ++i) {
        const Position successor = start.after_move(legal[i]);
        const double value = 1.0 - model.predict(extract_features(successor));
        if (value > best_value) {
            best_value = value;
            best_index = i;
        }
    }
    const SearchResult result = engine.search(start, SearchLimits{});
    assert(result.nodes == legal.size());
    assert(result.info.find("stop=all_moves") != std::string::npos);
    assert(same_move(result.best_move, legal[best_index]));
}

// {
//   責務: [test_engine_time_limit_falls_back: 時間上限 0 では評価せず、先頭の合法手を返すことを確かめる],
//   処理: [1: time_limit を 0 にして探索する 2: nodes 0 と先頭の合法手を確かめる]
// }
void test_engine_time_limit_falls_back() {
    GradientBoostingEngine engine(selfplay_model());
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    const SearchResult result = engine.search(start, limits);
    assert(result.nodes == 0);
    assert(same_move(result.best_move, legal.front()));
    assert(result.info.find("stop=time_limit") != std::string::npos);
}

// {
//   責務: [test_cancel_api: 中断旗で評価が止まり、取り消すと再開できることを確かめる],
//   処理: [1: 旗を立てて探索し stop=cancel と合法 fallback を確かめる 2: 取り消して node 上限の探索が動くことを確かめる]
// }
void test_cancel_api() {
    GradientBoostingEngine engine(selfplay_model());
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(start, SearchLimits{});
    assert(cancelled.nodes == 0);
    assert(same_move(cancelled.best_move, legal.front()));
    assert(cancelled.info.find("stop=cancel") != std::string::npos);

    engine.clear_cancel();
    assert(!engine.cancel_requested());
    SearchLimits limits;
    limits.node_limit = 5;
    const SearchResult resumed = engine.search(start, limits);
    assert(resumed.nodes == 5);
}

// {
//   責務: [test_history_request: 履歴つき要求の検証（空・末尾不一致は拒否、一致は探索）を確かめる],
//   処理: [1: 空の履歴を拒否する 2: 末尾が局面と違う履歴を拒否する 3: 末尾が一致する履歴で探索する]
// }
void test_history_request() {
    GradientBoostingEngine engine(selfplay_model());
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    SearchLimits limits;
    limits.node_limit = 4;

    expect_throws([&] { (void)engine.search(SearchRequest{start, limits, SearchHistoryView{}}); });
    const std::vector<Position> mismatched{start.after_move(legal.front())};
    expect_throws([&] {
        (void)engine.search(SearchRequest{start, limits, SearchHistoryView{std::span<const Position>(mismatched)}});
    });
    const std::vector<Position> matched{start};
    const SearchResult result =
        engine.search(SearchRequest{start, limits, SearchHistoryView{std::span<const Position>(matched)}});
    assert(result.nodes == 4);
    assert(contains_move(legal, result.best_move));
}

// {
//   責務: [test_registry_registration: Registry ID・個体 ID の安定性と重複拒否を確かめる],
//   処理: [1: 登録して family・ID を確かめる 2: 同じモデルで ID が一致し、別モデルで変わることを確かめる 3: 重複登録を拒否する]
// }
void test_registry_registration() {
    const GradientBoostingModel model = selfplay_model();
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_gradient_boosting_participant(registry, model);
    assert(registered.family == "pure_gradient_boosting");
    assert(registered.model_id == "pure_gradient_boosting");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_gradient_boosting_participant(model).id == registered.id);

    const GradientBoostingModel baseline;
    const kadoka::best::Participant different = make_gradient_boosting_participant(baseline);
    assert(!(different.id == registered.id));
    assert(kadoka::best::validate_participant(registered).empty());

    expect_throws([&] { (void)register_gradient_boosting_participant(registry, model); });
}

// {
//   責務: [test_league_harness: ai_league の計画どおりに学習済み個体と baseline が対局し、不正手が 0 であることを確かめる],
//   処理: [1: 学習済みと木なしの baseline を登録 2: 往復 2 局を短い上限で対局 3: ログと不正手 0 を確かめる 4: 個体 1 件を拒否することを確かめる]
// }
void test_league_harness() {
    const GradientBoostingModel model = selfplay_model();
    const GradientBoostingModel baseline;
    GradientBoostingEngine trained(model);
    GradientBoostingEngine base_only(baseline);
    const std::vector<LeagueEntrant> entrants{{make_gradient_boosting_participant(model), &trained},
                                              {make_gradient_boosting_participant(baseline), &base_only}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    const LeagueRun run =
        run_gradient_boosting_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_gradient_boosting") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws([&] { (void)run_gradient_boosting_league({entrants.front()}, {}, limits, Position::startpos()); });
}

} // namespace

int main() {
    test_feature_extraction();
    test_value_perspective_sign();
    test_residual_reduction();
    test_early_stopping_on_noise();
    test_serialize_round_trip();
    test_selfplay_and_split();
    test_engine_legal_and_budget();
    test_engine_matches_manual_argmax();
    test_engine_time_limit_falls_back();
    test_cancel_api();
    test_history_request();
    test_registry_registration();
    test_league_harness();
    return 0;
}
