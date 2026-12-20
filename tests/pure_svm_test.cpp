#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/svm/pure_svm_engine.hpp"
#include "kadoka/svm/svm_league.hpp"
#include "kadoka/svm/svm_model.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::svm;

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
//   責務: [small_config: 試験を速くするための小さな自己生成設定を作る],
//   戻り値: [config: 6対局・うち4局を訓練に使う設定]
// }
SvmTrainConfig small_config() {
    SvmTrainConfig config;
    config.games = 6;
    config.train_games = 4;
    config.max_plies = 12;
    return config;
}

// {
//   責務: [line_rows: 線形に決まる合成データを作る（箱制約に収まる規模）],
//   戻り値: [rows: 特徴量・教師値（cp）・対局ID]
// }
SvrDataset line_rows() {
    SvrDataset rows;
    for (std::size_t row = 0; row < 40; ++row) {
        std::vector<double> features(kSvmFeatureCount, 0.0);
        features[0] = static_cast<double>(row % 7);
        features[3] = static_cast<double>(row % 5);
        rows.features.push_back(features);
        // 教師値は target_scale 100 cp で 1 単位（f0 - f3/2 + 3）になる線形関係
        rows.targets_cp.push_back(100.0 * (features[0] - 0.5 * features[3] + 3.0));
        rows.game_ids.push_back(row);
    }
    return rows;
}

// {
//   責務: [test_feature_layout: 初期局面の固定特徴量の並びと値を確かめる],
//   処理: [1: 次元を確かめる] [2: 手番側の歩と相手側の歩の枚数を確かめる] [3: 玉の筋と段を確かめる]
// }
void test_feature_layout() {
    const std::vector<double> features = board_features(Position::startpos());
    assert(features.size() == kSvmFeatureCount);
    assert(features[0] == 9.0);  // 手番側（先手）の盤上の歩
    assert(features[7] == 9.0);  // 相手側（後手）の盤上の歩
    assert(features[40] == 5.0); // 手番側の玉の筋
    assert(features[41] == 9.0); // 手番側の玉の段
    assert(features[42] == 5.0); // 相手側の玉の筋
    assert(features[43] == 1.0); // 相手側の玉の段
}

// {
//   責務: [test_hand_perspective: 持ち駒が手番側と相手側に正しく分かれることを確かめる],
//   処理: [1: 先手番で先手の持ち駒の歩が手番側に入る] [2: 同じ持ち駒で後手番にすると相手側に入る]
// }
void test_hand_perspective() {
    const Position black_to_move =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1");
    const Position white_to_move =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w P 1");
    const std::vector<double> own_black = board_features(black_to_move);
    const std::vector<double> own_white = board_features(white_to_move);
    assert(own_black[14] == 1.0 && own_black[21] == 0.0); // 先手番: 持ち駒の歩は手番側
    assert(own_white[14] == 0.0 && own_white[21] == 1.0); // 後手番: 同じ持ち駒は相手側
}

// {
//   責務: [test_linear_svr_fit: 線形に決まる合成データを線形SVRが近似し、学習が決定的であることを確かめる],
//   処理: [1: 線形カーネルで学習する] [2: 平均絶対誤差が教師値の尺度の小さい割合に収まるか確かめる] [3: 同じ入力で同じ重みになるか確かめる]
// }
void test_linear_svr_fit() {
    SvrOptions options;
    options.kernel = SvmKernel::Linear;
    const SvrTrainResult first = train_svr(line_rows(), options, 100.0);
    const SvrTrainResult second = train_svr(line_rows(), options, 100.0);
    assert(first.model.kernel == SvmKernel::Linear);
    assert(first.model.weights.size() == kSvmFeatureCount);
    assert(first.model.weights == second.model.weights && first.model.bias == second.model.bias);

    const SvrDataset rows = line_rows();
    double total = 0.0;
    for (std::size_t row = 0; row < rows.features.size(); ++row) {
        total += std::abs(predict_value_cp(first.model, rows.features[row]) - rows.targets_cp[row]);
    }
    const double mean_error = total / static_cast<double>(rows.features.size());
    assert(std::isfinite(mean_error));
    assert(mean_error < 30.0); // 暫定の合格線（100 cp の尺度で 0.3 単位以内）#479
}

