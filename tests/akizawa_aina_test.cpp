#include "kadoka/akizawa/akizawa_engine.hpp"
#include "kadoka/akizawa/box_features.hpp"
#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"

#include <cstdint>
#include <iostream>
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
//   責務: [test_side_flip: 箱の位置は点対称なので、180度回転して先後を入れ替えた局面で箱の状態と評価が変わらないことを検証する],
//   処理: [1: 先手の箱入りの局面を作る] [2: 180度回転して先後を入れ替えた後手の局面を作る] [3: 両方で状態が Boxed になることを確認する] [4: 箱の評価が一致することを確認する] [5: 後手番の探索が合法手を返すことを確認する],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_side_flip() {
    using namespace kadoka::akizawa;
    using namespace kadoka::shogi;

    const Position black = Position::from_sfen("4k4/9/9/9/9/9/9/3K5/3GG4 b - 1");
    const Position white = Position::from_sfen("4gg3/5k3/9/9/9/9/9/9/4K4 w - 1");

    const BoxFeatures black_features = extract_box_features(black, generate_legal_moves(black));
    const BoxFeatures white_features = extract_box_features(white, generate_legal_moves(white));
    expect(black_features.state == BoxState::Boxed, "black boxed position must be Boxed");
    expect(white_features.state == BoxState::Boxed, "rotated white position must also be Boxed");
    expect(black_features.defenders == white_features.defenders, "defender count must not depend on the side");
    expect(box_utility(black_features) == box_utility(white_features),
           "box utility must not depend on the side (the box zone is point-symmetric)");

    AkizawaAinaEngine engine;
    SearchLimits limits;
    limits.node_limit = 2000; // 仮の値 #340（テスト用の小さな予算）
    const SearchResult result = engine.search(white, limits);
    expect(!generate_legal_moves(white).empty(), "rotated white position must have legal moves");
    expect(is_legal_move(generate_legal_moves(white), result.best_move), "search for white must return a legal move");
}

} // namespace

int main() {
    try {
        test_box_states();
        test_search_contract();
        test_mate_and_options();
        test_registry();
        test_side_flip();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
