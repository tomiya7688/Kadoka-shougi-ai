#include "kadoka/best/participant_registry.hpp"
#include "kadoka/carbon/carbon_engine.hpp"
#include "kadoka/carbon/carbon_model.hpp"
#include "kadoka/movegen.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// 先手のダイヤモンド美濃が完成した局面（3八銀・4七銀・4九金・5八金、玉5九）
const char* const kBlackDiamond = "4k4/9/9/9/9/9/5S3/4G1S2/4KG3 b - 1";
// 先手のダイヤモンド美濃の金が1枚欠けた局面（一致は3枚）
const char* const kBlackDiamondMissingGold = "4k4/9/9/9/9/9/5S3/4G1S2/4K4 b - 1";
// 完成しているが、7九に支持の無い銀がある局面（崩れの危険あり）
const char* const kBlackDefect = "4k4/9/9/9/9/9/5S3/4G1S2/2S1KG3 b - 1";
// 後手のダイヤモンド美濃（6一金・5二金・7二銀・6三銀。先手側の基準の180度回転）が完成した局面（SFEN では後手の駒は小文字）
const char* const kWhiteDiamond = "3gk4/2s1g4/3s5/9/9/9/9/9/4K4 w - 1";

// {
//   責務: [test_diamond_territory: ダイヤモンド美濃の一致度を先後の両方で検証する],
//   処理: [1: 初形の先手の一致数が低いことを確かめる] [2: 完成形の先手が4枚一致・完成することを確かめる] [3: 金1枚欠けの一致数を確かめる] [4: 後手の完成形を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_diamond_territory() {
    using namespace kadoka::carbon;
    using namespace kadoka::shogi;

    const DiamondTerritory start = compute_diamond_territory(Position::startpos(), Color::Black);
    expect(start.matched < 4 && !start.complete, "startpos must not be a complete diamond");

    const DiamondTerritory full = compute_diamond_territory(Position::from_sfen(kBlackDiamond), Color::Black);
    expect(full.matched == 4 && full.complete, "diamond fixture must match all four squares");
    expect(full.affinity == 1.0, "complete diamond must have affinity 1.0");

    const DiamondTerritory partial =
        compute_diamond_territory(Position::from_sfen(kBlackDiamondMissingGold), Color::Black);
    expect(partial.matched == 3 && !partial.complete, "missing gold must give three matches and no completion");

    const DiamondTerritory white = compute_diamond_territory(Position::from_sfen(kWhiteDiamond), Color::White);
    expect(white.matched == 4 && white.complete, "white mirror diamond must match all four squares");
}

// {
//   責務: [test_bond_graph_metrics: 守備結合グラフの辺・最小カット・冗長性を完成形で検証する],
//   処理: [1: 完成形の頂点数と辺数を確かめる] [2: 最小カットが2であることを確かめる] [3: 冗長性が1であることを確かめる] [4: 崩れの危険が0であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_bond_graph_metrics() {
    using namespace kadoka::carbon;
    using namespace kadoka::shogi;

    const BondGraph graph = build_bond_graph(Position::from_sfen(kBlackDiamond), Color::Black);
    expect(graph.king_present, "diamond fixture must have a king");
    expect(graph.nodes.size() == 5, "king and four guards must be the nodes");
    expect(graph.edge_count == 6, "diamond fixture must have six support edges");
    expect(graph.min_cut == 2, "removing two guards must be the smallest cut of the diamond");
    expect(graph.critical_redundancy == 1.0, "every single guard removal must keep the rest connected");
    expect(graph.fracture_risk == 0.0, "quiet diamond must have no fracture risk");
    expect(graph.unsupported_defenders == 0, "quiet diamond must have no unsupported guard");
    expect(!graph.king_attacked, "quiet diamond king must not be attacked");

    // 玉5i・金5h: 玉の隣の空き升は4h・6h・4i・6iの4つ。金の利きは前（5g・4g・6g）・横（4h・6h）・後（5i）に届くので、4h・6hが守られる
    const BondGraph gold_guard = build_bond_graph(Position::from_sfen("4k4/9/9/9/9/9/9/4G4/4K4 b - 1"), Color::Black);
    expect(gold_guard.escape_squares == 4, "king on 5i with gold on 5h must have four empty escape squares");
    expect(gold_guard.protected_escape_squares == 2, "gold on 5h must protect only 4h and 6h");

    const BondGraph none = build_bond_graph(Position::from_sfen("4k4/9/9/9/9/9/9/9/9 b - 1"), Color::Black);
    expect(!none.king_present && none.nodes.empty(), "no own king must give an empty graph");
    expect(
        classify_carbon_state(compute_diamond_territory(Position::from_sfen("4k4/9/9/9/9/9/9/9/9 b - 1"), Color::Black),
                              none, CarbonFlags{}) == CarbonState::Outside,
        "no own king must be the Outside state");
}