// {
//   責務: [test_rbf_svr_fit: 非線形な合成データをRBFのSVRが近似し、サポートベクターの数が記録されることを確かめる],
//   処理: [1: RBFカーネルで学習する] [2: 平均絶対誤差を確かめる] [3: サポートベクターの数と係数の数が一致するか確かめる]
// }
void test_rbf_svr_fit() {
    SvrDataset rows;
    for (std::size_t row = 0; row < 40; ++row) {
        std::vector<double> features(kSvmFeatureCount, 0.0);
        features[1] = static_cast<double>(row % 9) - 4.0;
        rows.features.push_back(features);
        rows.targets_cp.push_back(100.0 * (features[1] * features[1] / 4.0));
        rows.game_ids.push_back(row);
    }
    SvrOptions options;
    options.kernel = SvmKernel::Rbf;
    options.gamma = 0.5;
    const SvrTrainResult trained = train_svr(rows, options, 100.0);
    assert(trained.model.kernel == SvmKernel::Rbf);
    assert(trained.model.support_vectors.size() == trained.model.coefficients.size());
    assert(trained.support_count == trained.model.coefficients.size());
    assert(trained.support_count > 0);

    double total = 0.0;
    for (std::size_t row = 0; row < rows.features.size(); ++row) {
        total += std::abs(predict_value_cp(trained.model, rows.features[row]) - rows.targets_cp[row]);
    }
    assert(total / static_cast<double>(rows.features.size()) < 60.0); // 暫定の合格線 #479
}

// {
//   責務: [test_constant_column_and_limits: 定数列の尺度が1になり、推論上限と入力の次元の拒否が働くことを確かめる],
//   処理: [1: 定数列の尺度を確かめる] [2: サポートベクター上限を超えると拒否する] [3: 次元が違う入力を拒否する] [4: 空の訓練データと不正な尺度を拒否する]
// }
void test_constant_column_and_limits() {
    const SvrDataset rows = line_rows();
    const SvrTrainResult trained = train_svr(rows, SvrOptions{}, 100.0);
    assert(trained.model.feature_scale[1] == 1.0); // 全行0の列は定数列
    assert(std::isfinite(predict_value_cp(trained.model, rows.features.front())));

    SvrOptions limited;
    limited.kernel = SvmKernel::Rbf;
    limited.max_support_vectors = 1;
    expect_throws([&] { (void)train_svr(rows, limited, 100.0); });
    expect_throws([&] { (void)predict_value_cp(trained.model, std::vector<double>(3, 0.0)); });
    expect_throws([&] { (void)train_svr(SvrDataset{}, SvrOptions{}, 100.0); });
    expect_throws([&] { (void)train_svr(rows, SvrOptions{}, 0.0); });
}

// {
//   責務: [test_self_play_split: 自己生成データが対局単位で train と heldout に分かれ、誤差が記録されることを確かめる],
//   処理: [1: 設定どおりに分かれることを確かめる] [2: heldout の誤差が有限であることを確かめる] [3: 不正な分割を拒否する]
// }
void test_self_play_split() {
    const SvmTrainConfig config = small_config();
    const SvmTrainingReport report = train_svm_from_self_play(config);
    assert(report.train_rows > 0);
    assert(report.heldout_rows > 0);
    assert(std::isfinite(report.heldout_mae_cp));
    assert(report.model.feature_mean.size() == kSvmFeatureCount);

    SvmTrainConfig invalid = config;
    invalid.train_games = invalid.games + 1;
    expect_throws([&] { (void)train_svm_from_self_play(invalid); });
}

