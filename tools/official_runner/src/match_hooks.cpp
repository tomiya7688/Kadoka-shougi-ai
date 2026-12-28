#include "kadoka/official/match_hooks.hpp"

#include "kadoka/position.hpp"
#include "kadoka/training_sample/training_sample.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::official {
namespace {

namespace runtime = shogi::runtime;

// {
//   責務: [kBaseRating: 評価で公式モデルの基準にする rating（EvaluationSummary の既定値と同じ）]
// }
constexpr double kBaseRating = 1500.0;

// {
//   責務: [ScoreRecorder: Engine を包み、局面ごとの最後の探索評価値を記録する]
//   フィールド: [inner_: 実体の Engine] [scores_: SFEN から評価値（cp）への対応]
//   補足: [再試行した局面は後の呼び出しで上書きするため、採用された着手の評価値が残る]
// }
class ScoreRecorder final : public shogi::Engine {
  public:
    // {
    //   責務: [ScoreRecorder: 包む Engine を受け取る]
    //   引数: [inner: 実体の Engine] [scores: 記録先（寿命は呼び出し側が保証する）]
    //   戻り値: []
    // }
    ScoreRecorder(shogi::Engine& inner, std::map<std::string, std::int32_t>& scores) : inner_(inner), scores_(scores) {}

    // {
    //   責務: [name: 実体の名前を返す]
    //   引数: []
    //   戻り値: [Engine 名]
    // }
    std::string name() const override {
        return inner_.name();
    }

    // {
    //   責務: [search: 実体へ探索させ、評価値を記録する]
    //   引数: [position: 局面] [limits: 探索制限]
    //   戻り値: [実体の探索結果]
    // }
    shogi::SearchResult search(const shogi::Position& position, const shogi::SearchLimits& limits) override {
        auto result = inner_.search(position, limits);
        scores_[position.to_sfen()] = result.score_cp;
        return result;
    }

    // {
    //   責務: [respond_to_mutual_impasse_offer: 持将棋の合意の応答を実体へ任せる]
    //   引数: [position: 局面]
    //   戻り値: [実体の応答]
    // }
    shogi::MutualImpasseResponse respond_to_mutual_impasse_offer(const shogi::Position& position) override {
        return inner_.respond_to_mutual_impasse_offer(position);
    }

  private:
    shogi::Engine& inner_;
    std::map<std::string, std::int32_t>& scores_;
};

// {
//   責務: [create_engine: 生成口で Engine を作り、空なら失敗にする]
//   引数: [factory: 生成口] [model: モデル参照]
//   戻り値: [生成した Engine]
//   エラー: [生成結果が空なら std::runtime_error]
// }
std::unique_ptr<shogi::Engine> create_engine(const EngineFactory& factory, const best::ArtifactReference& model) {
    auto engine = factory(model);
    if (!engine) {
        throw std::runtime_error("engine factory returned no engine for model: " + model.id);
    }
    return engine;
}

// {
//   責務: [to_game_result: 対局結果を先手視点の勝敗へ変換する]
//   処理: [千日手の指し直しと引き分けは draw とする] [結果なしの停止は失敗にする]
//   引数: [outcome: 対局の結果]
//   戻り値: [league::GameResult]
//   エラー: [Unresolved は std::runtime_error]
// }
league::GameResult to_game_result(const runtime::GameOutcome& outcome) {
    switch (outcome.result) {
    case runtime::GameResult::BlackWin:
        return league::GameResult::black_win;
    case runtime::GameResult::WhiteWin:
        return league::GameResult::white_win;
    case runtime::GameResult::Draw:
    case runtime::GameResult::ReplayRequired:
        return league::GameResult::draw;
    case runtime::GameResult::Unresolved:
        break;
    }
    throw std::runtime_error("match stopped without a result");
}

// {
//   責務: [append_game_samples: 1局の採用着手から学習 sample を作って追加する]
//   処理: [初期局面から着手を順に適用する] [着手前の局面、経路、手番視点の結果、探索評価値を sample にする]
//   引数: [match: 対局結果] [scores: 局面ごとの評価値] [model: 対局した公式モデル] [samples: 追加先]
//   戻り値: []
// }
void append_game_samples(const runtime::MatchResult& match, const std::map<std::string, std::int32_t>& scores,
                         const best::ArtifactReference& model, std::vector<training_sample::TrainingSample>& samples) {
    const league::GameResult result = to_game_result(match.outcome);
    shogi::Position position = shogi::Position::startpos();
    const std::string initial_sfen = position.to_sfen();
    std::vector<std::string> moves;
    for (const auto& move : match.accepted_moves) {
        const bool black = position.side_to_move() == shogi::Color::Black;
        const std::string sfen = position.to_sfen();
        const std::string text = shogi::move_to_usi(move);

        training_sample::TrainingSample sample;
        sample.format_id = "kadoka.path_history.full";
        sample.position_sfen = sfen;
        sample.moves_usi = moves;
        sample.initial_position_sfen = initial_sfen;
        sample.side_to_move = black ? "b" : "w";
        sample.candidates = {training_sample::Candidate{text, static_cast<double>(scores.at(sfen))}};
        sample.chosen_move = text;
        if (result != league::GameResult::draw) {
            sample.result = (result == league::GameResult::black_win) == black ? 1 : -1;
        }
        sample.model_id = model.id;
        sample.model_version = model.version;
        samples.push_back(std::move(sample));

        moves.push_back(text);
        position = position.after_move(move);
    }
}

// {
//   責務: [rating_from_score: 得点率から基準 rating との Elo 差を加えた rating を求める]
//   処理: [得点率を半局ぶん内側へ丸め、全勝・全敗でも有限にする]
//   引数: [score: 得点率] [games: 対局数（1以上）]
//   戻り値: [rating]
// }
double rating_from_score(double score, std::uint64_t games) {
    const double margin = 0.5 / static_cast<double>(games);
    const double bounded = std::clamp(score, margin, 1.0 - margin);
    return kBaseRating + 400.0 * std::log10(bounded / (1.0 - bounded));
}

} // namespace