// {
//   責務: [test_carbon_state_and_fracture: Carbon State の分類と崩れ予測・再結晶化を検証する],
//   処理: [1: 完成形を Diamond と分類する] [2: 支持の無い守備駒がある完成形を Defect と分類する] [3: 崩れの予測と脱出路を確かめる] [4: 再結晶化の候補の数と費用を確かめる] [5: フラグの優先順位を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_carbon_state_and_fracture() {
    using namespace kadoka::carbon;
    using namespace kadoka::shogi;

    const Position diamond = Position::from_sfen(kBlackDiamond);
    const BondGraph quiet = build_bond_graph(diamond, Color::Black);
    expect(classify_carbon_state(compute_diamond_territory(diamond, Color::Black), quiet, CarbonFlags{}) ==
               CarbonState::Diamond,
           "quiet complete diamond must be the Diamond state");

    const Position defect = Position::from_sfen(kBlackDefect);
    const BondGraph broken = build_bond_graph(defect, Color::Black);
    expect(broken.unsupported_defenders == 1, "the lone silver on 7nine must be unsupported");
    expect(broken.fracture_risk > 0.0, "an unsupported guard must give a positive fracture risk");
    expect(classify_carbon_state(compute_diamond_territory(defect, Color::Black), broken, CarbonFlags{}) ==
               CarbonState::Defect,
           "complete diamond with an unsupported guard must be the Defect state");

    const FracturePrediction prediction = predict_fracture(defect, Color::Black, broken);
    expect(prediction.next_break_node.has_value(), "fracture prediction must name the next break point");
    expect(prediction.moves_to_fracture >= 1, "a fracture risk must give a positive move count");
    expect(prediction.attacker_resources_needed == broken.min_cut, "resources needed must equal the minimum cut");
    expect(prediction.escape_available && prediction.counterattack_window == 2,
           "an unattacked empty square next to the king must be an escape");

    const FracturePrediction none = predict_fracture(diamond, Color::Black, quiet);
    expect(none.moves_to_fracture == -1 && !none.next_break_node.has_value(),
           "a quiet diamond must not predict a fracture");

    const std::vector<RebuildOption> options = recrystallization_options(broken);
    expect(options.size() == 4, "recrystallization must list four candidates");
    expect(options[0].name == "smaller_cluster" && options[3].name == "upper_structure",
           "candidate order must be fixed");
    for (const auto& option : options) {
        expect(option.rebuild_cost == 0, "connected king cluster of five must not need a rebuild for these targets");
    }
    expect(options[3].survival_value == 5, "survival must be the connected cluster when it is within target");

    CarbonFlags fractured;
    fractured.fractured = true;
    expect(classify_carbon_state(compute_diamond_territory(diamond, Color::Black), quiet, fractured) ==
               CarbonState::Fracture,
           "the fractured flag must take priority");
    expect(state_name(CarbonState::Compressed) == "compressed", "state names must be stable");
}

