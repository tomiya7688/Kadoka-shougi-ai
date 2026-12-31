#include "kadoka/akizawa/akizawa_engine.hpp"
#include "kadoka/akizawa/box_analysis.hpp"
#include "kadoka/akizawa/box_features.hpp"
#include "kadoka/akizawa/box_match.hpp"
#include "kadoka/akizawa/box_policies.hpp"
#include "kadoka/akizawa/decision_terms.hpp"
#include "kadoka/akizawa/escape_graph.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"

#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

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

// {
//   責務: [is_legal_move: 指し手が合法手の一覧に含まれるかを調べる],
//   引数: [legal: 合法手の一覧] [move: 調べる指し手],
//   戻り値: [含まれていればtrue],
//   処理: [1: 移動元・移動先・打つ駒・成りを比べる]
// }
bool is_legal_move(const std::vector<kadoka::shogi::Move>& legal, const kadoka::shogi::Move& move) {
    for (const auto& candidate : legal) {
        if (candidate.from == move.from && candidate.to == move.to && candidate.drop_piece == move.drop_piece &&
            candidate.promote == move.promote) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [test_box_states: 玉の位置と守備駒から箱の状態が仕様どおりに決まることを検証する],
//   処理: [1: 箱の位置・守備駒2枚・逃げ道ありの局面がBoxedになることを確認する] [2: 守備駒が1枚の局面がPackingになることを確認する]
//   [3: 自陣の奥にある玉がOpenRoomになることを確認する] [4: 箱の外へ出た玉がOutsideになることを確認する] [5: 特徴量の評価値が上限内に収まることを確認する],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_box_states() {
    using namespace kadoka::akizawa;
    using namespace kadoka::shogi;

    const Position boxed = Position::from_sfen("4k4/9/9/9/9/9/9/3K5/3GG4 b - 1");
    const BoxFeatures boxed_features = extract_box_features(boxed, generate_legal_moves(boxed));
    expect(boxed_features.king_found, "black king must be found");
    expect(boxed_features.king_in_zone, "king on 6八 must be in the box zone");
    expect(boxed_features.defenders == 2, "two adjacent gold must count as defenders");
    expect(boxed_features.king_legal_moves >= 3, "boxed king must have legal escapes");
    expect(boxed_features.state == BoxState::Boxed, "box with two defenders and exits must be Boxed");
    expect(box_utility(boxed_features) > 0, "a safe boxed king must have a positive box utility");

    const Position packing = Position::from_sfen("4k4/9/9/9/9/9/9/3K5/4G4 b - 1");
    const BoxFeatures packing_features = extract_box_features(packing, generate_legal_moves(packing));
    expect(packing_features.defenders == 1, "one adjacent gold must count as one defender");
    expect(packing_features.state == BoxState::Packing, "one defender in the box must be Packing");

    const Position open_room = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const BoxFeatures open_features = extract_box_features(open_room, generate_legal_moves(open_room));
    expect(open_features.state == BoxState::OpenRoom, "king on its back rank outside the box must be OpenRoom");
    expect(open_features.escape_volume > 0, "open king must have escape squares");

    const Position outside = Position::from_sfen("4k4/9/9/9/4K4/9/9/9/9 b - 1");
    const BoxFeatures outside_features = extract_box_features(outside, generate_legal_moves(outside));
    expect(outside_features.state == BoxState::Outside, "king in the middle must be Outside");

    const Position start = Position::startpos();
    const int utility = box_utility(extract_box_features(start, generate_legal_moves(start)));
    expect(utility <= 300 && utility >= -300,
           "box utility must stay within the cap so that it cannot override material");

    const Position no_king = Position::from_sfen("4k4/9/9/9/9/9/9/9/9 b - 1");
    const BoxFeatures no_king_features = extract_box_features(no_king, generate_legal_moves(no_king));
    expect(!no_king_features.king_found, "position without the side king must yield no king features");
    expect(box_utility(no_king_features) == 0, "no king must give a zero box utility");
}

// {
//   責務: [test_search_contract: 箱入り娘の局面で合法手を返し、同じ入力に同じ結果を返すことを検証する],
//   処理: [1: 合法手を返すことを確認する] [2: ノード上限を超えないことを確認する] [3: 同じ局面・予算で同じ結果を返すことを確認する]
//   [4: 予算が極小なら合法fallbackを返すことを確認する] [5: seedを変えても合法手を返すことを確認する] [6: 停止理由と箱の状態を説明に含むことを確認する],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_search_contract() {
    using namespace kadoka::akizawa;
    using namespace kadoka::shogi;

    const Position boxed = Position::from_sfen("4k4/9/9/9/9/9/9/3K5/3GG4 b - 1");
    const auto legal = generate_legal_moves(boxed);
    expect(!legal.empty(), "boxed position must have legal moves");

    AkizawaAinaEngine engine;
    expect(engine.name() == "akizawa_aina", "engine name must be the registry id");

    SearchLimits limits;
    limits.node_limit = 5000;
    const SearchResult result = engine.search(boxed, limits);
    expect(is_legal_move(legal, result.best_move), "best move must be legal");
    expect(result.nodes <= 5000, "nodes must not exceed node_limit");
    expect(result.depth == 2, "depth must be the configured minimax depth");
    expect(result.info.find("box_state=boxed") != std::string::npos, "info must report the box state");
    expect(result.info.find("stop=complete") != std::string::npos, "a budget that is enough must finish");

    const SearchResult again = engine.search(boxed, limits);
    expect(again.best_move.to == result.best_move.to && again.best_move.from == result.best_move.from &&
               again.nodes == result.nodes && again.info == result.info && again.score_cp == result.score_cp,
           "same position and limits must give the same result");

    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult fallback = engine.search(boxed, tiny);
    expect(is_legal_move(legal, fallback.best_move), "fallback move must be legal");
    expect(fallback.info.find("stop=fallback") != std::string::npos, "tiny budget must use the fallback");

    AkizawaAinaOptions seeded;
    seeded.seed = 3;
    const SearchResult seeded_result = AkizawaAinaEngine(seeded).search(boxed, limits);
    expect(is_legal_move(legal, seeded_result.best_move), "seeded move must be legal");
}

