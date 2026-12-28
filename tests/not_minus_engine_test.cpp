#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/not_minus/not_minus_engine.hpp"
#include "kadoka/not_minus/not_minus_selector.hpp"

#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::KingSafetyEvaluator;
using kadoka::not_minus::kNotMinusId;
using kadoka::not_minus::NotMinusEngine;
using kadoka::not_minus::NotMinusOptions;
using kadoka::not_minus::NotMinusResult;
using kadoka::not_minus::NotMinusSelector;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchResult;

constexpr const char* kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら std::runtime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {"責務": "is_legal: 手が局面の合法手に含まれるかを判定する", "処理": ["1: 合法手を生成する", "2: 移動元・移動先・打つ駒・成りが一致する手があるかを調べる"], "引数": {"position": "判定する局面", "move": "判定する手"}, "戻り値": {"legal": "合法手なら true"}, "副作用": "なし", "エラー": "なし"} */
bool is_legal(const Position& position, const Move& move) {
    for (const Move& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote) {
            return true;
        }
    }
    return false;
}

/* {"責務": "test_name_and_participant: 表示名と競技個体の登録（検証・ID・重複拒否）を確かめる", "処理": ["1: 表示名が not_minus であることを確かめる", "2: 個体の検証が空であることを確かめる", "3: Registry に登録して見つかり、同じ個体の二重登録が拒否されることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら std::runtime_error"} */
void test_name_and_participant() {
    const NotMinusEngine engine;
    require(engine.name() == kNotMinusId, "engine name must be not_minus");

    const auto participant = kadoka::not_minus::make_not_minus_participant();
    require(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    require(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    require(found != nullptr && found->family == kNotMinusId, "registry must find the not_minus participant");

    bool duplicate_rejected = false;
    try {
        registry.register_participant(participant);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    require(duplicate_rejected, "duplicate participant must be rejected");
}

/* {"責務": "test_start_position_returns_legal_move: 初期局面で合法手を返し、理由と評価値の記録が選択器と一致することを確かめる", "処理": ["1: 初期局面で既定の制限のまま探索する", "2: 返した手が合法で、info が停止理由を含むことを確かめる", "3: 同じ設定の選択器の結果と手・評価値が一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら std::runtime_error"} */
void test_start_position_returns_legal_move() {
    const Position position = Position::from_sfen(kStartSfen);
    NotMinusEngine engine;
    const SearchResult result = engine.search(position, SearchLimits{});
    require(is_legal(position, result.best_move), "the returned move must be legal");
    require(result.info.rfind("not_minus stop=", 0) == 0, "info must report the stop reason");
    require(result.depth == static_cast<unsigned>(NotMinusOptions{}.child_depth), "depth must be the default");

    const KingSafetyEvaluator evaluator;
    const NotMinusSelector selector(evaluator);
    const NotMinusResult expected = selector.select(position, NotMinusOptions{});
    require(expected.move.has_value(), "selector must choose a move at the start position");
    require(expected.move->from == result.best_move.from && expected.move->to == result.best_move.to &&
                expected.move->drop_piece == result.best_move.drop_piece &&
                expected.move->promote == result.best_move.promote,
            "engine must choose the same move as the selector");
    require(result.score_cp == expected.satisfaction_margin, "engine score must match the selected score");
    require(result.nodes == expected.nodes, "engine nodes must match the selector nodes");
}

/* {"責務": "test_limits_are_applied_or_defaulted: 深さ・ノード上限の指定を有効な時だけ使い、無効な値は既定値に置き換えることを確かめる", "処理": ["1: 深さ1の指定で深さが1になることを確かめる", "2: 深さ0と範囲外の大きな値が既定値の2になることを確かめる", "3: ノード上限0は既定値になり、上限1は合法手を返すことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら std::runtime_error"} */
void test_limits_are_applied_or_defaulted() {
    const Position position = Position::from_sfen(kStartSfen);
    NotMinusEngine engine;

    SearchLimits depth_one;
    depth_one.depth_limit = 1;
    require(engine.search(position, depth_one).depth == 1, "depth_limit 1 must be used");

    SearchLimits depth_zero;
    depth_zero.depth_limit = 0;
    require(engine.search(position, depth_zero).depth == 2, "depth_limit 0 must fall back to the default");

    SearchLimits depth_too_big;
    depth_too_big.depth_limit = 65;
    require(engine.search(position, depth_too_big).depth == 2, "depth_limit above 64 must fall back to the default");

    SearchLimits node_zero;
    node_zero.node_limit = 0;
    const SearchResult by_default = engine.search(position, node_zero);
    require(by_default.nodes > 1, "node_limit 0 must fall back to the default budget");

    SearchLimits node_one;
    node_one.node_limit = 1;
    const SearchResult tiny = engine.search(position, node_one);
    require(is_legal(position, tiny.best_move), "a tiny node budget must still return a legal move");
}

/* {"責務": "test_replay_is_deterministic: 同じ設定と局面なら、手・評価値・ノード数・説明が一致することを確かめる", "処理": ["1: 同じ局面を2回探索する", "2: 手・評価値・ノード数・説明が一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら std::runtime_error"} */
void test_replay_is_deterministic() {
    const Position position = Position::from_sfen(kStartSfen);
    NotMinusEngine first;
    NotMinusEngine second;
    const SearchResult a = first.search(position, SearchLimits{});
    const SearchResult b = second.search(position, SearchLimits{});
    require(a.best_move.from == b.best_move.from && a.best_move.to == b.best_move.to &&
                a.best_move.drop_piece == b.best_move.drop_piece && a.best_move.promote == b.best_move.promote,
            "the same setting must choose the same move");
    require(a.score_cp == b.score_cp && a.nodes == b.nodes && a.info == b.info,
            "the same setting must report the same score, nodes and info");
}

/* {"責務": "test_no_legal_move_has_no_move: 合法手が無い局面では手を返さず、詰み相当の評価値にすることを確かめる", "処理": ["1: 手番側が詰んだ局面で探索する", "2: 手が空で、評価値が詰みの負値、説明が no_legal_moves であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら std::runtime_error"} */
void test_no_legal_move_has_no_move() {
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    NotMinusEngine engine;
    const SearchResult result = engine.search(mated, SearchLimits{});
    require(kadoka::shogi::generate_legal_moves(mated).empty(), "the mated position must have no legal moves");
    require(!result.best_move.from.has_value() && result.best_move.drop_piece == kadoka::shogi::PieceType::None,
            "a mated side must not get a move");
    require(result.score_cp == -kadoka::alpha_beta::kMateScore, "a mated side must get the mate score");
    require(result.info == "not_minus no_legal_moves", "info must report no legal moves");
}

/* {"責務": "test_side_to_move_is_respected: 手番が逆の局面でも、その手番側の合法手を返すことを確かめる", "処理": ["1: 初期局面の合法手を1手指した後の局面（後手番）で探索する", "2: 返した手が後手番の合法手であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら std::runtime_error"} */
void test_side_to_move_is_respected() {
    const Position start = Position::from_sfen(kStartSfen);
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(start);
    require(!legal.empty(), "the start position must have legal moves");
    const Position white_to_move = start.after_move(legal.front());
    NotMinusEngine engine;
    const SearchResult result = engine.search(white_to_move, SearchLimits{});
    require(is_legal(white_to_move, result.best_move), "the move must be legal for the side to move");
}

/* {"責務": "test_invalid_options_throw: 構築時に深さ・ノード上限が範囲外なら例外になることを確かめる", "処理": ["1: 深さ0・深さ65・ノード上限0のそれぞれで構築する", "2: 3つとも std::invalid_argument になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら std::runtime_error"} */
void test_invalid_options_throw() {
    NotMinusOptions depth_zero;
    depth_zero.child_depth = 0;
    NotMinusOptions depth_too_big;
    depth_too_big.child_depth = 65;
    NotMinusOptions node_zero;
    node_zero.node_limit = 0;
    for (const NotMinusOptions& options : {depth_zero, depth_too_big, node_zero}) {
        bool thrown = false;
        try {
            NotMinusEngine engine(options);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "invalid options must throw std::invalid_argument");
    }
}

} // namespace

int main() {
    try {
        test_name_and_participant();
        test_start_position_returns_legal_move();
        test_limits_are_applied_or_defaulted();
        test_replay_is_deterministic();
        test_no_legal_move_has_no_move();
        test_side_to_move_is_respected();
        test_invalid_options_throw();
    } catch (const std::exception& error) {
        std::cerr << "not_minus engine test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "not_minus engine test passed\n";
    return 0;
}
