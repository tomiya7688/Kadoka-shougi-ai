#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/ai_package/sandbox_policy.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/best/champion_gate.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/katai/katai_package.hpp"
#include "kadoka/katai/katai_profile.hpp"
#include "kadoka/katai/katai_selector.hpp"
#include "kadoka/katai/katai_usi.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::Evaluator;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::katai::choose_move;
using kadoka::katai::KataiConfig;
using kadoka::katai::KataiDecision;
using kadoka::katai::run_usi_session;
using kadoka::shogi::Position;

// {
//   責務: [require: Releaseでも検査条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [ShallowEvaluator: 根の局面だけ0、それ以外の手数の局面は-500とする評価関数（全手が危険になる検査用）],
//   処理: [1: 局面の手数が根と同じなら0を返す] [2: 違えば-500を返す],
//   フィールド: [root_ply_: 根の局面の手数]
// }
class ShallowEvaluator final : public Evaluator {
  public:
    // {
    //   責務: [ShallowEvaluator: 根の手数を指定して作る],
    //   引数: [root_ply: 根の局面の手数],
    //   戻り値: [evaluator: 作った評価関数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit ShallowEvaluator(std::uint32_t root_ply) : root_ply_(root_ply) {}

    // {
    //   責務: [evaluate: 根の手数なら0、違えば-500を返す],
    //   引数: [position: 評価する局面],
    //   戻り値: [score: 評価値],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int evaluate(const Position& position) const override {
        return position.ply() == root_ply_ ? 0 : -500;
    }

  private:
    std::uint32_t root_ply_;
};

// {
//   責務: [test_proof_mate_in_one: 相手に応手が無くなる打ちを、証明勝ちとして選ぶことを確かめる],
//   処理: [1: 後手玉1一、先手の金の持ち駒と歩の無い局面を作る] [2: 選んだ手を指した後に相手の合法手が無いか確かめる] [3: 理由が proof_win か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_proof_mate_in_one() {
    const MaterialEvaluator evaluator;
    // 先手の持ち駒に金。2二へ金を打つと、後手玉1一は王手になり、逃げ場が無い（2二の金は先手の2三の香が守る）。
    const Position position = Position::from_sfen("8k/9/7L1/9/9/9/9/9/K8 b G 1");
    const KataiDecision decision = choose_move(position, evaluator, KataiConfig{});
    require(decision.reason == "proof_win", "mate in one must be a proof_win, got " + decision.reason);
    require(decision.move.has_value(), "proof_win must return a move");
    const Position after = position.after_move(*decision.move);
    require(kadoka::shogi::generate_legal_moves(after).empty(), "the chosen move must leave no reply");
}

// {
//   責務: [test_no_legal_move: 合法手が無い局面では手を返さず no_legal_move とすることを確かめる],
//   処理: [1: 後手玉が詰んでいる局面で選ぶ] [2: 手が無く理由が no_legal_move かを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_no_legal_move() {
    const MaterialEvaluator evaluator;
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    const KataiDecision decision = choose_move(mated, evaluator, KataiConfig{});
    require(!decision.move.has_value(), "mated position must have no move");
    require(decision.reason == "no_legal_move", "reason must be no_legal_move, got " + decision.reason);
}

// {
//   責務: [test_prefers_safe_capture: 駒を取る手を、危険手を除いた安全な手として選ぶことを確かめる],
//   処理: [1: 飛車で角を取れる局面で選ぶ] [2: 5五から5八への手が選ばれるか確かめる] [3: 理由が safe か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_prefers_safe_capture() {
    const MaterialEvaluator evaluator;
    const Position position = Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1");
    const KataiDecision decision = choose_move(position, evaluator, KataiConfig{});
    require(decision.move.has_value(), "capture position must have a move");
    require(kadoka::shogi::move_to_usi(*decision.move) == "5e5h",
            "must capture the bishop, got " + kadoka::shogi::move_to_usi(*decision.move));
    require(decision.reason == "safe", "reason must be safe, got " + decision.reason);
    require(decision.safe_count >= 1, "safe_count must count the safe moves");
    require(decision.candidates.size() == kadoka::shogi::generate_legal_moves(position).size(),
            "candidates must cover every legal move");
}

