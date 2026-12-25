#include "kadoka/mine_fox/experience_store.hpp"
#include "kadoka/mine_fox/exploration_policy.hpp"
#include "kadoka/mine_fox/fox_engine.hpp"
#include "kadoka/mine_fox/fox_league.hpp"
#include "kadoka/mine_fox/learner.hpp"
#include "kadoka/mine_fox/training_runner.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/ai_backend.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::mine_fox;

namespace {

/*
{
  "責務": { "check": "Release build でも検証を省略せず失敗を報告する" },
  "引数": { "condition": "検証結果", "message": "失敗時の説明" },
  "エラー": { "std::runtime_error": "condition が false" }
}
*/
void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(std::string("mine-fox check failed: ") + message);
    }
}

/*
{
  "責務": { "play": "開始局面から USI 着手列を順に適用する" },
  "引数": { "moves": "USI 着手列" },
  "戻り値": { "position": "適用後の局面" },
  "エラー": { "std::runtime_error": "合法でない着手が含まれる" }
}
*/
Position play(const std::vector<std::string>& moves) {
    Position position = Position::startpos();
    for (const std::string& usi : moves) {
        bool found = false;
        for (const Move& move : generate_legal_moves(position)) {
            if (move_to_usi(move) == usi) {
                position = position.after_move(move);
                found = true;
                break;
            }
        }
        check(found, "move must be legal");
    }
    return position;
}

/*
{
  "責務": { "experience": "テスト用の1手ぶんの経験を作る" },
  "引数": { "key": "局面キー", "action": "着手", "outcome": "指した側の結果", "source": "出自" },
  "戻り値": { "experience": "経験" }
}
*/
PositionExperience experience(const std::string& key, const std::string& action, double outcome,
                              ExperienceSource source = ExperienceSource::SelfPlay) {
    PositionExperience result;
    result.position_key = key;
    result.selected_action = action;
    result.outcome = outcome;
    result.source = source;
    return result;
}

