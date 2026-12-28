#include "kadoka/movegen.hpp"
#include "kadoka/specialty/termination_benchmark.hpp"
#include "kadoka/specialty/termination_reference.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::specialty;
using kadoka::shogi::Color;
using kadoka::shogi::Position;

/* {"責務": "require: 条件が偽なら失敗にする", "引数": ["condition: 条件", "message: 失敗理由"], "エラー": "std::runtime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "即詰み（G*5b など）がある局面を返す", "戻り値": "局面の列"} */
std::vector<Position> mate_in_one() {
    return {Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1")};
}

/* {"責務": "手を誤ると次の1手で詰まされる局面を返す", "戻り値": "局面の列"} */
std::vector<Position> mate_threat() {
    return {Position::from_sfen("4k4/9/9/9/9/9/4p3P/9/4K4 b g 1")};
}

/* {"責務": "選んだ候補を返す", "引数": ["decision: 決定"], "戻り値": "候補"} */
const TerminationChoice& chosen(const TerminationDecision& decision) {
    require(decision.selected.has_value(), "selected move expected");
    return decision.candidates[*decision.selected];
}

/* {"責務": "探索の証拠・確率・予算切れを検証する"} */
void test_search() {
    const auto history = mate_in_one();
    const TerminationSearchResult found = search_termination(history, Color::Black, {1, 100000});
    require(found.min_terminal_depth == 1U && found.distribution.win > 0.0, "mate must be found at depth 1");
    require(found.distribution.loss == 0.0 && !found.loss_next_ply, "no loss for the mating side");
    require(horizon_probability(found, 0) == 0.0, "root is ongoing");
    require(std::fabs(*horizon_probability(found, 1) - found.distribution.win) < 1e-12, "P(T<=1) equals win share");
    require(!horizon_probability(found, 4).has_value(), "unexplored horizon must not be estimated");

    const TerminationSearchResult cut = search_termination(history, Color::Black, {2, 5});
    require(cut.truncated && cut.explored_depth == 0 && cut.evidence.terminal_nodes == 0,
            "budget cutoff is not a terminal");
    bool rejected = false;
    try {
        (void)search_termination(history, Color::Black, {1, 0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero budget must be rejected");
}

/* {"責務": "即詰みの選択・Outcome Floor による自滅の抑制・PURE の自滅許容を検証する"} */
void test_decision() {
    const TerminationSearchConfig search{1, 100000};
    for (const TerminationPreset preset : {TerminationPreset::Sane, TerminationPreset::Balanced,
                                           TerminationPreset::EndIt, TerminationPreset::PureEndGame}) {
        const TerminationDecision decision = decide_termination_move(mate_in_one(), preset, {}, search);
        require(chosen(decision).search.reason == TerminalReason::Checkmate, "every preset takes mate in one");
    }
    const TerminationDecision sane = decide_termination_move(mate_threat(), TerminationPreset::Sane, {}, search);
    require(!chosen(sane).search.loss_next_ply, "SANE must avoid allowing mate");
    const TerminationDecision pure = decide_termination_move(mate_threat(), TerminationPreset::PureEndGame, {}, search);
    require(chosen(pure).search.loss_next_ply, "PURE accepts its own forced loss");

    const std::vector<Position> mated{Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 2")};
    const TerminationDecision none = decide_termination_move(mated, TerminationPreset::Sane, {}, search);
    require(!none.selected && none.candidates.empty(), "terminal position has no candidate");
}

/* {"責務": "参照実装5件の値・統合版との一致・Registry 登録を検証する"} */
void test_references() {
    const TerminationDecision decision =
        decide_termination_move(mate_threat(), TerminationPreset::PureEndGame, {}, {1, 100000});
    std::vector<TerminationSearchResult> facts;
    for (const TerminationChoice& c : decision.candidates)
        facts.push_back(c.search);
    for (std::size_t i = 0; i < facts.size(); ++i) {
        const TerminationAnalysis& a = decision.candidates[i].analysis;
        require(std::fabs(termination_reference_value(TerminationReferenceId::Endability, facts[i], 32) -
                          a.endability) < 1e-12,
                "pure endability matches the analyzer");
        require(std::fabs(termination_reference_value(TerminationReferenceId::BuzzerBeater, facts[i], 32) - a.urgency) <
                    1e-12,
                "pure buzzer beater matches the analyzer");
    }
    std::set<std::string_view> names;
    for (const TerminationReferenceId id : kTerminationReferences) {
        names.insert(termination_reference_name(id));
        require(facts[select_termination_reference(id, facts, 32)].loss_next_ply,
                "every pure reference heads to the only terminal");
    }
    require(names.size() == 5, "five machine names");
    kadoka::best::ParticipantRegistry registry;
    require(register_termination_references(registry, {}, {}) == 5, "five participants registered");
}

/* {"責務": "対局・telemetry・benchmark の指標・Dashboard を検証する"} */
void test_benchmark_and_dashboard() {
    const TerminationSearchConfig search{1, 100000};
    const TerminationPlayer buzzer = make_buzzer_player(TerminationPreset::Sane, {}, search);
    const TerminationPlayer random = make_random_player(7);

    const TerminationGame game = play_termination_game(mate_in_one().front(), buzzer, random, 10);
    require(game.plies == 1 && game.reason == TerminalReason::Checkmate && game.winner == Color::Black,
            "buzzer finishes at once");
    require(game.remaining.size() == 2 && game.remaining.front().remaining_plies == 1, "remaining plies recorded");

    /* 相手（カタツムリ #344）が未接続のため、ランダムを相手にして指標の計算だけを確かめる */
    const std::vector<Position> openings = mate_in_one();
    const TerminationBenchmark bench =
        run_termination_benchmark(openings, buzzer, make_random_player(1), make_random_player(2), 6);
    require(bench.candidate.games == 2 && bench.baseline.games == 2, "colors are swapped");
    require(std::fabs(bench.termination_gain - (bench.baseline.length.average - bench.candidate.length.average)) <
                1e-12,
            "gain is the difference of averages");
    require(bench.earlier == (bench.termination_gain > 0.0), "earlier follows the averages");

    const TerminationDecision decision = decide_termination_move(mate_in_one(), TerminationPreset::Sane, {}, search);
    const std::string json = termination_dashboard_json(decision, std::nullopt);
    require(json.find("\"predicted_terminal_type\":\"win\"") != std::string::npos, "terminal type shown");
    require(json.find("\"p_terminal_within_32\":1") != std::string::npos, "finished node is certain");
    require(json.find("\"actual_remaining_plies\":null") != std::string::npos, "actual is unknown during game");
    require(termination_dashboard_html(decision, 1).find("<td>1</td>") != std::string::npos, "html has rows");
}

} /* namespace */

/* {"責務": "全試験を実行する", "戻り値": "成功は0、失敗は1"} */
int main() {
    try {
        test_search();
        test_decision();
        test_references();
        test_benchmark_and_dashboard();
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