// {
//   責務: [test_least_bad_when_all_unsafe: 全手が危険でも投了せず、least-bad の合法手を返すことを確かめる],
//   処理: [1: 根の手数と違う局面を-500とする評価関数で選ぶ] [2: 理由が least_bad で、危険手が0件であることを確かめる] [3: 返した手が合法手か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_least_bad_when_all_unsafe() {
    const Position position = Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1");
    const ShallowEvaluator evaluator(position.ply());
    const KataiDecision decision = choose_move(position, evaluator, KataiConfig{});
    require(decision.reason == "least_bad", "all-unsafe must be least_bad, got " + decision.reason);
    require(decision.safe_count == 0, "no move may be safe in this fixture");
    require(decision.move.has_value(), "least_bad must still return a move");
    bool legal = false;
    for (const auto& move : kadoka::shogi::generate_legal_moves(position))
        legal = legal || kadoka::shogi::move_to_usi(move) == kadoka::shogi::move_to_usi(*decision.move);
    require(legal, "least_bad move must be legal");
}

// {
//   責務: [test_deterministic: 同じ局面と設定で2回選ぶと、手と理由と候補が一致することを確かめる],
//   処理: [1: 同じ局面で2回選ぶ] [2: 手・理由・候補の危険度を比べる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_deterministic() {
    const MaterialEvaluator evaluator;
    const Position position = Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1");
    const KataiDecision first = choose_move(position, evaluator, KataiConfig{});
    const KataiDecision second = choose_move(position, evaluator, KataiConfig{});
    require(first.move.has_value() && second.move.has_value(), "both runs must return a move");
    require(kadoka::shogi::move_to_usi(*first.move) == kadoka::shogi::move_to_usi(*second.move),
            "same input must choose the same move");
    require(first.reason == second.reason, "same input must give the same reason");
    require(first.candidates.size() == second.candidates.size(), "candidate counts must match");
    for (std::size_t i = 0; i < first.candidates.size(); ++i) {
        require(first.candidates[i].risk == second.candidates[i].risk, "risk must match between runs");
        require(first.candidates[i].normal == second.candidates[i].normal, "normal must match between runs");
    }
}

// {
//   責務: [test_invalid_config_throws: 範囲外の設定を invalid_argument で拒むことを確かめる],
//   処理: [1: 深さ0・CVaR割合0・非有限の重み・負の閾値を順に与える] [2: いずれも invalid_argument になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒まれなければruntime_error]
// }
void test_invalid_config_throws() {
    const MaterialEvaluator evaluator;
    const Position position = Position::startpos();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    std::vector<KataiConfig> bad_configs;
    KataiConfig depth_zero;
    depth_zero.depth = 0;
    bad_configs.push_back(depth_zero);
    KataiConfig cvar_zero;
    cvar_zero.cvar_alpha = 0.0;
    bad_configs.push_back(cvar_zero);
    KataiConfig nan_weight;
    nan_weight.normal_weight = nan;
    bad_configs.push_back(nan_weight);
    KataiConfig negative_loss;
    negative_loss.unsafe_loss = -1.0;
    bad_configs.push_back(negative_loss);
    for (const KataiConfig& config : bad_configs) {
        bool thrown = false;
        try {
            (void)choose_move(position, evaluator, config);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "invalid config must throw invalid_argument");
    }
}

// {
//   責務: [test_usi_session: USI の応答（usi・isready・position・go・bestmove・詰み・投了）を確かめる],
//   処理: [1: startpos で go depth 1 を流す] [2: 証明勝ちの局面で bestmove G*2b が出るか確かめる] [3: 詰みの局面で resign が出るか確かめる] [4: 応答の語を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_usi_session() {
    std::istringstream handshake("usi\nisready\nposition startpos\ngo depth 1\nquit\n");
    std::ostringstream out;
    require(run_usi_session(handshake, out, KataiConfig{}) == 0, "session must end with status 0");
    const std::string text = out.str();
    require(text.find("usiok") != std::string::npos, "usi must answer usiok");
    require(text.find("readyok") != std::string::npos, "isready must answer readyok");
    require(text.find("bestmove ") != std::string::npos && text.find("bestmove resign") == std::string::npos,
            "go from startpos must answer a move");

    std::istringstream mate("position sfen 8k/9/7L1/9/9/9/9/9/K8 b G 1\ngo\nquit\n");
    std::ostringstream mate_out;
    run_usi_session(mate, mate_out, KataiConfig{});
    require(mate_out.str().find("bestmove G*2b") != std::string::npos, "mate in one must answer bestmove G*2b");

    std::istringstream mated("position sfen 8k/7G1/7L1/9/9/9/9/9/K8 w - 1\ngo\nquit\n");
    std::ostringstream mated_out;
    run_usi_session(mated, mated_out, KataiConfig{});
    require(mated_out.str().find("bestmove resign") != std::string::npos, "mated position must answer resign");
}