// {
//   責務: [test_mate_and_options: 詰みの局面で合法手を捏造せず、不正な設定を拒否することを検証する],
//   処理: [1: 詰みの局面で合法手が空のまま負の詰み点を返すことを確認する] [2: 不正な設定がinvalid_argumentになることを確認する],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_mate_and_options() {
    using namespace kadoka::akizawa;
    using namespace kadoka::shogi;

    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    expect(generate_legal_moves(mated).empty(), "mated position must have no legal moves");
    AkizawaAinaEngine engine;
    const SearchResult result = engine.search(mated, SearchLimits{});
    expect(result.score_cp == -kadoka::alpha_beta::kMateScore, "mated side must get the mate score");

    bool depth_rejected = false;
    try {
        AkizawaAinaOptions bad;
        bad.minimax_depth = 0;
        AkizawaAinaEngine rejected(bad);
    } catch (const std::invalid_argument&) {
        depth_rejected = true;
    }
    expect(depth_rejected, "minimax_depth below 1 must be rejected");
}

// {
//   責務: [test_registry: 秋沢愛菜の競技個体が検証を通り、Registryに一意に登録できることを検証する],
//   処理: [1: 個体の検証結果が空であることを確認する] [2: sha256のIDを確認する] [3: Registryで検索できることを確認する] [4: 重複登録を拒否することを確認する],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_registry() {
    using namespace kadoka::akizawa;

    const auto participant = make_akizawa_aina_participant();
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    expect(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    expect(found != nullptr && found->family == kAkizawaAinaId, "registry must find the akizawa_aina participant");

    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registry must reject a duplicate participant");
}

// {
//   責務: [test_decision_terms: UnboxValue と DefenderLockCost の式が項どおりに計算されることを検証する],
//   処理: [1: 全項0の時に UnboxValue と DefenderLockCost が0になることを確認する] [2: 正の項と損失の項の和差を確認する]
//   [3: 負の入力が DefenderLockCost で0として数えられることを確認する] [4: 損失が大きい時に UnboxValue が下がることを確認する],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_decision_terms() {
    using namespace kadoka::akizawa;

    expect(unbox_value(UnboxTerms{}) == 0, "all-zero unbox terms must give UnboxValue 0");
    const UnboxTerms open{10, 4, 3, 2, 5, 1};
    expect(unbox_value(open) == 10 + 4 + 3 + 2 - 5 - 1, "UnboxValue must add gains and subtract losses");

    UnboxTerms costly = open;
    costly.immediate_safety_loss += 20;
    expect(unbox_value(costly) < unbox_value(open), "larger safety loss must lower UnboxValue");

    expect(defender_lock_cost(DefenderLockTerms{}) == 0, "all-zero lock terms must give DefenderLockCost 0");
    const DefenderLockTerms lock{2, 1, 3, 4};
    expect(defender_lock_cost(lock) == 10, "DefenderLockCost must be the sum of its four terms");
    const DefenderLockTerms negative{-5, 1, -2, 0};
    expect(defender_lock_cost(negative) == 1, "negative DefenderLockCost terms must count as 0");
}

