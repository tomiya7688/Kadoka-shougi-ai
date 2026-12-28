#include "kadoka/proof_number/search.hpp"
#include "kadoka/proof_number/shogi.hpp"
#include "kadoka/proof_number/small_games.hpp"
#include "kadoka/usi.hpp"

#include <iostream>
#include <stdexcept>

namespace {

using namespace kadoka::proof_number;

/* {"責務": "require: 条件が偽なら失敗にする", "引数": {"condition": "条件", "message": "理由"}, "戻り値": {}, "エラー": "runtime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "spec_for: 無期限の命題を作る", "引数": {"game": "ゲーム", "state": "根", "predicate": "述語", "target": "対象側"}, "戻り値": {"spec": "命題"}} */
PropositionSpec spec_for(const ProofGame& game, const std::string& state, const Predicate predicate,
                         const Side target) {
    return {predicate, target, std::nullopt, game.rule_version(), state};
}

/* {"責務": "test_against_exact: 全述語と全方式で、確定結果が全探索と一致し証跡が検証できることを確認する（部分展開、履歴依存、AND全勝を含む）", "引数": {}, "戻り値": {}, "エラー": "runtime_error"} */
void test_against_exact() {
    const TicTacToe tictactoe;
    const CycleGame cycle;
    const std::vector<std::pair<const ProofGame*, std::string>> positions{
        {&tictactoe, ""}, {&tictactoe, "4"}, {&tictactoe, "41"}, {&tictactoe, "0418"}, {&tictactoe, "04"},
        {&cycle, "0"},    {&cycle, "3"},     {&cycle, "012340"}, {&cycle, "0240"}};
    for (const auto& [game, state] : positions) {
        for (const Predicate predicate : {Predicate::ForcedWin, Predicate::ForcedNonLoss, Predicate::ForcedLoss}) {
            for (const Side side : {Side::First, Side::Second}) {
                const PropositionSpec spec = spec_for(*game, state, predicate, side);
                std::map<std::string, bool> memo;
                const bool truth = solve_exactly(*game, spec, state, 0, memo);
                for (const Variant variant :
                     {Variant::MctsSolver, Variant::PnMcts, Variant::PnBudget, Variant::ProofNumberSearch}) {
                    SearchConfig config;
                    config.variant = variant;
                    config.simulations = 100'000;
                    config.dynamic_budget = true;
                    const SearchReport report = search(*game, spec, config);
                    require(report.status == (truth ? ProofStatus::Proven : ProofStatus::Disproven),
                            "全探索と一致しない: " + state);
                    if (report.certificate)
                        require(verify_certificate(*game, *report.certificate).has_value(),
                                "証跡が検証できない: " + state);
                }
            }
        }
    }
}

/* {"責務": "test_history: 同じ現在値でも履歴が違えば結果が違うことを確認する（千日手）", "引数": {}, "戻り値": {}, "エラー": "runtime_error"} */
void test_history() {
    const CycleGame cycle;
    require(!cycle.terminal("20"), "1回目は対局中");
    require(!cycle.terminal("00"), "2回目の到達は対局中");
    require(cycle.terminal("000") == Outcome::Draw, "3回目の到達は引分");
}

/* {"責務": "test_checker_rejects: 応答の欠落、偽の真偽、版違い、節点上限を検証器が拒否することを確認する", "引数": {}, "戻り値": {}, "エラー": "runtime_error"} */
void test_checker_rejects() {
    const TicTacToe game;
    const PropositionSpec spec = spec_for(game, "0142", Predicate::ForcedWin, Side::First);
    const SearchReport report = search(game, spec);
    require(report.status == ProofStatus::Proven && report.certificate.has_value(), "勝ち局面を証明できる");
    require(report.move == "8" || report.move == "6" || report.move == "3", "証明済みの勝ち手を選ぶ");
    Certificate forged = *report.certificate;
    forged.truth = false;
    require(!verify_certificate(game, forged), "偽の真偽は拒否");
    forged = *report.certificate;
    forged.spec.ruleset = "other";
    require(!verify_certificate(game, forged), "版違いは拒否");
    require(!verify_certificate(game, *report.certificate, 1), "上限超過は拒否");
    const Certificate partial{spec_for(game, "41", Predicate::ForcedNonLoss, Side::Second), true, {"", {}}};
    std::string error;
    require(!verify_certificate(game, partial, 100, &error) && !error.empty(), "未展開の証跡は拒否");
}

/* {"責務": "test_budget_and_stop: 資源切れを反証にせず、取消と期限付き命題と通常MCTSを確認する", "引数": {}, "戻り値": {}, "エラー": "runtime_error"} */
void test_budget_and_stop() {
    const TicTacToe game;
    const PropositionSpec spec = spec_for(game, "", Predicate::ForcedWin, Side::First);
    SearchConfig config;
    config.simulations = 5;
    SearchReport report = search(game, spec, config);
    require(report.status == ProofStatus::Unknown && report.stop == StopReason::SimulationBudget, "打切りは未確定");
    require(!report.certificate && !report.move.empty(), "未確定でも合法手を返す");
    config.max_nodes = 3;
    require(search(game, spec, config).stop == StopReason::NodeLimit, "節点上限");
    config = {};
    config.cancelled = [] { return true; };
    report = search(game, spec, config);
    require(report.stop == StopReason::Cancelled && !report.move.empty(), "取消でも合法手");
    config = {};
    config.variant = Variant::Uct;
    config.simulations = 200;
    report = search(game, spec, config);
    require(report.status == ProofStatus::Unknown && report.simulations == 200, "通常MCTSは証明を主張しない");
    require(search(game, spec, config).move == report.move, "同じseedは同じ手");
    PropositionSpec bounded = spec_for(game, "0142", Predicate::ForcedWin, Side::First);
    bounded.horizon = 1;
    require(search(game, bounded).status == ProofStatus::Proven, "1手以内の勝ちを証明");
    bounded.root_state = "";
    require(search(game, bounded).status == ProofStatus::Disproven, "期限付き命題の反証");
    require(search(game, spec_for(game, "04132", Predicate::ForcedWin, Side::Second)).stop == StopReason::NoLegalMove,
            "終局の根");
}

/* {"責務": "test_examples: 教師データは検証済み局面だけで、holdoutを含まないことを確認する", "引数": {}, "戻り値": {}, "エラー": "runtime_error"} */
void test_examples() {
    const TicTacToe game;
    const SearchReport report = search(game, spec_for(game, "0142", Predicate::ForcedWin, Side::First));
    const auto proof = verify_certificate(game, report.certificate.value());
    const auto examples = collect_examples(game, proof.value());
    require(!examples.empty() && !examples.front().witness.empty(), "根は証拠手を持つ");
    require(serialize_examples(examples).starts_with("kadoka.proof_examples.v1\n"), "版付き");
    require(collect_examples(game, *proof, {"0142"}).empty(), "holdoutの根は出力しない");
}

/* {"責務": "test_shogi: 将棋の1手詰めの証明、証跡、打ち歩詰めの除外、履歴付きEngine、参加者登録を確認する", "引数": {}, "戻り値": {}, "エラー": "runtime_error"} */
void test_shogi() {
    namespace shogi = kadoka::shogi;
    const ShogiProofGame game;
    const std::string mate = "4k4/9/4P4/9/9/9/9/9/4K4 b G 1";
    PropositionSpec spec = spec_for(game, mate, Predicate::ForcedWin, Side::First);
    spec.horizon = 1;
    SearchConfig config;
    config.rollout_limit = 8;
    config.simulations = 1'000;
    const SearchReport report = search(game, spec, config);
    require(report.status == ProofStatus::Proven && report.move == "G*5b", "1手詰めを証明する");
    require(verify_certificate(game, report.certificate.value()).has_value(), "将棋の証跡を検証できる");
    const std::string pawn_mate = "7nk/9/8G/9/9/9/9/9/K8 b P 1";
    for (const std::string& move : game.legal_moves(pawn_mate))
        require(move != "P*1b", "打ち歩詰めは合法手に含めない");
    require(!game.legal_moves(pawn_mate).empty(), "打ち歩詰め以外の合法手はある");

    const shogi::Position position = shogi::Position::from_sfen(mate);
    ElementalMathEngine engine;
    const shogi::SearchResult result = engine.search(position, {});
    require(shogi::move_to_usi(result.best_move) == "G*5b" && result.score_cp == 30'000, "Engineが詰ます");
    require(result.info.find("proof=proven") != std::string::npos, "証明状態を報告する");

    kadoka::best::ParticipantRegistry registry;
    const auto participant = make_registry_participant(ElementalMathEngine::default_config());
    registry.register_participant(participant);
    require(registry.find(participant.id) != nullptr, "登録できる");

    const kadoka::best::ArtifactReference initial{"elemental", "v1"};
    require(champion_after_rollback({}, initial, {}).version == "v1", "履歴が空なら初期モデル");
    require(proof_safety_rule().max_regression == 0.0, "誤証明の悪化は許さない");
}

} // namespace

/* {"責務": "main: 探索、検証器、将棋接続の回帰を実行する", "引数": {}, "戻り値": {"exit_code": "成功は0"}} */
int main() {
    try {
        test_against_exact();
        test_history();
        test_checker_rejects();
        test_budget_and_stop();
        test_examples();
        test_shogi();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "proof_search_test: OK\n";
    return 0;
}