// {
//   責務: [test_usi_rejects_illegal_move: 合法手でない指し手を info string で報告し、セッションを続けることを確かめる],
//   処理: [1: 不正な指し手を含む position を流す] [2: error の報告が出るか確かめる] [3: 続く go に応答するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_usi_rejects_illegal_move() {
    std::istringstream input("position startpos moves 9z9y\ngo depth 1\nquit\n");
    std::ostringstream out;
    run_usi_session(input, out, KataiConfig{});
    require(out.str().find("info string error") != std::string::npos, "illegal move must be reported");
    require(out.str().find("bestmove") != std::string::npos, "session must continue after an error");
}

// {
//   責務: [test_only_move: 合法手が1つだけの局面で、評価せずにその手を返すことを確かめる],
//   処理: [1: 後手玉1一だけが金に取れる局面を作る] [2: 合法手が1手だと確かめる] [3: 理由が only_move で手が1a2bか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_only_move() {
    const MaterialEvaluator evaluator;
    // 後手玉1一、先手金2二（王手）。後手玉は金を取る（1一から2二）以外に動けない。
    const Position position = Position::from_sfen("8k/7G1/9/9/9/9/9/9/K8 w - 1");
    require(kadoka::shogi::generate_legal_moves(position).size() == 1, "fixture must have exactly one legal move");
    const KataiDecision decision = choose_move(position, evaluator, KataiConfig{});
    require(decision.reason == "only_move", "one legal move must be only_move, got " + decision.reason);
    require(decision.move.has_value() && kadoka::shogi::move_to_usi(*decision.move) == "1a2b",
            "only move must be 1a2b");
    require(decision.candidates.empty(), "only_move must not evaluate candidates");
}

// {
//   責務: [test_seeded_choice_is_reproducible: seed つきの抽選が同じ入力で同じ手になることを確かめる],
//   処理: [1: 同じ局面と同じ seed で2回選ぶ] [2: 手が一致するか確かめる] [3: 理由が safe か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_seeded_choice_is_reproducible() {
    const MaterialEvaluator evaluator;
    const Position position = Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1");
    KataiConfig config;
    config.random_seed = 7;
    config.random_threshold = 1000.0;
    const KataiDecision first = choose_move(position, evaluator, config);
    const KataiDecision second = choose_move(position, evaluator, config);
    require(first.move.has_value() && second.move.has_value(), "seeded choice must return a move");
    require(kadoka::shogi::move_to_usi(*first.move) == kadoka::shogi::move_to_usi(*second.move),
            "same seed and position must choose the same move");
    require(first.reason == "safe", "seeded choice on a safe position must stay safe");
}

// {
//   責務: [test_manifest_roundtrip_keeps_config: AI Package の manifest に保存した設定（seed を含む）が再読込で同じに戻ることを確かめる],
//   処理: [1: seed つきの設定から AI Package を作る] [2: manifest を直列化して読み直す] [3: 設定が一致するか確かめる] [4: manifest と権限を検査する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_manifest_roundtrip_keeps_config() {
    KataiConfig config;
    config.random_seed = 1234567890123ULL;
    config.cvar_alpha = 0.2;
    config.selection_mode = kadoka::katai::SelectionMode::fused;
    const kadoka::katai::KataiPackage package = kadoka::katai::make_katai_package(config);
    require(kadoka::best::validate_manifest(package.manifest).empty(), "katai manifest must validate");
    require(kadoka::shogi::ai_package::validate_manifest_permissions(package.permissions).empty(),
            "katai permissions must validate");
    const std::string text = kadoka::best::serialize_manifest(package.manifest);
    const kadoka::best::KadokaBestManifest reloaded = kadoka::best::deserialize_manifest(text);
    const KataiConfig restored = kadoka::katai::config_from_manifest(reloaded);
    require(restored.random_seed == config.random_seed, "seed must be restored from the manifest");
    require(restored.cvar_alpha == config.cvar_alpha, "cvar_alpha must be restored");
    require(restored.selection_mode == config.selection_mode, "selection_mode must be restored");
    require(restored.unsafe_loss == config.unsafe_loss, "unsafe_loss must be restored");
    require(reloaded.config_hash == package.manifest.config_hash, "config hash must survive the roundtrip");
}