// {
//   責務: [test_escape_graph: 逃走の graph の k手の升の数・層の幅・dead-end・準備数を固定の graph で検証する],
//   処理: [1: 安全な升だけを通る到達数を確かめる] [2: Blocked 升の準備数を確かめる] [3: 範囲外の開始升と Closed 升の扱いを確かめる],
//   引数: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗した時は std::runtime_error を送出する],
//   戻り値: [なし]
// }
void test_escape_graph() {
    using namespace kadoka::akizawa;
    using Kind = EscapeNodeKind;

    // 0(玉) - 1(Safe) - 3(Safe) と 0 - 2(Blocked) - 4(Safe) - 5(Safe) の graph
    EscapeGraph graph;
    graph.kinds = {Kind::Safe, Kind::Safe, Kind::Blocked, Kind::Safe, Kind::Safe, Kind::Safe};
    graph.adjacency = {{1, 2}, {0, 3}, {0, 4}, {1}, {2, 5}, {4}};
    graph.start = 0;

    expect(k_step_escape_volume(graph, 1) == 1, "k=1 must count only the adjacent safe square");
    expect(k_step_escape_volume(graph, 2) == 2, "k=2 must add the safe square two steps away");
    expect(k_step_escape_volume(graph, 0) == 0, "k=0 must count nothing");
    expect(bottleneck_width(graph, 2) == 1, "each layer has one safe square, so the width must be 1");
    expect(bottleneck_width(graph, 0) == 0, "k below 1 must give width 0");
    expect(!is_dead_end(graph, 2), "a graph with safe squares within k must not be a dead end");
    expect(escape_preparation_cost(graph, 1) == std::optional<int>{0}, "a directly adjacent safe square must cost 0");

    // 玉の隣が Blocked の1本道: 準備1手で Safe 升へ届く
    EscapeGraph blocked;
    blocked.kinds = {Kind::Safe, Kind::Blocked, Kind::Safe};
    blocked.adjacency = {{1}, {0, 2}, {1}};
    blocked.start = 0;
    expect(k_step_escape_volume(blocked, 2) == 0, "a blocked square must not be counted or passed as an escape square");
    expect(is_dead_end(blocked, 1), "no safe square within 1 step must be a dead end");
    expect(escape_preparation_cost(blocked, 1) == std::nullopt, "one step cannot reach through the blocked square");
    expect(escape_preparation_cost(blocked, 2) == std::optional<int>{1}, "one blocked square must cost 1 preparation");

    // 出口が1層目で途切れる graph は bottleneck width 0
    EscapeGraph dead;
    dead.kinds = {Kind::Safe, Kind::Safe, Kind::Closed};
    dead.adjacency = {{1, 2}, {0}, {0}};
    dead.start = 0;
    expect(bottleneck_width(dead, 2) == 0, "an empty layer must make the bottleneck width 0");

    // 範囲外の開始升は何も数えない
    EscapeGraph broken = graph;
    broken.start = 99;
    expect(k_step_escape_volume(broken, 2) == 0, "an out-of-range start must count nothing");
    expect(escape_preparation_cost(broken, 2) == std::nullopt, "an out-of-range start must give no cost");
}