/*
{
  "責務": { "test_position_key": "同一局面・異経路の統合と、持ち駒・手番・成りの区別を確かめる" }
}
*/
void test_position_key() {
    const Position a = play({"7g7f", "3c3d", "2g2f", "8c8d"});
    const Position b = play({"2g2f", "8c8d", "7g7f", "3c3d"});
    check(make_position_key(a) == make_position_key(b), "different paths share a key");
    check(make_position_key(a).find('\t') == std::string::npos, "key has no tab");

    const std::string board = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL";
    const Position base = Position::from_sfen(board + " b - 1");
    check(make_position_key(base) == make_position_key(Position::from_sfen(board + " b - 77")), "ply is ignored");
    check(make_position_key(base) != make_position_key(Position::from_sfen(board + " w - 1")), "turn differs");
    check(make_position_key(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1")) !=
              make_position_key(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")),
          "hand differs");
    check(make_position_key(Position::from_sfen("4k4/9/9/9/9/9/9/9/P3K4 b - 1")) !=
              make_position_key(Position::from_sfen("4k4/9/9/9/9/9/9/9/+P3K4 b - 1")),
          "promotion differs");
}

/*
{
  "責務": { "test_store_and_learning": "同一局面への経験集約・出自分離・還元方式の差を確かめる" }
}
*/
void test_store_and_learning() {
    // 異なる棋譜から同じ局面へ来た2経験が1つの記録へ集約される
    ExperienceStore store;
    TabularReturnLearner learner;
    const std::string key = make_position_key(play({"7g7f", "3c3d", "2g2f", "8c8d"}));
    const std::string same = make_position_key(play({"2g2f", "8c8d", "7g7f", "3c3d"}));
    learner.learn(store, std::vector{experience(key, "1g1f", 1.0)});
    learner.learn(store, std::vector{experience(same, "1g1f", 0.0)});
    check(store.records().size() == 1, "same position is one record");
    const Blended q = store.action_value(key, "1g1f", SourceWeights{}, 4.0);
    check(std::fabs(q.value - 0.5) < 1e-9 && q.effective_visits == 2.0, "mean of two experiences");
    check(store.metrics().aggregation_ratio == 2.0 && store.metrics().reuse_ratio == 0.5, "aggregation metrics");

    // 外部棋譜の重みを 0 にすれば、自己生成の見積りへ影響しない
    ExperienceStore split;
    learner.learn(split, std::vector{experience("k", "m", 1.0, ExperienceSource::External)});
    SourceWeights no_external{1.0, 0.0};
    check(split.action_value("k", "m", no_external, 4.0).effective_visits == 0.0, "external weight is separable");
    check(split.action_value("k", "m", SourceWeights{}, 4.0).value > 0.99, "external still recorded");

    // 3手の対局で、先手視点の勝ちを各還元方式へ通す
    const std::vector<PositionExperience> game{experience("s0", "a", 1.0), experience("s1", "b", 0.0),
                                               experience("s2", "c", 1.0)};
    LearnerConfig mc;
    mc.discount = 0.5;
    const std::vector<double> mc_targets = TabularReturnLearner(mc).compute_targets(ExperienceStore{}, game);
    check(std::fabs(mc_targets[2] - 1.0) < 1e-9 && std::fabs(mc_targets[0] - 0.625) < 1e-9, "monte carlo discount");
    LearnerConfig td = mc;
    td.mode = ReturnMode::Td;
    ExperienceStore warm;
    TabularReturnLearner(td).learn(warm, std::vector{experience("s1", "b", 0.0)});
    const std::vector<double> td_targets = TabularReturnLearner(td).compute_targets(warm, game);
    // s1 の V は 0（相手視点）。1手先として反転し 1.0 を 0.5 へ寄せる
    check(std::fabs(td_targets[0] - 0.75) < 1e-9, "td bootstraps from the next value");
    check(std::fabs(td_targets[2] - 1.0) < 1e-9, "td terminal uses outcome");
    LearnerConfig nstep = mc;
    nstep.mode = ReturnMode::NStep;
    nstep.n_step = 2;
    // 2手先 s2 は未知で 0.5。終局に届かないため bootstrap の 0.5 になる
    check(std::fabs(TabularReturnLearner(nstep).compute_targets(warm, game)[0] - 0.5) < 1e-9, "n-step bootstraps");
    nstep.n_step = 3;
    check(std::fabs(TabularReturnLearner(nstep).compute_targets(warm, game)[0] - 0.625) < 1e-9,
          "n-step reaching the end uses outcome");
    bool rejected = false;
    try {
        learner.learn(store, std::vector{experience("k", "m", 2.0)});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "invalid outcome is rejected");
}

/*
{
  "責務": { "test_exploration": "各探索戦略が候補内の手だけを返し、未知局面で探索できることを確かめる" }
}
*/
void test_exploration() {
    for (const ExplorationKind kind :
         {ExplorationKind::Greedy, ExplorationKind::EpsilonGreedy, ExplorationKind::Ucb,
          ExplorationKind::UncertaintyBonus, ExplorationKind::Softmax, ExplorationKind::Mixed}) {
        ExplorationConfig config;
        config.kind = kind;
        ExplorationPolicy policy(config);
        FoxRng rng(7);
        std::vector<CandidateScore> candidates(3);
        candidates[0].q = 0.9;
        candidates[0].visits = 50.0;
        candidates[0].uncertainty = 0.1;
        candidates[1].q = 0.5;
        candidates[2].q = 0.5;
        for (int round = 0; round < 20; ++round) {
            check(policy.decide(candidates, 0.0, rng).index < 3, "index in range");
        }
    }
    // UCB は試行の少ない候補へ bonus を付け、Q が低くても未試行を選べる
    ExplorationConfig ucb;
    ucb.kind = ExplorationKind::Ucb;
    ucb.ucb_c = 2.0;
    std::vector<CandidateScore> candidates(2);
    candidates[0].q = 0.6;
    candidates[0].visits = 1000.0;
    candidates[1].q = 0.4;
    FoxRng rng(1);
    const ExplorationDecision decision = ExplorationPolicy(ucb).decide(candidates, 0.0, rng);
    check(decision.index == 1 && decision.reason == SelectionReason::Explore, "ucb explores unvisited");
    ExplorationConfig greedy;
    greedy.kind = ExplorationKind::Greedy;
    check(ExplorationPolicy(greedy).decide(candidates, 0.0, rng).reason == SelectionReason::Exploit, "greedy exploits");
    bool rejected = false;
    try {
        ExplorationConfig bad;
        bad.temperature = 0.0;
        ExplorationPolicy{bad};
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "invalid exploration config is rejected");
}

/*
{
  "責務": { "test_engine_trace": "合法手のみ選択・未知局面での探索・固有 trace を確かめる" }
}
*/
void test_engine_trace() {
    auto store = std::make_shared<ExperienceStore>("trace-v1");
    FoxEngineConfig config;
    config.exploration.kind = ExplorationKind::Mixed;
    config.exploration.epsilon = 1.0;
    FoxEngine engine(store, config);
    const Position position = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(position);
    bool saw_explore = false;
    for (int round = 0; round < 10; ++round) {
        const SearchResult result = engine.search(position, SearchLimits{});
        bool contained = false;
        for (const Move& move : legal) {
            contained = contained || move_to_usi(move) == move_to_usi(result.best_move);
        }
        check(contained, "selected move is legal");
        saw_explore = saw_explore || engine.last_trace().reason == SelectionReason::Explore;
    }
    check(saw_explore, "unknown position is explored");
    const FoxTrace& trace = engine.last_trace();
    check(trace.position_key == make_position_key(position), "trace key");
    check(trace.candidates.size() == legal.size(), "trace candidates");
    check(trace.model_version == "trace-v1" && !trace.selected_move.empty(), "trace version and selection");
    const std::string json = trace_to_json(trace);
    check(json.find("\"reason\"") != std::string::npos && json.find("exploration_bonus") != std::string::npos,
          "trace json fields");
    // 終局局面では手を返さない
    const SearchResult mated = engine.search(Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1"), SearchLimits{});
    check(mated.info.find("stop=") != std::string::npos, "no move for a terminal position");
}

/*
{
  "責務": { "test_self_play_and_checkpoint": "自己対局での学習・固定 seed の再現性・checkpoint 往復を確かめる" }
}
*/
void test_self_play_and_checkpoint() {
    SelfPlayConfig config;
    config.games = 3;
    config.max_plies = 40;
    config.seed = 11;
    config.learner.mode = ReturnMode::NStep;
    auto first = std::make_shared<ExperienceStore>("sp-v1");
    auto second = std::make_shared<ExperienceStore>("sp-v1");
    const SelfPlayReport report = run_self_play(first, config, Position::startpos());
    run_self_play(second, config, Position::startpos());
    check(report.games == 3 && report.plies > 0, "games were played");
    check(report.black_wins + report.white_wins + report.draws == 3, "all games have a result");
    check(first->generation() == 1 && first->experiences() == report.plies, "learned from self play");
    const std::string text = serialize_checkpoint(*first);
    check(text == serialize_checkpoint(*second), "fixed seed reproduces the checkpoint");

    const ExperienceStore restored = deserialize_checkpoint(text);
    check(serialize_checkpoint(restored) == text, "checkpoint round trip");
    check(restored.model_version() == "sp-v1" && restored.generation() == 1, "checkpoint metadata");
    check(restored.records().size() == first->records().size(), "records restored");

    for (const std::string& broken :
         {std::string("bad\n"), text.substr(0, text.size() - 1), text + "A\tx\t0.5\n",
          std::string("kadoka.mine_fox_checkpoint.v1\nversion\tv\ngeneration\t0\nexperiences\t0\nreused\t0\nA\tm\t0."
                      "5\t0\t0.5\t0\n")}) {
        bool rejected = false;
        try {
            (void)deserialize_checkpoint(broken);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "broken checkpoint is rejected");
    }
}

/*
{
  "責務": { "test_registry_and_comparison": "公式AIとしての Registry 登録と、同条件の対局比較を確かめる" }
}
*/
void test_registry_and_comparison() {
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant participant = register_fox_participant(registry, FoxEngineConfig{}, "v1");
    check(participant.family == kFoxRegistryId && registry.participants().size() == 1, "registered");
    FoxEngineConfig other;
    other.exploration.kind = ExplorationKind::Ucb;
    check(make_fox_participant(other, "v1").id.value != participant.id.value, "config changes the id");
    check(make_fox_participant(FoxEngineConfig{}, "v2").id.value != participant.id.value, "version changes the id");
    bool duplicate = false;
    try {
        register_fox_participant(registry, FoxEngineConfig{}, "v1");
    } catch (const std::invalid_argument&) {
        duplicate = true;
    }
    check(duplicate, "duplicate id is rejected");

    auto left = std::make_shared<ExperienceStore>();
    auto right = std::make_shared<ExperienceStore>();
    FoxEngine fox(left, FoxEngineConfig{});
    FoxEngine rival(right, FoxEngineConfig{});
    kadoka::shogi::runtime::MatchLimits limits;
    limits.max_plies = 60;
    const ComparisonReport report = run_comparison(fox, rival, 2, Position::startpos(), limits);
    check(report.games == 2 && report.fox_wins + report.opponent_wins + report.draws == 2, "comparison totals");
    check(report.fox_illegal == 0 && report.opponent_illegal == 0, "no illegal output");
}

/*
{
  "責務": { "test_fox_manifest": "AI Package の manifest が検証を通り、個体と同じ設定 hash で往復できることを確かめる" }
}
*/
void test_fox_manifest() {
    const kadoka::best::KadokaBestManifest manifest = make_fox_manifest(FoxEngineConfig{}, "v1");
    check(kadoka::best::validate_manifest(manifest).empty(), "fox manifest validates");
    check(manifest.model && manifest.model->id == kFoxRegistryId && manifest.model->version == "v1",
          "manifest refers to the fox model");
    const kadoka::best::Participant participant = make_fox_participant(FoxEngineConfig{}, "v1");
    check(manifest.config_hash == participant.search_config_hash, "manifest hash matches the participant hash");
    const std::string json = kadoka::best::serialize_manifest(manifest);
    const kadoka::best::KadokaBestManifest restored = kadoka::best::deserialize_manifest(json);
    check(kadoka::best::serialize_manifest(restored) == json, "manifest round-trips");
    FoxEngineConfig other;
    other.exploration.kind = ExplorationKind::Ucb;
    check(make_fox_manifest(other, "v1").config_hash != manifest.config_hash, "config changes the manifest hash");
    bool rejected = false;
    try {
        (void)make_fox_manifest(FoxEngineConfig{}, "");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "empty model version is rejected");
}

/*
{
  "責務": { "test_training_runner": "1コア指定の runner 受け口が学習と checkpoint 出力を行い、他のコア数を拒否する" },
  "処理": [
    "cores が 2 の依頼を拒否することを確かめる",
    "cores が 1 の依頼で自己対局し、checkpoint が復元できることを確かめる"
  ],
  "エラー": { "std::runtime_error": "検証が失敗した" }
}
*/
void test_training_runner() {
    TrainingRunnerRequest request;
    request.self_play.games = 2;
    request.self_play.max_plies = 30;
    request.self_play.seed = 5;
    auto store = std::make_shared<ExperienceStore>("runner-v1");
    request.cores = 2;
    bool rejected = false;
    try {
        static_cast<void>(run_training_via_runner(store, request, Position::startpos()));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && store->generation() == 0, "multi-core request is rejected before learning (#504)");

    request.cores = 1;
    const TrainingRunnerResult result = run_training_via_runner(store, request, Position::startpos());
    check(result.report.games == 2 && result.report.plies > 0, "runner played self-play games");
    check(store->generation() == 1 && !result.checkpoint.empty(), "runner learned and emitted a checkpoint");
    const ExperienceStore restored = deserialize_checkpoint(result.checkpoint);
    check(restored.records().size() == store->records().size(), "runner checkpoint restores records");
}

/*
{
  "責務": { "test_player_api_backend": "コンを NativeEngineBackend 経由の AIBackend として呼び、合法手を返すことを確かめる" },
  "処理": [
    "コンを既存の NativeEngineBackend で包み、名前と種別を確かめる",
    "開始局面で decide を呼び、返った手が Core の合法手に含まれることを確かめる"
  ],
  "エラー": { "std::runtime_error": "検証が失敗した" }
}
*/
void test_player_api_backend() {
    auto store = std::make_shared<ExperienceStore>("backend-v1");
    FoxEngine engine(store, FoxEngineConfig{});
    kadoka::shogi::runtime::NativeEngineBackend backend(engine);
    check(backend.kind() == kadoka::shogi::runtime::AIBackendKind::Native, "backend kind is native");
    check(backend.name() == std::string(kFoxRegistryId), "backend name is the registry id");
    const Position position = Position::startpos();
    const SearchResult result = backend.decide(position, SearchLimits{});
    bool legal = false;
    for (const Move& move : generate_legal_moves(position)) {
        legal = legal || move_to_usi(move) == move_to_usi(result.best_move);
    }
    check(legal, "backend returns a legal move");
}

} // namespace

/*
{
  "責務": { "main": "コンの全テストを実行する" },
  "戻り値": { "exit_code": "成功なら 0、失敗なら 1" }
}
*/
int main() {
    try {
        test_position_key();
        test_store_and_learning();
        test_exploration();
        test_engine_trace();
        test_self_play_and_checkpoint();
        test_registry_and_comparison();
        test_fox_manifest();
        test_training_runner();
        test_player_api_backend();
    } catch (const std::exception& error) {
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
    return 0;
}
