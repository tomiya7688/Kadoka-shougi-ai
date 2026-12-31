#undef NDEBUG
#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/diffusearch/experiment.hpp"
#include "kadoka/diffusearch/usi_session.hpp"
#include "kadoka/usi.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <fstream>
#include <iterator>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::diffusearch;

namespace {

// { 責務: [small_config: 試験用の小さいモデル構成を作る], 引数: [history: 履歴の手数], 戻り値: [config: s-asa・H=4] }
DiffusionModelConfig small_config(std::uint32_t history) {
    DiffusionModelConfig config;
    config.layout.horizon = 4;
    config.hidden = 8;
    config.history_moves = history;
    return config;
}

// { 責務: [small_records: 駒価値の教師で少数の系列を作る], 戻り値: [records: H=4 の系列] }
std::vector<SequenceRecord> small_records() {
    TeacherDatasetOptions options;
    options.games = 1;
    options.plies_per_game = 4;
    options.layout.horizon = 4;
    return generate_teacher_dataset(MaterialTeacher{1, 100}, options);
}

// { 責務: [test_history: 履歴の符号化・保存・学習・推論への反映と、局面履歴からの復元を確かめる] }
void test_history() {
    const std::vector<SequenceRecord> records = small_records();
    assert(records.front().history.empty());
    assert(records.back().history.size() == 3 * records.back().ply);

    DiffusionModel model(small_config(2));
    const std::string before = model.serialize();
    TrainConfig train;
    train.epochs = 2;
    train.consistency_weight = 0.5F;
    train.workers = 1;
    std::vector<std::size_t> indices(records.size());
    std::iota(indices.begin(), indices.end(), 0U);
    const TrainReport report = train_model(model, records, indices, train);
    assert(std::isfinite(report.epoch_loss.back()));
    assert(model.serialize() != before);
    assert(DiffusionModel::deserialize(model.serialize()).fingerprint() == model.fingerprint());

    const Position start = Position::startpos();
    const Move first = *move_from_usi(start, "7g7f");
    const std::vector<Position> path{start, start.after_move(first)};
    const std::atomic<bool> never{false};
    InferenceConfig inference;
    const DenoiseOutcome recovered = run_denoise(model, path.back(), path, SearchLimits{}, inference, never);
    const Move played[] = {first};
    const DenoiseOutcome given =
        run_denoise(model, path.back(), path, SearchLimits{}, inference, never, encode_history(played));
    const std::vector<Position> alone{path.back()};
    const DenoiseOutcome without = run_denoise(model, path.back(), alone, SearchLimits{}, inference, never);
    assert(recovered.root_probs == given.root_probs);
    assert(recovered.root_probs != without.root_probs);
}

// { 責務: [test_consistency: 制約付き denoise・replay 修正・再順位付けが再現し、制約付きと修正の未来が合法であることを確かめる] }
void test_consistency() {
    const DiffusionModel model(small_config(0));
    const std::vector<Position> history{Position::startpos()};
    const std::atomic<bool> never{false};
    for (const ConsistencyMode mode :
         {ConsistencyMode::ConstrainedDenoise, ConsistencyMode::ReplayRepair, ConsistencyMode::Rerank}) {
        InferenceConfig config;
        config.consistency = mode;
        config.samples = 3;
        const DenoiseOutcome outcome = run_denoise(model, history[0], history, SearchLimits{}, config, never);
        const DenoiseOutcome again = run_denoise(model, history[0], history, SearchLimits{}, config, never);
        assert(outcome.root_probs == again.root_probs && outcome.future == again.future);
        const double total = std::accumulate(outcome.root_probs.begin(), outcome.root_probs.end(), 0.0);
        assert(std::abs(total - 1.0) < 1e-9);
        if (mode != ConsistencyMode::Rerank) {
            assert(outcome.replay.failure == ReplayFailure::None);
        }
        if (mode == ConsistencyMode::ConstrainedDenoise) {
            assert(outcome.replay.legal_prefix == 4);
            assert(outcome.replay.state_mismatch == 0);
        }
    }
    const std::vector<SequenceRecord> records = small_records();
    const std::size_t indices[] = {0};
    const std::uint32_t passes[] = {1, 2};
    const std::vector<AblationRow> rows = run_ablation_sweep(model, records, indices, passes, 1);
    assert(rows.size() == 14);
    const PolicyFeatures features = export_policy_features(model, history, InferenceConfig{});
    assert(features.moves.size() == features.probabilities.size() && features.moves.size() == 30);
    assert(features.model_fingerprint == model.fingerprint());
}

// { 責務: [test_champion: 自己対局の系列の出典と再現、1 世代の学習・対局・昇格判定を確かめる] }
void test_champion() {
    const DiffusionModel champion(small_config(0));
    ChampionRunOptions options;
    options.self_play.games = 1;
    options.self_play.max_plies = 4;
    options.train.epochs = 1;
    options.train.workers = 1;
    options.evaluation_openings = 1;
    options.evaluation_max_plies = 8;
    options.thresholds.min_games_candidate = 100;
    options.thresholds.min_games_champion = 100;
    const auto records = generate_self_play_records(champion, options.inference, options.self_play);
    assert(!records.empty());
    assert(records.front().source == DataSource::SelfPlay && records.front().synthetic);
    assert(records.front().history.size() == 3 * records.front().ply);
    assert(generate_self_play_records(champion, options.inference, options.self_play).back().future ==
           records.back().future);
    const ChampionRunResult result = run_champion_generation(champion, {}, options);
    assert(result.games == 2 && result.candidate_illegal == 0);
    assert(result.gate.decision);
    assert(result.gate.decision->decision == kadoka::best::GateDecisionKind::needs_more_games);
    assert(!result.promoted);
    assert(result.candidate.fingerprint() != champion.fingerprint());
}

// { 責務: [session: USI の入力列を処理して出力を返す], 引数: [commands: 入力], 戻り値: [output: 出力全体] }
std::string session(const std::string& commands) {
    std::istringstream input(commands);
    std::ostringstream output;
    assert(run_usi_session(input, output) == 0);
    return output.str();
}

// { 責務: [test_usi_and_package: USI の応答・時間停止・取消・不正局面と、AI Package の manifest を確かめる] }
void test_usi_and_package() {
    const std::string text = session("usi\nisready\nposition startpos moves 7g7f\ngo movetime 0\n");
    assert(text.find("usiok") != std::string::npos && text.find("readyok") != std::string::npos);
    assert(text.find("bestmove ") != std::string::npos && text.find("bestmove resign") == std::string::npos);
    assert(text.find("stop=") != std::string::npos);
    const std::string stopped = session("position startpos\ngo infinite\nstop\nquit\n");
    assert(stopped.find("bestmove ") != std::string::npos);
    assert(session("position startpos moves 1a1b\nquit\n").find("invalid position") != std::string::npos);

    std::ifstream file(KADOKA_DIFFUSEARCH_MANIFEST);
    const std::string json{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    const auto manifest = ai_package::deserialize_preset_manifest(json);
    assert(manifest.id == "dare_mo_shiranai_sekai");
}

} // namespace

// { 責務: [main: 拡張部分の試験を順に実行する], 戻り値: [exit_code: 成功は 0] }
int main() {
    test_history();
    test_consistency();
    test_champion();
    test_usi_and_package();
    return 0;
}