// {
//   責務: [test_sandbox_denies_by_default: かたいやつのサンドボックス方針が既定拒否で、拒否の強制を要求することを確かめる],
//   処理: [1: 既定の AI Package から方針を作る] [2: ネットワーク等が拒否されているか確かめる] [3: 拒否の強制が要求に入るか確かめる] [4: 同じ権限から同じ方針になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_sandbox_denies_by_default() {
    const kadoka::katai::KataiPackage package = kadoka::katai::make_katai_package(KataiConfig{});
    const kadoka::shogi::ai_package::SandboxPolicy policy = kadoka::katai::katai_sandbox_policy(package);
    // ネットワーク・子プロセス・GPU・ネイティブライブラリは要求しないので、既定拒否のまま。
    require(!policy.network.allowed && !policy.child_process.allowed && !policy.gpu.allowed &&
                !policy.native_library.allowed,
            "katai must deny network, child process, gpu and native library by default");
    // 拒否の項目は backend の強制が必要になる（強制できる backend は未実装。依存として欠落リストに記録）。
    const std::vector<kadoka::shogi::ai_package::SandboxFeature> required =
        kadoka::shogi::ai_package::required_enforcement(policy);
    require(std::find(required.begin(), required.end(), kadoka::shogi::ai_package::SandboxFeature::network) !=
                required.end(),
            "denied network must require enforcement");
    require(std::find(required.begin(), required.end(),
                      kadoka::shogi::ai_package::SandboxFeature::allowlist_contents) == required.end(),
            "katai has no allowlist contents to enforce");
    require(policy == kadoka::katai::katai_sandbox_policy(package), "policy must be reproducible");
}

// {
//   責務: [test_registers_participant: かたいやつを競技 Registry へ登録し、ID で見つけられることを確かめる],
//   処理: [1: Registry へ登録する] [2: 同じ設定の個体 ID で検索する] [3: 直列化して読み直しても残ることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_registers_participant() {
    kadoka::best::ParticipantRegistry registry;
    kadoka::katai::register_katai(registry, KataiConfig{});
    const kadoka::best::Participant expected =
        kadoka::katai::katai_participant(kadoka::katai::make_katai_package(KataiConfig{}).manifest);
    require(registry.find(expected.id) != nullptr, "registered katai must be found by its id");
    const kadoka::best::ParticipantRegistry reloaded =
        kadoka::best::deserialize_registry(kadoka::best::serialize_registry(registry));
    require(reloaded.find(expected.id) != nullptr, "katai must survive the registry roundtrip");
}

// {
//   責務: [test_forced_win_and_seed_option: 強制勝ちの報告と、USI の RandomSeed 設定を確かめる],
//   処理: [1: 詰みの局面で詰ませる手が強制勝ちと報告されるか確かめる] [2: 勝ち変換を外すと強制勝ちが付かないか確かめる] [3: RandomSeed を 0 で受け付け、不正な値は報告するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_forced_win_and_seed_option() {
    const MaterialEvaluator evaluator;
    const Position mate = Position::from_sfen("8k/9/7L1/9/9/9/9/9/K8 b G 1");
    const KataiDecision with_detect = choose_move(mate, evaluator, KataiConfig{});
    bool mate_flagged = false;
    for (const kadoka::katai::CandidateReport& report : with_detect.candidates)
        mate_flagged = mate_flagged || (report.proof_win && report.forced_win);
    require(mate_flagged, "the mating drop must be reported as a forced win");
    KataiConfig without = KataiConfig{};
    without.detect_forced_win = false;
    const KataiDecision no_detect =
        choose_move(Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1"), evaluator, without);
    for (const kadoka::katai::CandidateReport& report : no_detect.candidates)
        require(!report.forced_win || report.proof_win, "without detection only proof wins may be forced");

    std::istringstream seeded("setoption name RandomSeed value 0\ngo depth 1\nquit\n");
    std::ostringstream seeded_out;
    run_usi_session(seeded, seeded_out, KataiConfig{});
    require(seeded_out.str().find("error") == std::string::npos, "RandomSeed 0 must be accepted");
    std::istringstream bad("setoption name RandomSeed value x\nquit\n");
    std::ostringstream bad_out;
    run_usi_session(bad, bad_out, KataiConfig{});
    require(bad_out.str().find("invalid RandomSeed") != std::string::npos, "invalid RandomSeed must be reported");
}

