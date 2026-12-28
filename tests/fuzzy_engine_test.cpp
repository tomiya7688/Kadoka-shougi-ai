#include "kadoka/fuzzy/engine.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {

namespace fz = kadoka::fuzzy;
namespace shogi = kadoka::shogi;

// {
//   責務: [expect: 条件が偽ならテストを失敗させる],
//   引数: [condition: 条件] [message: 失敗理由]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [at: 特徴の値を取り出す],
//   引数: [position: 局面] [feature: 特徴],
//   戻り値: [正規化値（欠損は nullopt）]
// }
std::optional<double> at(const shogi::Position& position, fz::ShogiFeature feature) {
    return fz::extract_shogi_features(position)[static_cast<std::size_t>(feature)];
}

// {
//   責務: [test_features: 先後反転で特徴が一致し、欠損と0を区別することを検証する]
// }
void test_features() {
    const auto start = shogi::Position::startpos();
    expect(at(start, fz::ShogiFeature::MaterialBalance) == 0.5, "start material is even");
    expect(at(start, fz::ShogiFeature::OwnKingThreat) == 0.0, "no threat is zero, not missing");
    // 180度回して先後を入れ替えた局面の組
    const auto black = shogi::Position::from_sfen("4k4/9/9/9/9/9/4r4/3G5/4K4 b P 1");
    const auto white = shogi::Position::from_sfen("4k4/5g3/4R4/9/9/9/9/9/4K4 w p 1");
    expect(fz::extract_shogi_features(black) == fz::extract_shogi_features(white), "mirrored positions must match");
    expect(*at(black, fz::ShogiFeature::OwnKingThreat) > 0.0, "rook threatens the king zone");
    const auto no_king = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/9 b - 1");
    expect(!at(no_king, fz::ShogiFeature::OwnKingThreat), "missing king is missing, not zero");
}

// {
//   責務: [test_knowledge: 初期知識の検査・往復・推論の向き・中立fallbackを検証する]
// }
void test_knowledge() {
    const auto knowledge = fz::initial_knowledge();
    expect(fz::validate_knowledge(knowledge), "initial knowledge is valid");
    const std::string text = fz::serialize_knowledge(knowledge);
    const auto restored = fz::deserialize_knowledge(text);
    expect(restored && fz::serialize_knowledge(*restored) == text, "knowledge round trip");
    expect(!fz::deserialize_knowledge(text.substr(0, text.size() - 3)), "truncated text is rejected");
    const auto ahead = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1");
    const auto behind = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w R 1");
    for (const auto method : {fz::InferenceMethod::Mamdani, fz::InferenceMethod::Sugeno}) {
        const fz::FuzzyEvaluator evaluator(knowledge, method);
        expect(evaluator.evaluate(ahead) > evaluator.evaluate(behind), "material ahead is preferred");
    }
    auto empty = knowledge;
    empty.rules.clear();
    expect(fz::FuzzyEvaluator(empty).evaluate(ahead) == 0, "no rule gives neutral score");
    expect(fz::make_named_evaluator("fuzzy") && fz::make_named_evaluator("fuzzy_sugeno") &&
               fz::make_named_evaluator("fuzzy_linear") && !fz::make_named_evaluator("other"),
           "named evaluators");
}

// {
//   責務: [test_engine: 1-ply・αβ・線形基準が同じノード上限で合法手を返し、決定的であること、静止探索の設定と個体IDを検証する]
// }
void test_engine() {
    const auto position = shogi::Position::startpos();
    const auto legal = shogi::generate_legal_moves(position);
    shogi::SearchLimits limits;
    limits.node_limit = 200;
    for (const int depth : {1, 2}) {
        for (const bool linear : {false, true}) {
            fz::FuzzyEngineConfig config;
            config.max_depth = depth;
            config.linear_baseline = linear;
            fz::FuzzySearchEngine engine(config);
            const auto first = engine.search(position, limits);
            const auto second = engine.search(position, limits);
            expect(std::any_of(legal.begin(), legal.end(),
                               [&first](const shogi::Move& move) {
                                   return move.from == first.best_move.from && move.to == first.best_move.to;
                               }),
                   "best move is legal");
            expect(first.best_move.to == second.best_move.to && first.score_cp == second.score_cp, "deterministic");
            expect(linear || first.info.find("\"fired\"") != std::string::npos, "info has the firing log");
        }
    }
    // 1手詰めは厳密な詰み点が通常の評価より優先する
    const auto mate = shogi::Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    fz::FuzzyEngineConfig config;
    fz::FuzzySearchEngine engine(config);
    expect(engine.search(mate, {}).score_cp > fz::kEvaluationScale, "mate overrides evaluation");

    fz::FuzzyEngineConfig linear;
    linear.linear_baseline = true;
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(fz::make_fuzzy_participant(config));
    registry.register_participant(fz::make_fuzzy_participant(linear));
    expect(registry.participants().size() == 2, "both participants are registered");

    fz::FuzzyEngineConfig quiet;
    quiet.quiescence_depth = 2;
    registry.register_participant(fz::make_fuzzy_participant(quiet));
    expect(registry.participants().size() == 3, "quiescence changes the participant ID");
    fz::FuzzySearchEngine quiet_engine(quiet);
    expect(quiet_engine.search(position, limits).nodes <= *limits.node_limit, "quiescence obeys the node limit");
    quiet.quiescence_depth = -1;
    bool thrown = false;
    try {
        fz::FuzzySearchEngine invalid(quiet);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "negative quiescence depth is rejected");
}

// {
//   責務: [test_package: 配布する知識ファイルが初期知識の保存結果と一致することを検証する]
// }
void test_package() {
    std::ifstream file(KADOKA_FUZZY_PACKAGE_DIR "/knowledge.tsv", std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    expect(text == fz::serialize_knowledge(fz::initial_knowledge()), "packaged knowledge matches the initial set");
}

} // namespace

// {
//   責務: [main: 特徴・知識・探索の試験を実行する],
//   戻り値: [全て通れば0、失敗すれば1]
// }
int main() {
    try {
        test_features();
        test_knowledge();
        test_engine();
        test_package();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
