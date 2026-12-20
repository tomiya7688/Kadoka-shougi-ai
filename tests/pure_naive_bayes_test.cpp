#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/naive_bayes/naive_bayes.hpp"
#include "kadoka/naive_bayes/naive_bayes_engine.hpp"
#include "kadoka/naive_bayes/naive_bayes_league.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::naive_bayes;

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
//   責務: [small_config: 試験用の小さい学習設定を作る],
//   戻り値: [config: 学習局数などを小さくした設定]
// }
NaiveBayesEngineConfig small_config(std::uint64_t seed) {
    NaiveBayesEngineConfig config;
    config.training.seed = seed;
    config.training.train_games = 12;
    config.training.heldout_every = 3;
    config.training.max_selfplay_plies = 400;
    return config;
}

// {
//   責務: [test_feature_bins_startpos: 平手の特徴が手計算どおりになることを確かめる],
//   処理: [1: 先手番の平手の特徴を求める 2: 後手番の同じ盤の特徴も同じになることを確かめる]
// }
void test_feature_bins_startpos() {
    // 平手。素材差 0、前線の駒なし、玉の周囲に金が 2 枚、相手玉の周囲に自駒なし、持ち駒なし
    const FeatureVector black = extract_features(Position::startpos());
    assert(black.bins[0] == 2);
    assert(black.bins[1] == 0);
    assert(black.bins[2] == 2);
    assert(black.bins[3] == 0);
    assert(black.bins[4] == 0);

    // 手番だけ変えた同じ盤は、白の視点で同じ値になる（対称な配置のため）
    const Position white_to_move =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    const FeatureVector white = extract_features(white_to_move);
    assert(white.bins == black.bins);
}

