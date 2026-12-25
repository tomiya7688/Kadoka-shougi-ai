#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/svm/svm_engine.hpp"
#include "kadoka/svm/svm_features.hpp"
#include "kadoka/svm/svm_metrics.hpp"
#include "kadoka/svm/svm_model.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::svm;

namespace {

/*
{
  "責務": { "expect_throws": "関数が指定の例外型を投げることを確かめる" },
  "引数": { "body": "確かめる処理" },
  "副作用": { "状態": "例外が出なければ assert で停止する" }
}
*/
template <typename Exception, typename Body> void expect_throws(Body body) {
    bool thrown = false;
    try {
        body();
    } catch (const Exception&) {
        thrown = true;
    }
    assert(thrown);
}

/*
{
  "責務": { "constant_model": "特徴の全列が 0 の標準化器と、常に bias を返す線形モデルを作る" },
  "引数": { "bias": "モデルの bias" },
  "戻り値": { "model": "次元 kBoardFeatureDimension の定数モデル" }
}
*/
SvmModel constant_model(double bias) {
    SvmModel model;
    const std::vector<double> zeros(kBoardFeatureDimension, 0.0);
    model.standardizer.fit({zeros, zeros});
    model.weights.assign(kBoardFeatureDimension, 0.0);
    model.bias = bias;
    return model;
}

/*
{
  "責務": { "same_move": "Move に等値比較が無いため、全フィールドを比べる" },
  "引数": { "lhs": "比較する一方の手", "rhs": "比較するもう一方の手" },
  "戻り値": { "same": "同じ手なら true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "is_legal_move": "合法手の列に指定の手が含まれるかを判定する" },
  "引数": { "moves": "合法手の列", "move": "調べる手" },
  "戻り値": { "found": "含まれれば true" }
}
*/
bool is_legal_move(const std::vector<Move>& moves, const Move& move) {
    for (const Move& candidate : moves) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

void test_standardizer_uses_only_fitted_rows() {
    FeatureStandardizer standardizer;
    standardizer.fit({{1.0, 5.0}, {3.0, 5.0}});
    assert(standardizer.dimension() == 2);
    assert(std::abs(standardizer.mean()[0] - 2.0) < 1e-12);
    assert(std::abs(standardizer.scale()[0] - 1.0) < 1e-12);
    // 定数列は尺度 1 とし、標準化後は 0 になる
    assert(standardizer.scale()[1] == 1.0);
    const std::vector<double> heldout = standardizer.transform({5.0, 5.0});
    assert(std::abs(heldout[0] - 3.0) < 1e-12);
    assert(heldout[1] == 0.0);
    expect_throws<std::invalid_argument>([&] { (void)standardizer.transform({1.0}); });
}

void test_constant_column_gets_zero_weight() {
    std::vector<std::vector<double>> rows;
    std::vector<double> targets;
    for (int i = 0; i < 30; ++i) {
        const double x = static_cast<double>(i % 5) - 2.0;
        rows.push_back({x, 4.0});
        targets.push_back(0.5 * x);
    }
    SvmPreset preset;
    preset.c = 10.0;
    preset.epsilon = 0.01;
    preset.max_sweeps = 500;
    preset.tolerance = 1e-9;
    const SvmModel model = train_svr(rows, targets, preset);
    assert(model.weights.size() == 2);
    assert(model.weights[1] == 0.0);
    assert(std::isfinite(model.predict({1.0, 4.0})));
}

void test_all_constant_rows_do_not_produce_nan() {
    const std::vector<std::vector<double>> rows(5, std::vector<double>{2.0, 2.0});
    const std::vector<double> targets(5, 1.0);
    const SvmModel model = train_svr(rows, targets, SvmPreset{});
    const double value = model.predict({2.0, 2.0});
    assert(std::isfinite(value));
    assert(std::abs(value - 1.0) < 1e-12);
}

void test_linear_svr_fits_and_is_deterministic() {
    std::vector<std::vector<double>> rows;
    std::vector<double> targets;
    for (int i = 0; i < 60; ++i) {
        const double x0 = static_cast<double>(i % 7) - 3.0;
        const double x1 = static_cast<double>((i * 3) % 5) - 2.0;
        rows.push_back({x0, x1});
        targets.push_back(0.5 * x0 - 0.2 * x1);
    }
    SvmPreset preset;
    preset.c = 10.0;
    preset.epsilon = 0.01;
    preset.max_sweeps = 2000;
    preset.tolerance = 1e-9;

    SvmTrainingReport report;
    const SvmModel first = train_svr(rows, targets, preset, &report);
    assert(report.train_rows == rows.size());
    assert(report.sweeps >= 1);
    assert(first.inference_terms() == 2);
    assert(mean_squared_error(first, rows, targets) < 0.01);

    const SvmModel second = train_svr(rows, targets, preset);
    assert(first.weights == second.weights);
    assert(first.bias == second.bias);
}

void test_rbf_support_vectors_and_cap() {
    std::vector<std::vector<double>> rows;
    std::vector<double> targets;
    for (int i = 0; i < 20; ++i) {
        rows.push_back({static_cast<double>(i), static_cast<double>((i * i) % 7)});
        targets.push_back(i % 2 == 0 ? 1.0 : -1.0);
    }
    SvmPreset preset;
    preset.kernel = KernelKind::Rbf;
    preset.gamma = 0.5;
    preset.epsilon = 0.01;
    preset.c = 1.0;
    preset.max_sweeps = 300;

    SvmTrainingReport report;
    const SvmModel model = train_svr(rows, targets, preset, &report);
    assert(report.support_count >= 1);
    assert(model.support_vectors.size() == model.dual_coefs.size());
    assert(model.inference_terms() == model.support_vectors.size() * 2);
    assert(std::isfinite(model.predict({3.0, 2.0})));

    SvmPreset capped = preset;
    capped.max_support_vectors = 1;
    expect_throws<std::runtime_error>([&] { (void)train_svr(rows, targets, capped); });
}

void test_training_row_limit_is_enforced() {
    SvmPreset preset;
    preset.max_train_rows = 2;
    const std::vector<std::vector<double>> rows = {{1.0}, {2.0}, {3.0}};
    const std::vector<double> targets = {1.0, 2.0, 3.0};
    expect_throws<std::invalid_argument>([&] { (void)train_svr(rows, targets, preset); });
}

void test_heldout_split_is_per_game() {
    const std::vector<std::uint64_t> games = {10, 10, 11, 11, 12, 13, 13};
    const std::vector<bool> first = split_heldout_by_game(games, 500, 7);
    const std::vector<bool> second = split_heldout_by_game(games, 500, 7);
    assert(first == second);
    assert(first[0] == first[1]);
    assert(first[2] == first[3]);
    assert(first[5] == first[6]);

    const std::vector<bool> none = split_heldout_by_game(games, 0, 7);
    const std::vector<bool> all = split_heldout_by_game(games, 1000, 7);
    for (std::size_t i = 0; i < games.size(); ++i) {
        assert(!none[i]);
        assert(all[i]);
    }
    expect_throws<std::invalid_argument>([&] { (void)split_heldout_by_game(games, 1001, 7); });
}

void test_board_features_follow_side_to_move() {
    const std::string black_sfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
    const std::string white_sfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1";
    const std::vector<double> black_view = extract_board_features(Position::from_sfen(black_sfen));
    const std::vector<double> white_view = extract_board_features(Position::from_sfen(white_sfen));
    assert(black_view.size() == kBoardFeatureDimension);
    assert(white_view.size() == kBoardFeatureDimension);
    // 盤の添字 = (rank - 1) * 9 + (file - 1)。5九の先手玉は 76、5一の後手玉は 4
    assert(black_view[76] == 8.0);
    assert(black_view[4] == -8.0);
    assert(white_view[76] == -8.0);
    assert(white_view[4] == 8.0);
    for (std::size_t k = 81; k < kBoardFeatureDimension; ++k) {
        assert(black_view[k] == 0.0);
    }
}

void test_engine_picks_first_legal_move_on_tie() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    SvmEngine engine(constant_model(0.0));
    assert(engine.name() == "pure_svm");
    const SearchResult result = engine.search(start, SearchLimits{});
    assert(is_legal_move(moves, result.best_move));
    assert(same_move(result.best_move, moves.front()));
    assert(result.nodes == moves.size());
    assert(result.info == "pure_svm stop=complete evaluated=30/30");
}

void test_engine_negates_successor_value() {
    // 後継の手番視点の値 0.3 は、根視点では -0.3 となり -300 cp になる
    SvmEngine engine(constant_model(0.3));
    const SearchResult result = engine.search(Position::startpos(), SearchLimits{});
    assert(result.score_cp == -300);
}

void test_engine_returns_fallback_on_cancel() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    SvmEngine engine(constant_model(0.0));
    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(start, SearchLimits{});
    assert(cancelled.nodes == 0);
    assert(same_move(cancelled.best_move, moves.front()));
    assert(cancelled.info == "pure_svm stop=cancel evaluated=0/30");
    engine.clear_cancel();
    assert(!engine.cancel_requested());
}