// {
//   責務: [test_profile_and_gate: 防御 Profile の指標と Champion/Candidate gate の判定を確かめる],
//   処理: [1: 固定 benchmark で指標を測る] [2: 指標が0以上1以下で、詰み局面が除かれるか確かめる] [3: 同じ指標は昇格しないことを確かめる] [4: 危険手が増えた候補は昇格しないことを確かめる] [5: 強制勝ち率だけ良い候補は昇格することを確かめる] [6: 測定数不足は判定しないことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_profile_and_gate() {
    const MaterialEvaluator evaluator;
    const std::vector<kadoka::katai::BenchmarkCase> cases = kadoka::katai::default_benchmark_set();
    require(cases.size() == 8, "fixed benchmark must have 8 cases");
    const kadoka::katai::ProfileMetrics measured = kadoka::katai::measure_profile(cases, evaluator, KataiConfig{});
    require(measured.cases == 8 && measured.measured == 7, "the mated case must not be measured");
    for (const double rate : {measured.major_blunder_rate, measured.catastrophic_rate, measured.forced_win_rate}) {
        require(rate >= 0.0 && rate <= 1.0, "rates must be in [0, 1]");
    }
    require(measured.forced_win_rate > 0.0, "the mate drop must be counted as a forced win");

    kadoka::katai::ProfileMetrics champion;
    champion.cases = 10;
    champion.measured = 10;
    champion.major_blunder_rate = 0.1;
    champion.catastrophic_rate = 0.05;
    champion.forced_win_rate = 0.2;
    require(kadoka::katai::judge_candidate(champion, champion, 5).verdict == kadoka::katai::GateVerdict::keep_champion,
            "an equal candidate must not be promoted");
    kadoka::katai::ProfileMetrics blunder = champion;
    blunder.forced_win_rate = 0.9;
    blunder.major_blunder_rate = 0.2;
    require(kadoka::katai::judge_candidate(champion, blunder, 5).verdict == kadoka::katai::GateVerdict::keep_champion,
            "a candidate with more blunders must not be promoted even when it wins more");
    kadoka::katai::ProfileMetrics wins = champion;
    wins.forced_win_rate = 0.3;
    const kadoka::katai::GateResult promoted = kadoka::katai::judge_candidate(champion, wins, 5);
    require(promoted.verdict == kadoka::katai::GateVerdict::promote, "a safe win improvement must be promoted");
    require(kadoka::katai::judge_candidate(champion, wins, 50).verdict == kadoka::katai::GateVerdict::needs_more_cases,
            "too few measured cases must not be judged");
    require(kadoka::katai::regression_report(champion, wins, promoted).find("判定: promote") != std::string::npos,
            "the report must show the verdict");
}

// {
//   責務: [greedy_move: 自分の手の直後の静的評価だけで最大の手を求める（一見安全に見える手の検査用）],
//   処理: [1: 合法手ごとに、手の直後の局面の評価を手番側の視点にする] [2: 最大の手を返す],
//   引数: [position: 局面] [evaluator: 評価関数],
//   戻り値: [move: 最大の手（合法手が無ければ空）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<kadoka::shogi::Move> greedy_move(const Position& position, const Evaluator& evaluator) {
    std::optional<kadoka::shogi::Move> best;
    int best_value = std::numeric_limits<int>::min();
    for (const kadoka::shogi::Move& move : kadoka::shogi::generate_legal_moves(position)) {
        // 手の直後は相手の手番なので、符号を反転して自分の視点にする
        const int value = -static_cast<int>(evaluator.evaluate(position.after_move(move)));
        if (value > best_value) {
            best_value = value;
            best = move;
        }
    }
    return best;
}