// {
//   責務: [test_allocation_and_anti_turtling: 資源配分の価値と無限補強の禁止を検証する],
//   処理: [1: 攻撃資源が不足する時は組まないことを確かめる] [2: 価値が正で資源が足りる時は組むことを確かめる] [3: 完成済みで崩れが無い時は補強しないことを確かめる] [4: 手数の上限で補強しないことを確かめる] [5: 攻撃が無い時の受け方を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_allocation_and_anti_turtling() {
    using namespace kadoka::carbon;
    using namespace kadoka::shogi;

    expect(!should_allocate_bond(100.0, kMinAttackResources - 1), "attack resource shortage must block the bond");
    expect(should_allocate_bond(100.0, kMinAttackResources), "positive value with resources must allow the bond");
    expect(!should_allocate_bond(0.0, 10), "non-positive value must block the bond");

    const Position diamond = Position::from_sfen(kBlackDiamond);
    const DiamondTerritory complete = compute_diamond_territory(diamond, Color::Black);
    const BondGraph quiet = build_bond_graph(diamond, Color::Black);
    expect(!fortify_allowed(complete, quiet, 0), "a quiet complete diamond must not be fortified further");
    expect(!fortify_allowed(complete, quiet, kCompletionTempoCap), "the tempo cap must stop fortification");

    const Position start = Position::startpos();
    const DiamondTerritory partial = compute_diamond_territory(start, Color::Black);
    const BondGraph start_graph = build_bond_graph(start, Color::Black);
    expect(fortify_allowed(partial, start_graph, 0), "an incomplete structure below the cap may bond");
    expect(!fortify_allowed(partial, start_graph, kCompletionTempoCap), "the cap applies to incomplete structures too");

    const AllocationTerms terms = estimate_allocation_terms(partial, complete, quiet, 0);
    expect(allocation_value(terms) != 0.0, "allocation value must be computed from the terms");

    expect(should_release_defender(quiet), "a quiet diamond may release its defenders");
    expect(!should_release_defender(build_bond_graph(Position::from_sfen(kBlackDefect), Color::Black)),
           "a fracture risk must keep the defenders in place");

    PressureInputs inputs;
    inputs.bond_allowed = true;
    expect(choose_pressure_response(inputs) == PressureResponse::ContinueBonding,
           "no pressure with bonding allowed must continue bonding");
    inputs.bond_allowed = false;
    expect(choose_pressure_response(inputs) == PressureResponse::ReleaseDefender,
           "no pressure with the cap reached must release a defender instead of fortifying");

    PressureInputs king_hit;
    king_hit.king_attacked = true;
    king_hit.attack_resources_left = kMinAttackResources;
    king_hit.completion_possible = true;
    expect(choose_pressure_response(king_hit) == PressureResponse::ExchangeAttacker,
           "an attacked king without fracture risk must exchange the attacker");
    king_hit.fracture_risk = 0.5;
    expect(choose_pressure_response(king_hit) == PressureResponse::EvacuateKing,
           "an attacked king with fracture risk must evacuate instead of holding");
}

// {
//   責務: [test_white_side_and_pressure_response: 後手の構造と受け方の残りの分岐を検証する],
//   処理: [1: 後手の完成形が Diamond と分類されることを確かめる] [2: 資源不足で放出することを確かめる] [3: 完成不能で諦めることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_white_side_and_pressure_response() {
    using namespace kadoka::carbon;
    using namespace kadoka::shogi;

    const Position white = Position::from_sfen(kWhiteDiamond);
    const BondGraph graph = build_bond_graph(white, Color::White);
    expect(classify_carbon_state(compute_diamond_territory(white, Color::White), graph, CarbonFlags{}) ==
               CarbonState::Diamond,
           "white mirror diamond must be the Diamond state");

    PressureInputs starved;
    starved.attacked_defenders = 1;
    starved.attack_resources_left = 0;
    starved.completion_possible = true;
    expect(choose_pressure_response(starved) == PressureResponse::ReleaseDefender,
           "attack resource shortage under pressure must release a defender");

    PressureInputs hopeless;
    hopeless.attacked_defenders = 1;
    hopeless.attack_resources_left = kMinAttackResources;
    hopeless.completion_possible = false;
    expect(choose_pressure_response(hopeless) == PressureResponse::AbandonDiamond,
           "impossible completion under pressure must abandon the diamond");
}