/*
{
  "責務": { "test_engine_stops_at_zero_time_limit": "時間上限 0 の探索が後継を一つも評価せず、開始時の合法 fallback を返すことを確かめる" },
  "処理": ["time_limit=0 を渡し、stop=time_limit と evaluated=0 を確かめる", "返した手が合法で先頭の合法手と一致することを確かめる"],
  "引数": {},
  "戻り値": { "void": "失敗時は assert で止まる" },
  "補足": "経過時間は必ず 0 以上なので、判定は時刻に依らず決定的に成立する（#479）"
}
*/
void test_engine_stops_at_zero_time_limit() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    SvmEngine engine(constant_model(0.0));
    const SearchResult result = engine.search(start, limits);
    assert(result.nodes == 0);
    assert(result.info == "pure_svm stop=time_limit evaluated=0/30");
    assert(same_move(result.best_move, moves.front()));
}

void test_engine_respects_node_limit() {
    SearchLimits limits;
    limits.node_limit = 3;
    SvmEngine engine(constant_model(0.0));
    const SearchResult result = engine.search(Position::startpos(), limits);
    assert(result.nodes == 3);
    assert(result.info == "pure_svm stop=node_limit evaluated=3/30");
    assert(is_legal_move(generate_legal_moves(Position::startpos()), result.best_move));
}