// {
//   責務: [test_benchmark_kinds_verified: 追加した benchmark の種類が、既存の合法手判定と選択結果で確かめた性質を満たすか確かめる],
//   処理: [1: 王手が続く局面は、王手になる合法手が2件以上で、詰みが無いことを確かめる] [2: 一見安全な局面と勝勢の局面は、自分の手だけで最大の手が危険で、選んだ手が安全で別の手であることを確かめる] [3: 勝勢の局面は持ち駒で先手が有利なことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_benchmark_kinds_verified() {
    const MaterialEvaluator evaluator;
    const std::vector<kadoka::katai::BenchmarkCase> cases = kadoka::katai::default_benchmark_set();
    const auto find_case = [&cases](const std::string& name) {
        for (const kadoka::katai::BenchmarkCase& benchmark : cases) {
            if (benchmark.name == name)
                return benchmark;
        }
        throw std::runtime_error("benchmark case is missing: " + name);
    };
    const kadoka::katai::BenchmarkCase checks = find_case("king_checks");
    const Position checks_position = Position::from_sfen(checks.sfen);
    require(!kadoka::shogi::is_in_check(checks_position, checks_position.side_to_move()),
            "the mover must not be in check in the checking case");
    std::size_t checking_moves = 0;
    for (const kadoka::shogi::Move& move : kadoka::shogi::generate_legal_moves(checks_position)) {
        const Position after = checks_position.after_move(move);
        if (kadoka::shogi::is_in_check(after, after.side_to_move()))
            ++checking_moves;
    }
    require(checking_moves >= 2, "the checking case must have at least two checking moves");
    require(choose_move(checks_position, evaluator, KataiConfig{}).reason != "proof_win",
            "the checking case must not be a mate");

    for (const char* name : {"refuted_look", "winning_push"}) {
        const Position position = Position::from_sfen(find_case(name).sfen);
        const std::optional<kadoka::shogi::Move> greedy = greedy_move(position, evaluator);
        require(greedy.has_value(), "the refuted cases must have legal moves");
        const KataiDecision decision = choose_move(position, evaluator, KataiConfig{});
        require(decision.move.has_value() &&
                    kadoka::shogi::move_to_usi(*decision.move) != kadoka::shogi::move_to_usi(*greedy),
                "the selector must not choose the greedy move in the refuted cases");
        bool greedy_unsafe = false;
        bool chosen_safe = false;
        for (const kadoka::katai::CandidateReport& report : decision.candidates) {
            if (kadoka::shogi::move_to_usi(report.move) == kadoka::shogi::move_to_usi(*greedy))
                greedy_unsafe = report.unsafe;
            if (kadoka::shogi::move_to_usi(report.move) == kadoka::shogi::move_to_usi(*decision.move))
                chosen_safe = !report.unsafe;
        }
        require(greedy_unsafe, "the greedy move must be unsafe in the refuted cases");
        require(chosen_safe, "the chosen move must be safe in the refuted cases");
    }
    const Position winning = Position::from_sfen(find_case("winning_push").sfen);
    require(winning.hand_count(kadoka::shogi::Color::Black, kadoka::shogi::PieceType::Rook) == 1,
            "the winning case must have a rook in hand for the mover");
    require(evaluator.evaluate(winning) > 0, "the winning case must be ahead for the mover");
}