// {
//   責務: [test_engine_adapter: 炭素呼吸のEngine adapterが合法手を返し、時間切れでも合法fallbackを返すことを検証する],
//   処理: [1: 初形で合法手を返すことを確かめる] [2: ノード上限が1の時に合法fallbackを返すことを確かめる] [3: 完成形で全根手が評価されることを確かめる] [4: 同じ入力で同じ結果になることを確かめる] [5: 不正な設定を拒否することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_engine_adapter() {
    using namespace kadoka::carbon;
    using namespace kadoka::shogi;

    CarbonBreathingEngine engine;
    expect(engine.name() == kCarbonBreathingId, "engine name must be the registry id");

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult fallback = engine.search(start, tiny);
    bool fallback_is_legal = false;
    for (const auto& move : legal) {
        if (move.to == fallback.best_move.to && move.from == fallback.best_move.from &&
            move.drop_piece == fallback.best_move.drop_piece && move.promote == fallback.best_move.promote) {
            fallback_is_legal = true;
        }
    }
    expect(fallback_is_legal, "a tiny budget must still return a legal move");
    expect(fallback.info.find("stop=fallback") != std::string::npos, "a tiny budget must use the fallback");

    const Position diamond = Position::from_sfen(kBlackDiamond);
    const SearchResult full = engine.search(diamond, SearchLimits{});
    expect(full.info.find("stop=complete") != std::string::npos,
           "an unlimited budget must evaluate every root move (no hard prune)");
    expect(full.nodes > 0, "a complete search must consume nodes");

    const SearchResult again = engine.search(diamond, SearchLimits{});
    expect(full.best_move.to == again.best_move.to && full.best_move.from == again.best_move.from &&
               full.score_cp == again.score_cp,
           "the same position and limits must give the same result");

    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    const SearchResult none = engine.search(mated, SearchLimits{});
    expect(none.info.find("no_legal_moves") != std::string::npos, "mated position must report no_legal_moves");
    expect(none.score_cp < -20000, "mated side must get the mate score");

    bool rejected = false;
    try {
        CarbonBreathingOptions bad;
        bad.minimax_depth = 0;
        CarbonBreathingEngine invalid(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "minimax_depth below 1 must be rejected");
}

// {
//   責務: [test_registry: 炭素呼吸の競技個体が検証を通り、Registryに登録できることを検証する],
//   処理: [1: 個体の検証結果が空であることを確かめる] [2: 個体のIDが sha256 であることを確かめる] [3: 登録と検索と重複拒否を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_registry() {
    using namespace kadoka::carbon;

    const auto participant = make_carbon_breathing_participant();
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    expect(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    expect(found != nullptr && found->family == kCarbonBreathingId,
           "registry must find the carbon_breathing participant");
    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registry must reject a duplicate participant");
}

// {
//   責務: [test_counterattack_candidates: 守備駒のうち相手玉の隣接升へ合法手で動けるものの数（反撃の候補）を検証する],
//   処理: [1: 1手で隣接升へ動ける金が1枚なら1を返す] [2: 手番が逆でも同じ数を返す] [3: 1手で届かない金と相手玉の無い局面は0を返す],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [契約に反すると例外を送出する]
// }
void test_counterattack_candidates() {
    using namespace kadoka::carbon;
    using namespace kadoka::shogi;
    // 先手玉5九、先手金5七、後手玉5五。金5七は5六へ動けて、後手玉の隣接升に入る
    const Position reach = Position::from_sfen("9/9/9/9/4k4/9/4G4/9/4K4 b - 1");
    expect(counterattack_candidates(reach, Color::Black, build_bond_graph(reach, Color::Black)) == 1,
           "a gold that can reach the enemy king area in one move must count as a counterattack");

    // 手番が後手でも、指定側（先手）が手番の局面として同じ結果を返す
    const Position turned = Position::from_sfen("9/9/9/9/4k4/9/4G4/9/4K4 w - 1");
    expect(counterattack_candidates(turned, Color::Black, build_bond_graph(turned, Color::Black)) == 1,
           "the side to move must not change the count");

    // 金5八は1手では5六へ届かないので数えない
    const Position far = Position::from_sfen("9/9/9/9/4k4/9/9/4G4/4K4 b - 1");
    expect(counterattack_candidates(far, Color::Black, build_bond_graph(far, Color::Black)) == 0,
           "a gold that cannot reach the enemy king area in one move must not count");

    // 相手玉が盤上に無い局面は0を返す
    const Position no_enemy = Position::from_sfen("9/9/9/9/9/9/4G4/9/4K4 b - 1");
    expect(counterattack_candidates(no_enemy, Color::Black, build_bond_graph(no_enemy, Color::Black)) == 0,
           "no enemy king must give zero");
}