// {
//   責務: [test_analysis: 逃走graph・圧力・固定コスト・攻撃資源・判断の項・履歴の状態を検証する],
//   処理: [1: 盤面からの graph と圧力を確かめる] [2: 履歴の状態を確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_analysis() {
    using namespace kadoka::akizawa;
    using namespace kadoka::shogi;

    const Position boxed = Position::from_sfen("4k4/9/9/9/9/9/9/3K5/3GG4 b - 1");
    const EscapeGraph graph = build_escape_graph(boxed, Color::Black);
    expect(graph.kinds.size() == 81 && graph.start == 7 * 9 + 5, "graph must start at the king square");
    expect(graph.kinds[8 * 9 + 4] == EscapeNodeKind::Blocked, "a movable own gold must be a blocked square");
    expect(k_step_escape_volume(graph, 2) > 0, "a quiet boxed king must have escapes");
    expect(analyze_box_pressure(boxed, Color::Black).mating_net_risk == 0, "no attacker must give no mating net");

    const Position attacked = Position::from_sfen("4k4/9/9/9/9/9/9/r2K5/3GG4 b - 1");
    const BoxPressure pressure = analyze_box_pressure(attacked, Color::Black);
    expect(pressure.side > 0 && pressure.attacker_count > 0, "a rook on the king rank must be a side attack");
    expect(pressure.mating_net_risk > 0, "an attacked box must have a mating net risk");

    expect(defender_lock_cost(defender_lock_terms(boxed, Color::Black)) > 0, "adjacent golds must have a lock cost");
    expect(attack_compatibility(attack_profile(Position::startpos(), Color::Black)) <= 80, "attack score is capped");
    const auto legal = generate_legal_moves(attacked);
    expect(unbox_terms(attacked, legal.front()).tempo_cost > 0, "a move must cost tempo");

    const std::vector<Position> history{boxed, Position::from_sfen("4k4/9/9/9/9/9/4K4/9/3GG4 b - 1")};
    expect(classify_box_phase(history, Color::Black) == BoxPhase::Unboxing, "one step out must be unboxing");
    std::vector<Position> escaped = history;
    escaped.push_back(Position::from_sfen("4k4/9/9/9/4K4/9/9/9/3GG4 b - 1"));
    expect(classify_box_phase(escaped, Color::Black) == BoxPhase::Escaped, "far from the box must be escaped");
    escaped.push_back(boxed);
    expect(classify_box_phase(escaped, Color::Black) == BoxPhase::Reboxing, "returning must be reboxing");
    const std::vector<Position> broken{boxed, Position::from_sfen("4k4/9/9/9/9/9/9/3K5/4G4 b - 1")};
    expect(classify_box_phase(broken, Color::Black) == BoxPhase::Descendant, "a broken box must be descendant");
    expect(classify_bucket(broken, Color::Black) == DatasetBucket::Descendant, "bucket must follow the phase");

    AkizawaAinaEngine engine;
    SearchLimits limits;
    limits.node_limit = 2000;
    const SearchResult result = engine.search(SearchRequest{broken.back(), limits, {broken}});
    expect(result.info.find("phase=descendant") != std::string::npos, "history search must report the phase");
}

// {
//   責務: [test_policies_and_match: Pure/Anti-Box 個体、固定条件対局、子孫データ、詳細 JSON を検証する],
//   処理: [1: 全方策の合法性と登録を確かめる] [2: 短い対局の指標とデータを確かめる] [3: JSON を確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_policies_and_match() {
    using namespace kadoka::akizawa;
    using namespace kadoka::shogi;

    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    kadoka::best::ParticipantRegistry registry;
    std::vector<BoxPolicy> all(kPurePolicies.begin(), kPurePolicies.end());
    all.insert(all.end(), kAntiBoxPolicies.begin(), kAntiBoxPolicies.end());
    for (const BoxPolicy policy : all) {
        BoxPolicyEngine engine(policy);
        expect(is_legal_move(legal, engine.search(start, SearchLimits{}).best_move), "policy move must be legal");
        const auto participant = make_box_policy_participant(policy);
        expect(kadoka::best::validate_participant(participant).empty(), "policy participant must be valid");
        registry.register_participant(participant);
    }
    BoxPolicyEngine book(BoxPolicy::PureBook);
    expect(move_usi(book.search(start, SearchLimits{}).best_move) == "7g7f", "book must start with 7g7f");

    BoxPolicyEngine pure(BoxPolicy::PureTerritory);
    SearchLimits limits;
    limits.node_limit = 50;
    const GameRecord game = play_game(book, pure, start, limits, 6);
    expect(game.moves.size() == 6 && game.reason == "max_plies", "short game must stop at the ply limit");
    const auto records = descendant_records(game, Color::Black, 1);
    expect(records.size() == 3 && records.front().find("\"bucket\":") != std::string::npos,
           "one record per subject move");
    const std::vector<Position> openings{start};
    const BoxMetrics metrics = run_box_benchmark(book, pure, openings, limits, 4);
    expect(metrics.games == 2 && metrics.draws == 2, "benchmark must swap colors");

    const std::string json = box_detail_json(game.positions, Color::Black);
    expect(json.front() == '{' && json.back() == '}' && json.find("\"escape_graph\":") != std::string::npos,
           "detail json must carry the escape graph");
}

} // namespace

int main() {
    try {
        test_box_states();
        test_search_contract();
        test_mate_and_options();
        test_registry();
        test_decision_terms();
        test_escape_graph();
        test_analysis();
        test_policies_and_match();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