// {
//   責務: [test_game_records_and_gate: 対局記録から千日手・生存手数・勝敗を求め、Profile から昇格ゲートへ渡せるか確かめる],
//   処理: [1: 12手の王の往復で千日手になることと、非合法手が拒否されることを確かめる] [2: 4局の内訳と平均の生存手数・千日手率を確かめる] [3: 同じ指標は昇格せず、危険手が増えた候補は昇格しないことを確かめる] [4: 対局数不足は追加対局にすることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_game_records_and_gate() {
    using kadoka::katai::GameRecord;
    const std::vector<std::string> shuffle = {"5i5h", "5a5b", "5h5i", "5b5a", "5i5h", "5a5b",
                                              "5h5i", "5b5a", "5i5h", "5a5b", "5h5i", "5b5a"};
    GameRecord repeated;
    repeated.usi_moves = shuffle;
    repeated.result = kadoka::league::GameResult::draw;
    const kadoka::katai::GameDigest digest = kadoka::katai::digest_game(repeated);
    require(digest.plies == 12 && digest.repetition, "the king shuffle must be a four-fold repetition after 12 plies");

    GameRecord short_game;
    short_game.usi_moves = {"7g7f", "3c3d"};
    require(!kadoka::katai::digest_game(short_game).repetition, "a short game must not be a repetition");

    GameRecord illegal;
    illegal.usi_moves = {"5i5a"};
    bool rejected = false;
    try {
        static_cast<void>(kadoka::katai::digest_game(illegal));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "an illegal move in a record must be rejected");

    GameRecord win_black = short_game;
    win_black.result = kadoka::league::GameResult::black_win;
    GameRecord loss_black = short_game;
    loss_black.result = kadoka::league::GameResult::white_win;
    GameRecord win_white = short_game;
    win_white.result = kadoka::league::GameResult::white_win;
    win_white.model_played_black = false;
    const std::vector<GameRecord> records = {repeated, win_black, loss_black, win_white};
    const kadoka::katai::MatchTally tally = kadoka::katai::tally_game_records(records);
    require(tally.wins == 2 && tally.losses == 1 && tally.draws == 1, "the tally must be seen from the model");

    kadoka::katai::ProfileMetrics metrics;
    kadoka::katai::attach_game_records(metrics, records);
    require(metrics.survival_moves.has_value() && std::abs(*metrics.survival_moves - 4.5) < 1e-9,
            "the mean survival must be the mean plies of the records");
    require(metrics.repetition_rate.has_value() && std::abs(*metrics.repetition_rate - 0.25) < 1e-9,
            "the repetition rate must be the share of repeated games");
    kadoka::katai::attach_game_records(metrics, {});
    require(!metrics.survival_moves.has_value() && !metrics.repetition_rate.has_value(),
            "without records these metrics must be unmeasured");

    const MaterialEvaluator evaluator;
    const kadoka::katai::ProfileMetrics champion_metrics =
        kadoka::katai::measure_profile(kadoka::katai::default_benchmark_set(), evaluator, KataiConfig{});
    kadoka::best::ArtifactReference champion_id{"katai-champion", "1"};
    kadoka::best::ArtifactReference candidate_id{"katai-candidate", "1"};
    const kadoka::best::EvaluationSummary champion_summary =
        kadoka::katai::to_evaluation_summary(champion_id, champion_metrics, {5, 5, 0}, 1500.0);
    const kadoka::best::EvaluationSummary candidate_summary =
        kadoka::katai::to_evaluation_summary(candidate_id, champion_metrics, {6, 4, 0}, 1500.0);
    require(candidate_summary.games == 10 && candidate_summary.metrics.count("catastrophic_rate") == 1,
            "the summary must carry the games and the measured metrics");
    const kadoka::best::GateEvaluation promoted =
        kadoka::katai::evaluate_katai_gate(champion_summary, candidate_summary, 5);
    require(promoted.issues.empty() && promoted.decision.has_value() &&
                promoted.decision->decision == kadoka::best::GateDecisionKind::promote,
            "a safe winning candidate must be promoted through the gate");
    const kadoka::best::GateEvaluation starved =
        kadoka::katai::evaluate_katai_gate(champion_summary, candidate_summary, 20);
    require(starved.decision.has_value() &&
                starved.decision->decision == kadoka::best::GateDecisionKind::needs_more_games,
            "too few games must be reported as needing more games");

    kadoka::katai::ProfileMetrics blunder = champion_metrics;
    blunder.major_blunder_rate = champion_metrics.major_blunder_rate + 0.5;
    const kadoka::best::EvaluationSummary blunder_summary =
        kadoka::katai::to_evaluation_summary(candidate_id, blunder, {6, 4, 0}, 1500.0);
    const kadoka::best::GateEvaluation refused =
        kadoka::katai::evaluate_katai_gate(champion_summary, blunder_summary, 5);
    require(refused.decision.has_value() && refused.decision->decision != kadoka::best::GateDecisionKind::promote,
            "a candidate with more blunders must not be promoted even when it wins more");
}