// {
//   責務: [test_engine_budget_and_side_flip: 予算の途中停止と後手の完成形での探索を検証する],
//   処理: [1: 予算を倍々に増やし、途中停止（budget_exhausted）になる予算があることを確かめ、その時も合法手を返すことを確かめる] [2: 後手の完成形で探索が完了し合法手を返し、同じ結果になることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_engine_budget_and_side_flip() {
    using namespace kadoka::carbon;
    using namespace kadoka::shogi;

    // 指定した手が局面の合法手の中にあるかを判定する（合法性は Core の生成に従う）
    const auto is_legal = [](const Position& position, const Move& move) {
        for (const auto& candidate : generate_legal_moves(position)) {
            if (candidate.to == move.to && candidate.from == move.from && candidate.drop_piece == move.drop_piece &&
                candidate.promote == move.promote) {
                return true;
            }
        }
        return false;
    };

    CarbonBreathingEngine engine;
    const Position start = Position::startpos();
    bool partial_seen = false;
    // 予算を倍々に増やし、一部の根手だけ完了する予算を探す（探索は決定的なので結果も固定）
    for (std::uint64_t limit = 1; limit <= 200000 && !partial_seen; limit *= 2) {
        SearchLimits limits;
        limits.node_limit = limit;
        const SearchResult partial = engine.search(start, limits);
        if (partial.info.find("stop=budget_exhausted") != std::string::npos) {
            partial_seen = true;
            expect(is_legal(start, partial.best_move), "a budget stopped mid-search must still return a legal move");
        }
    }
    expect(partial_seen, "some node budget must stop the search mid-way (budget_exhausted)");

    const Position white = Position::from_sfen(kWhiteDiamond);
    const SearchResult white_full = engine.search(white, SearchLimits{});
    expect(white_full.info.find("stop=complete") != std::string::npos,
           "the white diamond must evaluate every root move");
    expect(is_legal(white, white_full.best_move), "the white side must get a legal move from the search");
    const SearchResult white_again = engine.search(white, SearchLimits{});
    expect(white_full.best_move.to == white_again.best_move.to &&
               white_full.best_move.from == white_again.best_move.from && white_full.score_cp == white_again.score_cp,
           "the white side search must be deterministic");
}

} // namespace

// {
//   責務: [test_recapture_support: 守備駒の取り返しの近似（味方の利き）と取り返せない攻撃された守備駒の数を検証する（#339）],
//   処理: [1: 玉の隣の守備駒を攻撃されていても取り返せると数える] [2: 玉から離れていて攻撃された守備駒を取り返せないと数える],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すると std::runtime_error]
// }
void test_recapture_support() {
    using namespace kadoka::carbon;
    using namespace kadoka::shogi;

    // 玉5i・金5h・後手の銀4g: 金は銀に攻撃されるが、隣の玉が取り返せる
    const BondGraph covered = build_bond_graph(Position::from_sfen("4k4/9/9/9/9/9/5s3/4G4/4K4 b - 1"), Color::Black);
    expect(covered.attacked_defenders == 1, "gold on 5h must be attacked by the white silver");
    expect(covered.unrecaptured_attacked_defenders == 0, "king on 5i must recapture the attacked gold");

    // 玉3i・金5h: 金は銀に攻撃され、玉の利きは届かないので取り返せない
    const BondGraph uncovered = build_bond_graph(Position::from_sfen("4k4/9/9/9/9/9/5s3/4G4/6K2 b - 1"), Color::Black);
    expect(uncovered.attacked_defenders == 1, "gold on 5h must be attacked when the king is on 3i");
    expect(uncovered.unrecaptured_attacked_defenders == 1, "gold on 5h must be counted as unrecaptured");
    expect(!uncovered.nodes[1].recapture_support, "gold on 5h must not have recapture support");
}

// {
//   責務: [main: 炭素呼吸の守備構造モデルとEngine adapterの契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 一致度と結合グラフを検証する] [2: 状態・崩れ・再結晶化を検証する] [3: 資源配分と無限補強の禁止を検証する] [4: 後手と受け方を検証する] [5: Engine adapter と Registry を検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_diamond_territory();
        test_bond_graph_metrics();
        test_carbon_state_and_fracture();
        test_allocation_and_anti_turtling();
        test_white_side_and_pressure_response();
        test_engine_adapter();
        test_registry();
        test_counterattack_candidates();
        test_engine_budget_and_side_flip();
        test_recapture_support();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