// {
//   責務: [test_feature_bins_hand_and_material: 持ち駒による素材差と持ち駒数の bin を確かめる],
//   処理: [先手が飛車 2 枚を持つ局面で、素材差の bin と持ち駒数の bin を確かめる]
// }
void test_feature_bins_hand_and_material() {
    // 先手が飛車 2 枚を持つ。素材差は +20 で最上段、持ち駒 2 は 1 から 2 の段
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2R 1");
    const FeatureVector features = extract_features(position);
    assert(features.bins[0] == 4);
    assert(features.bins[4] == 1);

    // 後手番から見ると同じ局面は素材差が逆になり、持ち駒は 0 になる
    const FeatureVector white = extract_features(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w 2R 1"));
    assert(white.bins[0] == 0);
    assert(white.bins[4] == 0);
}

// {
//   責務: [test_laplace_hand_computed: 小さい教師で、平滑化した Naive Bayes の勝ち確率が手計算と一致することを確かめる],
//   処理: [
//     "勝ち 2 件・負け 1 件の教師を、全特徴の bin 0 で作る",
//     "事前確率 3/5 と 2/5、各特徴の条件付き確率を平滑化して掛け、正規化した値と比べる"
//   ]
// }
void test_laplace_hand_computed() {
    std::vector<TrainingExample> examples;
    examples.push_back(TrainingExample{FeatureVector{}, true});
    examples.push_back(TrainingExample{FeatureVector{}, true});
    examples.push_back(TrainingExample{FeatureVector{}, false});
    const NaiveBayesModel model = NaiveBayesModel::train(examples, 1.0);
    assert(model.total_examples() == 3);

    // 勝ち: 0.6 * (3/7) * (3/6)^4、負け: 0.4 * (2/6) * (2/5)^4
    const double win = 0.6 * (3.0 / 7.0) * std::pow(0.5, 4);
    const double lose = 0.4 * (1.0 / 3.0) * std::pow(0.4, 4);
    const double expected = win / (win + lose);
    assert(std::fabs(model.win_probability(FeatureVector{}) - expected) < 1e-12);
    // 平滑化により、どの確率も 0 にも 1 にもならない
    assert(model.win_probability(FeatureVector{}) > 0.0 && model.win_probability(FeatureVector{}) < 1.0);
}

// {
//   責務: [test_empty_model_and_alpha: 空のモデルは 0.5 を返し、加算値が 0 以下なら拒否することを確かめる],
//   処理: ["空のモデルの勝ち確率を確かめる", "加算値 0 と負の値の学習を拒否する"]
// }
void test_empty_model_and_alpha() {
    const NaiveBayesModel empty;
    assert(std::fabs(empty.win_probability(FeatureVector{}) - 0.5) < 1e-12);
    assert(empty.total_examples() == 0);
    assert(empty.log_loss(std::span<const TrainingExample>{}) == 0.0);
    assert(empty.accuracy(std::span<const TrainingExample>{}) == 0.0);

    std::vector<TrainingExample> examples{TrainingExample{FeatureVector{}, true}};
    expect_throws([&] { (void)NaiveBayesModel::train(examples, 0.0); });
    expect_throws([&] { (void)NaiveBayesModel::train(examples, -1.0); });
}

// {
//   責務: [test_selfplay_split_and_determinism: 固定 seed の自己対局が同じ教師を作り、学習が held-out を含まないことを確かめる],
//   処理: [
//     "同じ設定で 2 回生成し、教師の件数と学習結果の文字列が一致することを確かめる",
//     "学習結果は学習用の局だけから作ったモデルと一致することを確かめる",
//     "held-out 用の教師が空でないことを確かめる"
//   ]
// }
void test_selfplay_split_and_determinism() {
    NaiveBayesConfig config;
    config.seed = 11;
    config.train_games = 12;
    config.heldout_every = 3;
    config.max_selfplay_plies = 400;

    const Dataset first = generate_selfplay_dataset(config);
    const Dataset second = generate_selfplay_dataset(config);
    assert(first.train.size() == second.train.size());
    assert(first.heldout.size() == second.heldout.size());

    const NaiveBayesModel model_a = train_naive_bayes(config);
    const NaiveBayesModel model_b = train_naive_bayes(config);
    assert(model_a.serialize() == model_b.serialize());
    // 学習結果は学習用の局の教師だけから作ったものと一致する（held-out は含まない）
    assert(model_a.serialize() == NaiveBayesModel::train(first.train, config.laplace_alpha).serialize());
    assert(model_a.total_examples() == first.train.size());

    // 別の seed では別の教師になる
    NaiveBayesConfig other = config;
    other.seed = 12;
    const NaiveBayesModel model_c = train_naive_bayes(other);
    assert(model_c.serialize() != model_a.serialize() || model_c.total_examples() != model_a.total_examples());

    // 学習局の教師は勝敗付きの局から作る。held-out は局単位で分けられている
    assert(!first.train.empty());
    assert(!first.heldout.empty());
}

// {
//   責務: [test_heldout_every_rejected: held-out の割合が不正な設定を拒否することを確かめる],
//   処理: ["heldout_every が 1 の設定で生成を拒否する"]
// }
void test_heldout_every_rejected() {
    NaiveBayesConfig config;
    config.heldout_every = 1;
    expect_throws([&] { (void)generate_selfplay_dataset(config); });
}

// {
//   責務: [test_metrics_are_finite: held-out の対数損失と正答率が有限で範囲内になることを確かめる],
//   処理: ["学習済みモデルで held-out の対数損失と正答率を求め、範囲を確かめる"]
// }
void test_metrics_are_finite() {
    NaiveBayesConfig config;
    config.seed = 5;
    config.train_games = 12;
    config.heldout_every = 3;
    config.max_selfplay_plies = 400;
    const Dataset dataset = generate_selfplay_dataset(config);
    const NaiveBayesModel model = NaiveBayesModel::train(dataset.train, config.laplace_alpha);
    const double loss = model.log_loss(dataset.heldout);
    const double rate = model.accuracy(dataset.heldout);
    assert(std::isfinite(loss) && loss > 0.0);
    assert(rate >= 0.0 && rate <= 1.0);
    assert(model.parameter_bytes() > 0);
}

// {
//   責務: [test_engine_legal_and_node_budget: node 上限の下で合法手を返し、停止理由と評価数を記録することを確かめる],
//   処理: [
//     "平手で node_limit 5 の探索をし、評価数が 5 で合法手を返すことを確かめる",
//     "info に node_limit の停止理由が入ることを確かめる"
//   ]
// }
void test_engine_legal_and_node_budget() {
    NaiveBayesEngine engine(small_config(3));
    SearchLimits limits;
    limits.node_limit = 5;
    const SearchResult result = engine.search(Position::startpos(), limits);
    assert(result.nodes == 5);
    assert(contains_move(generate_legal_moves(Position::startpos()), result.best_move));
    assert(result.info.find("stop=node_limit") != std::string::npos);
    assert(result.score_cp >= -1000 * 2 && result.score_cp <= 1000 * 2);
}

// {
//   責務: [test_engine_time_limit_fallback: 時間上限が 0 のとき、評価せずに合法手の fallback を返すことを確かめる],
//   処理: ["time_limit を 0 にした探索が、評価数 0 と合法な fallback を返すことを確かめる"]
// }
void test_engine_time_limit_fallback() {
    NaiveBayesEngine engine(small_config(3));
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    const SearchResult result = engine.search(Position::startpos(), limits);
    assert(result.nodes == 0);
    assert(contains_move(generate_legal_moves(Position::startpos()), result.best_move));
    assert(result.info.find("stop=time_limit") != std::string::npos);
}

// {
//   責務: [test_cancel_api: 中断要求で評価を止め、取り消し後は通常どおり探索することを確かめる],
//   処理: [
//     "中断を要求してから探索し、評価数 0 と cancel の停止理由を確かめる",
//     "取り消してから探索し、全手を評価して exhausted になることを確かめる"
//   ]
// }
void test_cancel_api() {
    NaiveBayesEngine engine(small_config(3));
    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(Position::startpos(), SearchLimits{});
    assert(cancelled.nodes == 0);
    assert(contains_move(generate_legal_moves(Position::startpos()), cancelled.best_move));
    assert(cancelled.info.find("stop=cancel") != std::string::npos);

    engine.clear_cancel();
    assert(!engine.cancel_requested());
    const SearchResult full = engine.search(Position::startpos(), SearchLimits{});
    assert(full.nodes == generate_legal_moves(Position::startpos()).size());
    assert(full.info.find("stop=exhausted") != std::string::npos);
}

// {
//   責務: [test_fixed_seed_reproduction: 同じ seed の個体が同じモデルと同じ手を返すことを確かめる],
//   処理: ["2 つの同じ設定の Engine で、同じ局面・同じ予算の探索結果と学習結果を比べる"]
// }
void test_fixed_seed_reproduction() {
    NaiveBayesEngine first(small_config(21));
    NaiveBayesEngine second(small_config(21));
    assert(first.model().serialize() == second.model().serialize());
    SearchLimits limits;
    limits.node_limit = 20;
    const SearchResult a = first.search(Position::startpos(), limits);
    const SearchResult b = second.search(Position::startpos(), limits);
    assert(same_move(a.best_move, b.best_move));
    assert(a.score_cp == b.score_cp);
    assert(a.info == b.info);
}

// {
//   責務: [test_history_request: 履歴つき要求を受け、末尾が局面と一致しない要求を拒否することを確かめる],
//   処理: ["平手の履歴つき要求で合法手を得る", "末尾が違う履歴と空の履歴を拒否する"]
// }
void test_history_request() {
    NaiveBayesEngine engine(small_config(3));
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    assert(engine.history_aware());
    SearchLimits limits;
    limits.node_limit = 3;
    const SearchRequest small{start, limits, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = engine.search(small);
    assert(contains_move(generate_legal_moves(start), result.best_move));

    const Position moved = start.after_move(generate_legal_moves(start).front());
    const std::vector<Position> mismatch{moved};
    const SearchRequest bad{start, limits, SearchHistoryView{std::span<const Position>(mismatch)}};
    expect_throws([&] { (void)engine.search(bad); });
    const SearchRequest empty{start, limits, SearchHistoryView{}};
    expect_throws([&] { (void)engine.search(empty); });
}

// {
//   責務: [test_registry_registration: Registry ID と個体の設定が登録に使われ、重複と別設定の扱いを確かめる],
//   処理: [
//     "既定の設定で登録し、ID と family と model_id を確かめる",
//     "同じ ID の再登録を拒否し、別の seed は別の ID になることを確かめる"
//   ]
// }
void test_registry_registration() {
    kadoka::best::ParticipantRegistry registry;
    const NaiveBayesEngineConfig config = small_config(1);
    const kadoka::best::Participant registered = register_naive_bayes_participant(registry, config);
    assert(registered.family == "pure_naive_bayes");
    assert(registered.model_id == "pure_naive_bayes");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_naive_bayes_participant(config).id == registered.id);
    assert(kadoka::best::validate_participant(registered).empty());

    NaiveBayesEngineConfig other = config;
    other.training.seed = 99;
    const kadoka::best::Participant different = make_naive_bayes_participant(other);
    assert(different.search_config_hash != registered.search_config_hash);
    assert(!(different.id == registered.id));

    expect_throws([&] { (void)register_naive_bayes_participant(registry, config); });
}

} // namespace

int main() {
    test_feature_bins_startpos();
    test_feature_bins_hand_and_material();
    test_laplace_hand_computed();
    test_empty_model_and_alpha();
    test_selfplay_split_and_determinism();
    test_heldout_every_rejected();
    test_metrics_are_finite();
    test_engine_legal_and_node_budget();
    test_engine_time_limit_fallback();
    test_cancel_api();
    test_fixed_seed_reproduction();
    test_history_request();
    test_registry_registration();
    return 0;
}