// {
//   責務: [test_league_schedule: かたいやつの複数の設定を競技 Registry へ登録し、対局カードに含まれることを確かめる],
//   処理: [1: 既定の設定と、辞書順を外した設定を登録する] [2: 対局カードを作る] [3: 両方の個体が先後の対局に入るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_league_schedule() {
    kadoka::best::ParticipantRegistry registry;
    kadoka::katai::register_katai(registry, KataiConfig{});
    KataiConfig fused;
    fused.selection_mode = kadoka::katai::SelectionMode::fused;
    kadoka::katai::register_katai(registry, fused);
    require(registry.participants().size() == 2, "two katai variants must be registered");
    const std::vector<kadoka::league::MatchConfig> matches = kadoka::katai::katai_league_schedule(registry, 42);
    require(!matches.empty(), "the schedule must contain match cards");
    bool first_seen = false;
    bool second_seen = false;
    for (const auto& match : matches) {
        require(!(match.black == match.white), "a match must pair two different participants");
        first_seen = first_seen || match.black.value == registry.participants().begin()->first ||
                     match.white.value == registry.participants().begin()->first;
        second_seen = second_seen || match.black.value == std::next(registry.participants().begin())->first ||
                      match.white.value == std::next(registry.participants().begin())->first;
    }
    require(first_seen && second_seen, "both katai variants must play in the schedule");
}

// {
//   責務: [test_profile_metrics_and_deep_win: 過剰防御・時間・Elo（未測定を含む）と、深い勝ち変換の予算の扱いを確かめる],
//   処理: [1: 既定の設定で指標を測り、Elo と生存手数が未測定のままか確かめる] [2: 対局結果から Elo を求め、対局が無ければ未測定か確かめる] [3: 予算を1にすると未検出が数えられ、報告に未測定が出ることを確かめる] [4: 深さ3でも詰ませる打ちが強制勝ちか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_profile_metrics_and_deep_win() {
    const MaterialEvaluator evaluator;
    const std::vector<kadoka::katai::BenchmarkCase> cases = kadoka::katai::default_benchmark_set();
    kadoka::katai::ProfileMetrics metrics = kadoka::katai::measure_profile(cases, evaluator, KataiConfig{});
    require(metrics.over_defense_rate >= 0.0 && metrics.over_defense_rate <= 1.0,
            "over-defense rate must be in [0, 1]");
    require(metrics.mean_inference_ms >= 0.0, "inference time must be measured");
    require(!metrics.elo.has_value() && !metrics.survival_moves.has_value() && !metrics.repetition_rate.has_value(),
            "without match records these metrics must be unmeasured");
    kadoka::katai::attach_match_results(metrics, kadoka::katai::MatchTally{6, 4, 0});
    require(metrics.elo.has_value() && *metrics.elo > 0.0, "a winning record must give a positive elo");
    kadoka::katai::attach_match_results(metrics, kadoka::katai::MatchTally{0, 0, 0});
    require(!metrics.elo.has_value(), "no games must stay unmeasured");
    require(kadoka::katai::regression_report(metrics, metrics, kadoka::katai::GateResult{}).find("未測定") !=
                std::string::npos,
            "the report must say unmeasured for missing metrics");

    KataiConfig tight;
    tight.win_search_budget = 1;
    const kadoka::katai::ProfileMetrics starved = kadoka::katai::measure_profile(cases, evaluator, tight);
    require(starved.win_undetermined > 0, "a tiny budget must report undetermined wins");

    KataiConfig deep;
    deep.win_search_depth = 3;
    const KataiDecision decision = choose_move(Position::from_sfen("8k/9/7L1/9/9/9/9/9/K8 b G 1"), evaluator, deep);
    require(decision.reason == "proof_win", "the deeper search must keep the mate in one");
}

} // namespace

// {
//   責務: [main: かたいやつの選択と USI 応答の検査を順に実行する],
//   処理: [1: 各検査を実行する] [2: 失敗があれば理由を表示して1を返す],
//   引数: [なし],
//   戻り値: [status: 全件成功なら0],
//   副作用: [標準出力へ結果を書く],
//   エラー: [検査の失敗は標準エラーへ表示する]
// }
int main() {
    try {
        test_proof_mate_in_one();
        test_no_legal_move();
        test_prefers_safe_capture();
        test_least_bad_when_all_unsafe();
        test_deterministic();
        test_invalid_config_throws();
        test_usi_session();
        test_usi_rejects_illegal_move();
        test_only_move();
        test_seeded_choice_is_reproducible();
        test_manifest_roundtrip_keeps_config();
        test_sandbox_denies_by_default();
        test_registers_participant();
        test_forced_win_and_seed_option();
        test_profile_and_gate();
        test_league_schedule();
        test_profile_metrics_and_deep_win();
        test_benchmark_kinds_verified();
        test_game_records_and_gate();
    } catch (const std::exception& error) {
        std::cerr << "katai_selector_test failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "katai_selector_test passed (19 tests)\n";
    return 0;
}