// {
//   責務: [test_engine_legal_and_budget: 合法手を返し、評価数の上限と時間上限の fallback を確かめる],
//   処理: [1: 既定の上限で全合法後継を評価し合法手を返す] [2: node_limit で評価数が止まる] [3: 時間0で合法fallbackを返す]
// }
void test_engine_legal_and_budget() {
    const SvmTrainingReport report = train_svm_from_self_play(small_config());
    PureSvmEngine engine(report.model);
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);

    const SearchResult full = engine.search(start, SearchLimits{});
    assert(contains_move(moves, full.best_move));
    assert(full.nodes == moves.size());
    assert(full.info.find("pure_svm") != std::string::npos);

    SearchLimits node_limited;
    node_limited.node_limit = 5;
    const SearchResult limited = engine.search(start, node_limited);
    assert(contains_move(moves, limited.best_move));
    assert(limited.nodes == 5);

    SearchLimits no_time;
    no_time.time_limit = std::chrono::milliseconds(0);
    const SearchResult fallback = engine.search(start, no_time);
    assert(contains_move(moves, fallback.best_move));
    assert(fallback.nodes == 0);
    assert(fallback.info.find("fallback") != std::string::npos);
}

// {
//   責務: [test_seed_reproducible: 同じ seed と上限なら同じ手を選び、設定の不正を拒否することを確かめる],
//   処理: [1: 同じ設定で2回探索して同じ手になるか確かめる] [2: 不正な評価数上限と次元の不一致を拒否する]
// }
void test_seed_reproducible() {
    const SvmTrainingReport report = train_svm_from_self_play(small_config());
    PureSvmOptions options;
    options.seed = 3;
    PureSvmEngine first(report.model, options);
    PureSvmEngine second(report.model, options);
    SearchLimits limits;
    limits.node_limit = 7;
    const SearchResult a = first.search(Position::startpos(), limits);
    const SearchResult b = second.search(Position::startpos(), limits);
    assert(same_move(a.best_move, b.best_move));
    assert(a.score_cp == b.score_cp);

    PureSvmOptions zero;
    zero.default_node_limit = 0;
    expect_throws([&] { (void)PureSvmEngine(report.model, zero); });
    SvmModel broken = report.model;
    broken.feature_mean.resize(3);
    expect_throws([&] { (void)PureSvmEngine(broken); });
}

// {
//   責務: [test_registry_registration: Registry への登録、ID、設定 hash、重複登録の拒否を確かめる],
//   処理: [1: 登録して family と ID を確かめる] [2: 学習設定を変えると hash と ID が変わる] [3: 同じ設定の再登録を拒否する]
// }
void test_registry_registration() {
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = make_pure_svm_participant();
    registry.register_participant(registered);
    assert(registered.family == "pure_svm");
    assert(registered.model_id == "pure_svm");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(kadoka::best::validate_participant(registered).empty());

    SvmTrainConfig other;
    other.svr.kernel = SvmKernel::Rbf;
    const kadoka::best::Participant different = make_pure_svm_participant(PureSvmOptions{}, other);
    assert(different.search_config_hash != registered.search_config_hash);
    assert(!(different.id == registered.id));
    expect_throws([&] { registry.register_participant(registered); });
}

// {
//   責務: [test_league_harness: ai_league の計画どおりに 2 個体が対局し、不正手が 0 であることを確かめる],
//   処理: [1: 2 個体を用意する] [2: 往復 2 局を短い上限で対局する] [3: ログと不正手 0 を確かめる] [4: 2件未満を拒否する]
// }
void test_league_harness() {
    const SvmTrainingReport report = train_svm_from_self_play(small_config());
    PureSvmOptions second_options;
    second_options.seed = 7;
    PureSvmEngine first(report.model);
    PureSvmEngine second(report.model, second_options);
    const std::vector<LeagueEntrant> entrants{
        {make_pure_svm_participant(PureSvmOptions{}), &first},
        {make_pure_svm_participant(second_options), &second},
    };
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    const LeagueRun run = run_svm_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_svm") != std::string::npos);
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws([&] { (void)run_svm_league({entrants.front()}, {}, limits, Position::startpos()); });
}

} // namespace

int main() {
    test_feature_layout();
    test_hand_perspective();
    test_linear_svr_fit();
    test_rbf_svr_fit();
    test_constant_column_and_limits();
    test_self_play_split();
    test_engine_legal_and_budget();
    test_seed_reproducible();
    test_registry_registration();
    test_league_harness();
    return 0;
}
