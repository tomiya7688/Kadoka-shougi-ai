#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/tree/core_engine.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tree;

namespace {

/*
{
  責務: [
    play: USI の着手列を局面の履歴と着手へ変換する
  ]
  処理: [
    1: 開始局面から順に着手を適用する
  ]
  引数: [
    start: 開始局面 usis: 着手列 moves: 着手の書き出し先
  ]
  戻り値: [
    1: 開始局面を含む履歴
  ]
}
*/
std::vector<Position> play(const Position& start, const std::vector<std::string>& usis, std::vector<Move>& moves) {
    std::vector<Position> history{start};
    moves.clear();
    for (const std::string& usi : usis) {
        const auto move = move_from_usi(history.back(), usi);
        assert(move.has_value());
        moves.push_back(*move);
        history.push_back(history.back().after_move(*move));
    }
    return history;
}

/*
{
  責務: [
    choose: 履歴の末尾で Engine に手を選ばせる
  ]
  処理: [
    1: 探索要求を作る
  ]
  引数: [
    engine: Engine history: 履歴 limits: 制限
  ]
  戻り値: [
    1: 結果
  ]
}
*/
SearchResult choose(PureTreeEngine& engine, const std::vector<Position>& history, SearchLimits limits = {}) {
    return engine.search(SearchRequest{history.back(), limits, SearchHistoryView{history}});
}

/*
{
  責務: [
    contains: info に指定の文字列があるかを返す
  ]
  処理: [
    1: 部分文字列を探す
  ]
  引数: [
    result: 結果 text: 文字列
  ]
  戻り値: [
    1: あれば true
  ]
}
*/
bool contains(const SearchResult& result, const std::string& text) {
    return result.info.find(text) != std::string::npos;
}

} // namespace

/*
{
  責務: [
    main: Core 接続の蓄積・選択・打ち切り・登録を検証する
  ]
  処理: [
    1: 空木と記録のある手の同点、予算・取消・時間
    2: 先後それぞれの蓄積統計による選択
    3: 同一局面の別経路、終局、拒否、Registry、固定条件の対局
  ]
  引数: [
  ]
  戻り値: [
    1: 成功なら0
  ]
}
*/
int main() {
    const Position start = Position::startpos();
    std::vector<Move> moves;

    PureTreeEngine empty;
    assert(empty.name() == "tomiya pure tree" && empty.history_aware());
    const auto first = empty.search(start, {});
    assert(move_to_usi(first.best_move) == move_to_usi(empty.search(start, {}).best_move));
    assert(contains(first, "node=miss") && contains(first, "stop=exhausted") && first.nodes == 30);
    SearchLimits limits;
    limits.node_limit = 0;
    assert(contains(choose(empty, {start}, limits), "stop=node_budget"));
    limits = {};
    limits.time_limit = std::chrono::milliseconds{0};
    assert(contains(choose(empty, {start}, limits), "stop=deadline"));
    PureTreeEngineConfig cancel_config;
    cancel_config.cancelled = [] { return true; };
    PureTreeEngine cancelled(PureTree::empty(), cancel_config);
    assert(contains(cancelled.search(start, {}), "stop=cancelled"));

    // 先手勝ちの手と後手勝ちの応手を蓄積し、それぞれの手番で勝った手を選ぶ
    PureTree tree = PureTree::empty();
    play(start, {"7g7f", "3c3d"}, moves);
    record_game(tree, start, moves, Color::White, TreeSource::self);
    play(start, {"7g7f", "8c8d"}, moves);
    record_game(tree, start, moves, Color::Black, TreeSource::self);
    play(start, {"2g2f", "8c8d"}, moves);
    record_game(tree, start, moves, Color::Black, TreeSource::league);
    validate_pure_tree(tree);
    PureTreeEngine engine(tree);
    assert(move_to_usi(choose(engine, {start}).best_move) == "2g2f");
    const auto after = play(start, {"7g7f"}, moves);
    const auto reply = choose(engine, after);
    assert(move_to_usi(reply.best_move) == "3c3d" && contains(reply, "node=hit") && reply.score_cp == 500);
    limits = {};
    limits.node_limit = 2;
    assert(move_to_usi(choose(engine, after, limits).best_move) == "3c3d");

    // 値が同点なら訪問回数の多い手、訪問も同じなら seed で決まる順を使う
    PureTree ties = PureTree::empty();
    play(start, {"2g2f"}, moves);
    record_game(ties, start, moves, std::nullopt, TreeSource::self);
    play(start, {"7g7f"}, moves);
    record_game(ties, start, moves, std::nullopt, TreeSource::self);
    record_game(ties, start, moves, std::nullopt, TreeSource::self);
    PureTreeEngine tie_engine(ties);
    assert(move_to_usi(choose(tie_engine, {start}).best_move) == "7g7f");
    std::set<std::string> tied_choices;
    for (std::uint64_t seed = 0; seed < 8; ++seed) {
        PureTreeEngineConfig config;
        config.seed = seed;
        PureTreeEngine seeded(PureTree::empty(), config);
        tied_choices.insert(move_to_usi(seeded.search(start, {}).best_move));
    }
    assert(tied_choices.size() > 1);
    // 同一局面でも経路が違えば別ノード
    PureTree paths = PureTree::empty();
    const auto a = play(start, {"7g7f", "3c3d", "2g2f"}, moves);
    record_game(paths, start, moves, std::nullopt, TreeSource::self);
    const auto b = play(start, {"2g2f", "3c3d", "7g7f"}, moves);
    record_game(paths, start, moves, std::nullopt, TreeSource::self);
    assert(tree_position_identity(a.back()) == tree_position_identity(b.back()));
    assert(paths.nodes().size() == 7);
    PureTreeEngine path_engine(paths);
    assert(contains(choose(path_engine, a), "node=hit") && contains(choose(path_engine, b), "node=hit"));
    assert(contains(choose(path_engine, {a.back()}), "node=miss"));

    // 非合法手は木を変えない
    const std::string before = serialize_pure_tree(tree);
    bool rejected = false;
    try {
        const Move legal = *move_from_usi(start, "7g7f");
        const std::vector<Move> illegal{legal, legal};
        record_game(tree, start, illegal, Color::Black, TreeSource::self);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected && serialize_pure_tree(tree) == before);

    // 詰み局面は投了
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    assert(generate_legal_moves(mated).empty());
    const auto resign = empty.search(mated, {});
    assert(resign.action == EngineAction::Resign && contains(resign, "stop=terminal"));

    const auto participant = make_registry_participant(tree, {});
    assert(participant.family == "pure_tree" && participant.model_id == "tomiya-pure-tree");
    assert(participant.id != make_registry_participant(PureTree::empty(), {}).id);

    // 固定条件の対局は seed が同じなら再現し、全て合法手になる
    std::vector<std::string> records[2];
    for (auto& record : records) {
        PureTreeEngine black(tree);
        PureTreeEngine white(tree);
        std::vector<Position> history{start};
        for (int ply = 0; ply < 20; ++ply) {
            const auto result = choose(ply % 2 == 0 ? black : white, history);
            if (result.action != EngineAction::Move)
                break;
            record.push_back(move_to_usi(result.best_move));
            assert(move_from_usi(history.back(), record.back()).has_value());
            history.push_back(history.back().after_move(result.best_move));
        }
    }
    assert(!records[0].empty() && records[0] == records[1]);
    return 0;
}