std::function<std::string(const GenerationContext&)> make_match_selfplay_hook(MatchHookConfig config) {
    if (!config.engines || config.dataset_dir.empty() || config.selfplay_games == 0) {
        throw std::invalid_argument("selfplay hook needs an engine factory, a dataset directory and games >= 1");
    }
    return [config = std::move(config)](const GenerationContext& context) -> std::string {
        // 先手と後手は状態を共有しないよう別々に生成する
        const auto black = create_engine(config.engines, context.champion);
        const auto white = create_engine(config.engines, context.champion);
        std::vector<training_sample::TrainingSample> samples;
        for (std::uint32_t game = 0; game < config.selfplay_games; ++game) {
            std::map<std::string, std::int32_t> scores;
            ScoreRecorder black_recorder(*black, scores);
            ScoreRecorder white_recorder(*white, scores);
            const auto match =
                runtime::run_headless_match(black_recorder, white_recorder, shogi::Position::startpos(), config.limits);
            append_game_samples(match, scores, context.champion, samples);
        }
        if (samples.empty()) {
            throw std::runtime_error("selfplay produced no samples");
        }
        std::filesystem::create_directories(config.dataset_dir);
        const std::filesystem::path path =
            config.dataset_dir / ("selfplay-gen-" + std::to_string(context.generation) + ".jsonl");
        training_sample::export_json_lines(path, samples);
        return path.string();
    };
}

std::function<EvaluationPair(const GenerationContext&, const best::ArtifactReference&)>
make_match_evaluate_hook(MatchHookConfig config) {
    if (!config.engines || config.evaluation_games == 0) {
        throw std::invalid_argument("evaluate hook needs an engine factory and games >= 1");
    }
    return [config = std::move(config)](const GenerationContext& context,
                                        const best::ArtifactReference& candidate) -> EvaluationPair {
        const auto champion_engine = create_engine(config.engines, context.champion);
        const auto candidate_engine = create_engine(config.engines, candidate);
        std::vector<best::MatchOutcome> candidate_outcomes;
        std::vector<best::MatchOutcome> champion_outcomes;
        for (std::uint32_t game = 0; game < config.evaluation_games; ++game) {
            const bool candidate_black = game % 2 == 0;
            shogi::Engine& black = candidate_black ? *candidate_engine : *champion_engine;
            shogi::Engine& white = candidate_black ? *champion_engine : *candidate_engine;
            const auto match = runtime::run_headless_match(black, white, shogi::Position::startpos(), config.limits);
            const league::GameResult result = to_game_result(match.outcome);
            candidate_outcomes.push_back({candidate_black, result});
            champion_outcomes.push_back({!candidate_black, result});
        }
        EvaluationPair pair;
        pair.champion = best::tally_match_results(context.champion, champion_outcomes, kBaseRating);
        pair.candidate = best::tally_match_results(candidate, candidate_outcomes, kBaseRating);
        pair.candidate.rating = rating_from_score(best::score_rate(pair.candidate), pair.candidate.games);
        return pair;
    };
}

} // namespace kadoka::official
