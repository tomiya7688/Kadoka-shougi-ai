#include "kadoka/fate/fate_decision.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::fate;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

// 相手の飛が2筋を下りて成り込める局面と、その先後反転
const char* const kRookThreatBlack = "4k4/7r1/9/9/9/9/9/9/K2G5 b - 1";
const char* const kRookThreatWhite = "5g2k/9/9/9/9/9/9/1R7/4K4 w - 1";

/*
{
  "責務": { "check": "条件が false ならテストを失敗させる" },
  "引数": { "condition": "検証条件", "message": "失敗理由" }
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "test_detectors": "成り込みの手で成り・突破などの事象を検出することを確かめる" }
}
*/
void test_detectors() {
    const auto position = Position::from_sfen("4k4/9/9/9/9/9/7r1/9/K8 w - 1");
    const auto events = detect_future_events(position, Move{Square{2, 7}, Square{2, 8}, PieceType::None, true});
    const auto has = [&](FutureEventType type) {
        return std::any_of(events.begin(), events.end(), [&](const auto& e) { return e.type == type; });
    };
    check(has(FutureEventType::Promotion), "成りを検出する");
    check(!has(FutureEventType::MateAttack), "詰みでない手を詰みとしない");
}

/*
{
  "責務": { "test_decision": "脅威の局面で前提グラフを作り、決定的な合法手と trace を返すことを先後で確かめる" }
}
*/
void test_decision() {
    for (const char* sfen : {kRookThreatBlack, kRookThreatWhite}) {
        const auto position = Position::from_sfen(sfen);
        FateTurnContext context;
        const FateDecisionConfig config;
        const auto first = decide_fate_move(position, config, context);
        const auto second = decide_fate_move(position, config, context);
        check(context.builds() == 1, "同じ局面は1回だけ解析する");
        check(first.stop == FateDecisionStop::Selected && first.move.has_value(), "手を選ぶ");
        check(first.trace_json == second.trace_json, "決定的");
        const auto& analysis = context.get(position, config.analysis);
        check(!analysis.goals.empty() && analysis.goals.size() <= config.analysis.top_k, "top_k 以内");
        check(analysis.graph.nodes.size() <= config.analysis.max_fate_nodes, "ノード予算以内");
        validate_fate_graph(analysis.graph, config.analysis.max_fate_nodes);
        check(std::any_of(analysis.candidates.begin(), analysis.candidates.end(),
                          [](const auto& c) { return !c.after.empty(); }),
              "前提を壊す手がある");
        for (const auto variant : {FateVariant::FutureEventDetector, FateVariant::PrerequisiteExtractor,
                                   FateVariant::FateGraphOnly, FateVariant::CriticalPrerequisite,
                                   FateVariant::FateBreakObjective, FateVariant::SharedDependencyBreaker}) {
            FateDecisionConfig pure;
            pure.variant = variant;
            const auto result = decide_fate_move(position, pure, context);
            check(result.move.has_value(), "Pure も手を返す");
            check(result.trace_json.find(std::string(variant_name(variant))) != std::string::npos, "識別名");
        }
    }
}

/*
{
  "責務": { "test_stops": "脅威なし・合法手なし・取消の停止理由を確かめる" }
}
*/
void test_stops() {
    FateTurnContext context;
    const auto quiet = decide_fate_move(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1"), {}, context);
    check(quiet.stop == FateDecisionStop::NoThreat && quiet.move.has_value(), "脅威なし");
    const auto mated = decide_fate_move(Position::from_sfen("4k4/9/9/9/9/9/9/4g4/4Kg3 b r 1"), {}, context);
    check(mated.stop != FateDecisionStop::Cancelled, "終局付近でも例外を出さない");
    const auto cancelled = decide_fate_move(Position::from_sfen(kRookThreatBlack), {}, context, [] { return true; });
    check(cancelled.stop == FateDecisionStop::Cancelled && !cancelled.move.has_value(), "取消");
}

/*
{
  "責務": { "test_objective_and_reanalysis": "SpecialtyObjective の範囲と、再分析の因果ラベルを確かめる" }
}
*/
void test_objective_and_reanalysis() {
    const auto position = Position::from_sfen(kRookThreatBlack);
    const auto lines = collect_threat_lines(position);
    check(!lines.empty(), "筋を集める");
    const auto records = reanalyze_position(position, lines.front(), 1.0);
    for (const auto& record : records) {
        check(record.necessity > 0.0 && record.destroyability >= 0.0 && record.destroyability <= 1.0, "ラベルの範囲");
    }
    check(!records.empty(), "ラベルを作る");

    struct Episode final : kadoka::specialty::EpisodeState {
        void on_game_start(const Position&) override {}
        void on_transition(const Position&, Move, const Position&) override {}
    } episode;
    const FateBreakObjective objective;
    const Move move = kadoka::shogi::generate_legal_moves(position).front();
    const auto result = objective.evaluate({&position, move, position.after_move(move), {}}, episode);
    check(result.score >= -1.0 && result.score <= 1.0, "score の範囲");
}

} // namespace

int main() {
    try {
        test_detectors();
        test_decision();
        test_stops();
        test_objective_and_reanalysis();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