void test_engine_accepts_history_request() {
    const Position start = Position::startpos();
    const std::vector<Position> history = {start};
    SvmEngine engine(constant_model(0.0));
    const SearchResult result =
        engine.search(SearchRequest{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}});
    assert(result.nodes == 30);
    expect_throws<std::invalid_argument>([&] {
        const std::vector<Position> empty;
        (void)engine.search(SearchRequest{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(empty)}});
    });
}

/*
{
  "責務": { "test_p95_nearest_rank": "p95 の最近傍順位法と、空・NaN の拒否を確かめる（#479 の p95 着手時間の記録）" },
  "処理": ["既知の標本で順位を確かめ、空と NaN で例外が出ることを確かめる"]
}
*/
void test_p95_nearest_rank() {
    std::vector<double> twenty;
    for (int value = 1; value <= 20; ++value) {
        twenty.push_back(static_cast<double>(value));
    }
    assert(p95_nearest_rank(twenty) == 19.0);
    std::vector<double> hundred;
    for (int value = 100; value >= 1; --value) {
        hundred.push_back(static_cast<double>(value));
    }
    assert(p95_nearest_rank(hundred) == 95.0);
    assert(p95_nearest_rank({7.5}) == 7.5);
    assert(p95_nearest_rank({3.0, 1.0, 2.0}) == 3.0);
    expect_throws<std::invalid_argument>([] { (void)p95_nearest_rank({}); });
    expect_throws<std::invalid_argument>([] { (void)p95_nearest_rank({1.0, std::nan("")}); });
}

/*
{
  "責務": { "test_model_memory_counts_support_vectors": "モデルのメモリ見積もりが support vector の追加分だけ増えることを確かめる（#479 のメモリの記録）" },
  "処理": ["線形の定数モデルに 95 次元の support vector を 1 行足し、増分が行の配列と要素の大きさに一致することを確かめる"]
}
*/
void test_model_memory_counts_support_vectors() {
    SvmModel model = constant_model(0.0);
    const std::size_t base = model_memory_bytes(model);
    assert(base >= sizeof(SvmModel));
    model.support_vectors.push_back(std::vector<double>(kBoardFeatureDimension, 1.0));
    const std::size_t grown = model_memory_bytes(model);
    assert(grown == base + sizeof(std::vector<double>) + kBoardFeatureDimension * sizeof(double));
}

} // namespace

int main() {
    test_standardizer_uses_only_fitted_rows();
    test_constant_column_gets_zero_weight();
    test_all_constant_rows_do_not_produce_nan();
    test_linear_svr_fits_and_is_deterministic();
    test_rbf_support_vectors_and_cap();
    test_training_row_limit_is_enforced();
    test_heldout_split_is_per_game();
    test_board_features_follow_side_to_move();
    test_engine_picks_first_legal_move_on_tie();
    test_engine_negates_successor_value();
    test_engine_returns_fallback_on_cancel();
    test_engine_stops_at_zero_time_limit();
    test_engine_respects_node_limit();
    test_engine_accepts_history_request();
    test_p95_nearest_rank();
    test_model_memory_counts_support_vectors();
    return 0;
}
