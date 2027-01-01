#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tatsumaki/canonical_book.hpp"
#include "kadoka/tatsumaki/tatsumaki_engine.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cassert>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tatsumaki;

namespace {

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [is_listed: 指し手が合法手の一覧に含まれるかを USI の文字列で比べる],
//   引数: [legal: 合法手の一覧] [move: 確かめる指し手]
//   戻り値: [listed: 含まれれば true]
// }
bool is_listed(const std::vector<Move>& legal, const Move& move) {
    const std::string text = move_to_usi(move);
    return std::any_of(legal.begin(), legal.end(),
                       [&](const Move& candidate) { return move_to_usi(candidate) == text; });
}

// {
//   責務: [canonical_text: 試験用の定跡の TSV（コメント・空行・2 本の手順）を返す],
//   戻り値: [text: 手順の TSV 文字列（試験用。実際の定跡データではない）]
// }
std::string canonical_text() {
    return "# 試験用の手順（実際の定跡データではない）\n"
           "\n"
           "kamaitachi_main\tkamaitachi_main\t3i4h 3c3d 7i6h 7c7d\n"
           "branch_b\tbranch_b\t3i4h 3c3d 2g2f\r\n";
}

// {
//   責務: [test_parse_canonical: 定跡の TSV を読み、局面列と枝 ID を得ることを確かめる],
//   処理: [1: コメントと空行を飛ばして 2 本読む 2: 局面列の長さは手数 + 1 3: 非合法・形式違い・名前の重複を拒否する]
// }
void test_parse_canonical() {
    const std::vector<CanonicalLine> lines = parse_canonical_lines(canonical_text());
    assert(lines.size() == 2);
    assert(lines[0].name == "kamaitachi_main" && lines[0].branch_id == "kamaitachi_main");
    assert(lines[0].usi.size() == 4 && lines[0].history.size() == 5);
    assert(lines[1].usi.size() == 3 && lines[1].history.size() == 4);

    expect_throws([] { (void)parse_canonical_lines("bad\tb\t9i9e\n"); });
    expect_throws([] { (void)parse_canonical_lines("bad\tb\n"); });
    expect_throws([] { (void)parse_canonical_lines("bad\t\t3i4h\n"); });
    expect_throws([] { (void)parse_canonical_lines("bad\tb\t\n"); });
    expect_throws([] { (void)parse_canonical_lines("same\tb\t3i4h\nsame\tc\t7i6h\n"); });
    expect_throws([] { (void)read_canonical_file("/nonexistent/tatsumaki_canonical.tsv"); });
}

// {
//   責務: [test_canonical_book: 手順から局面ごとの候補の頻度・件数を作ることを確かめる],
//   処理: [1: 初期局面は 3i4h だけで信頼度 1 2: 3c3d の後は 2 候補で信頼度 0.5 ずつ 3: 件数は 1]
// }
void test_canonical_book() {
    const std::vector<CanonicalLine> lines = parse_canonical_lines(canonical_text());
    const kadoka::opening::InMemoryOpeningProvider book = build_canonical_book(lines);

    const std::vector<kadoka::opening::OpeningCandidate> root = book.candidates(position_key(Position::startpos()));
    assert(root.size() == 1);
    assert(move_to_usi(root[0].move) == "3i4h" && root[0].confidence == 1.0 && root[0].weight == 2.0);

    const Position after_first = lines[0].history[1];
    const Position after_reply = lines[0].history[2];
    assert(book.candidates(position_key(after_reply)).size() == 2);
    for (const kadoka::opening::OpeningCandidate& candidate : book.candidates(position_key(after_reply))) {
        assert(candidate.confidence == 0.5 && candidate.weight == 1.0);
    }
    assert(book.candidates(position_key(after_first)).size() == 1);
    assert(book.candidates("not a position").empty());
}

// {
//   責務: [test_pure_book_engine: 定跡の候補を優先し、無い局面は探索へ戻すことを確かめる],
//   処理: [
//     1: 初期局面は定跡の 3i4h（info は book）
//     2: 2 候補の局面は信頼度が同じなら候補の先頭（2g2f）
//     3: 定跡に無い局面は探索へ戻し、合法手を返す（info は book ではない）
//     4: 定跡が null・名前が空は拒否する
//   ]
// }
void test_pure_book_engine() {
    const std::vector<CanonicalLine> lines = parse_canonical_lines(canonical_text());
    auto book = std::make_shared<kadoka::opening::InMemoryOpeningProvider>(build_canonical_book(lines));
    TatsumakiConfig generic;
    generic.territory_enabled = false;
    PureBookEngine engine("pure_kamaitachi_book_v1", book, generic);
    assert(engine.name() == "pure_kamaitachi_book_v1");

    const SearchResult root = engine.search(Position::startpos(), SearchLimits{});
    assert(root.info == "book");
    assert(move_to_usi(root.best_move) == "3i4h");

    const Position after_reply = lines[0].history[2];
    const SearchResult branch = engine.search(after_reply, SearchLimits{});
    assert(branch.info == "book");
    assert(move_to_usi(branch.best_move) == "2g2f");

    const Position elsewhere = Position::startpos().after_move(*move_from_usi(Position::startpos(), "7g7f"));
    const SearchResult fallback = engine.search(elsewhere, SearchLimits{});
    assert(fallback.info != "book");
    assert(is_listed(generate_legal_moves(elsewhere), fallback.best_move));

    expect_throws([] { PureBookEngine rejected("x", nullptr, TatsumakiConfig{}); });
    expect_throws([&] { PureBookEngine rejected("", book, TatsumakiConfig{}); });
}

// {
//   責務: [test_mate_in_one_end_to_end: 1 手詰めの局面で、たつまきが詰みの手を指して対局が詰みで終わることを確かめる],
//   処理: [
//     1: 総当たりで黒の詰み手（1 手で白が詰む手）を求める。1 つ以上ある
//     2: たつまき（既定設定）の探索が返す手は、その詰み手のいずれか
//     3: たつまきと通常の対照（領域なし）を headless で対局させ、先手の勝ちが詰みで終わる
//   ]
// }
void test_mate_in_one_end_to_end() {
    const Position mate_position = Position::from_sfen("4k4/9/3GP4/9/9/9/9/9/4K4 b - 1");
    const std::vector<Move> legal = generate_legal_moves(mate_position);
    std::vector<Move> mates;
    for (const Move& move : legal) {
        const TerminalPositionResult terminal = adjudicate_terminal_position(mate_position.after_move(move));
        if (terminal.status == TerminalPositionStatus::Checkmate && terminal.winner == Color::Black) {
            mates.push_back(move);
        }
    }
    assert(!mates.empty());

    TatsumakiEngine tatsumaki{TatsumakiConfig{}};
    const SearchResult chosen = tatsumaki.search(mate_position, SearchLimits{});
    assert(is_listed(mates, chosen.best_move));

    TatsumakiConfig generic;
    generic.territory_enabled = false;
    TatsumakiEngine generic_engine(generic);
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 2000;
    limits.white_search.node_limit = 2000;
    limits.max_plies = 8;
    const runtime::MatchResult match = runtime::run_headless_match(tatsumaki, generic_engine, mate_position, limits);
    assert(match.outcome.winner && *match.outcome.winner == Color::Black);
    assert(match.outcome.reason == runtime::GameEndReason::Checkmate);
    assert(match.black_illegal_outputs == 0 && match.white_illegal_outputs == 0);
}

// {
//   責務: [test_pure_variants: Pure/Reference の 3 個体を作り、Registry へ別々の ID で登録できることを確かめる],
//   処理: [個体名と Engine の名前の一致、未知の個体名の拒否、定跡の内容による ID の違い、領域つき定跡なし版と TatsumakiEngine の一致]
// }
void test_pure_variants() {
    const std::vector<CanonicalLine> lines = parse_canonical_lines(canonical_text());
    const std::vector<std::string_view> names{kPureKamaitachiBookV1, kPureOpeningSpecializationKamaitachiV1,
                                              kPureKamaitachiTerritoryV1};
    kadoka::best::ParticipantRegistry registry;
    for (const std::string_view name : names) {
        const std::unique_ptr<PureBookEngine> engine = make_pure_variant_engine(name, lines);
        assert(engine->name() == name);
        registry.register_participant(make_pure_participant(name, lines));
    }
    assert(registry.participants().size() == 3);

    expect_throws([&] { (void)make_pure_variant_engine("pure_unknown", lines); });
    expect_throws([&] { (void)make_pure_participant("pure_unknown", lines); });

    // 定跡の内容が変わると ID も変わる（定跡なし版は定跡の内容に依らない）
    assert(make_pure_participant(kPureKamaitachiBookV1, lines).id !=
           make_pure_participant(kPureKamaitachiBookV1, {}).id);
    assert(make_pure_participant(kPureKamaitachiTerritoryV1, lines).id ==
           make_pure_participant(kPureKamaitachiTerritoryV1, {}).id);
    // 領域つき定跡なし版は、同じ設定の TatsumakiEngine と同じ手を指す
    const std::unique_ptr<PureBookEngine> territory = make_pure_variant_engine(kPureKamaitachiTerritoryV1, lines);
    TatsumakiEngine tatsumaki{TatsumakiConfig{}};
    const SearchResult pure_move = territory->search(Position::startpos(), SearchLimits{});
    const SearchResult tatsumaki_move = tatsumaki.search(Position::startpos(), SearchLimits{});
    assert(pure_move.info != "book");
    assert(move_to_usi(pure_move.best_move) == move_to_usi(tatsumaki_move.best_move));
}

} // namespace

int main() {
    test_parse_canonical();
    test_canonical_book();
    test_pure_book_engine();
    test_pure_variants();
    test_mate_in_one_end_to_end();
    return 0;
}
