#undef NDEBUG
#include "kadoka/engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <array>
#include <cassert>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

using namespace kadoka::shogi;

// 履歴ビューの要素は const な局面の span であり、探索側から局面を書き換えられない（コンパイル時に確かめる）
static_assert(std::is_same_v<decltype(SearchHistoryView{}.positions), std::span<const Position>>);
// 参照メンバを持つ SearchRequest は代入できない（#217 の寿命と不変条件の契約）
static_assert(!std::is_copy_assignable_v<SearchRequest>);

namespace {

// レガシー search(position, limits) だけを override する派生クラス（呼び出し回数を数える）
class LegacyEngine final : public Engine {
  public:
    [[nodiscard]] std::string name() const override {
        return "legacy";
    }

    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        ++calls;
        SearchResult result{};
        result.score_cp = 42;
        result.depth = 3;
        return result;
    }

    int calls{0};
};

// 既存の派生クラスと同じく、レガシー search だけを実装する別の派生クラス
class OverrideOnlyEngine final : public Engine {
  public:
    [[nodiscard]] std::string name() const override {
        return "override_only";
    }

    [[nodiscard]] SearchResult search(const Position&, const SearchLimits& limits) override {
        SearchResult result{};
        result.nodes = limits.node_limit.value_or(0);
        result.info = "legacy-path";
        return result;
    }
};

// 関数が std::invalid_argument を投げることを確かめる
template <class Function> void assert_invalid_argument(Function&& function) {
    bool thrown = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

} // namespace

int main() {
    const Position start = Position::startpos();
    // 7g7f の後の局面（履歴の末尾に使う別の局面）
    Move move{};
    move.from = Square{7, 7};
    move.to = Square{7, 6};
    const Position after = start.after_move(move);

    // a. 末尾が一致する履歴で、レガシー search が呼ばれて結果が返る
    {
        LegacyEngine legacy;
        Engine& engine = legacy;
        const std::array<Position, 2> history{start, after};
        const SearchLimits limits{};
        const SearchRequest request{after, limits, SearchHistoryView{history}};

        const SearchResult result = engine.search(request);
        assert(legacy.calls == 1);
        assert(result.score_cp == 42);
        assert(result.depth == 3);

        // 手数だけが違う同じ局面（盤面・持ち駒・手番が一致）も末尾一致として扱う
        const Position same_board_other_ply =
            Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 57");
        const std::array<Position, 1> start_history{start};
        const SearchRequest ply_request{same_board_other_ply, limits, SearchHistoryView{start_history}};
        const SearchResult ply_result = engine.search(ply_request);
        assert(legacy.calls == 2);
        assert(ply_result.score_cp == 42);
    }

    // b. 末尾が一致しない履歴は std::invalid_argument
    {
        LegacyEngine legacy;
        Engine& engine = legacy;
        const SearchLimits limits{};

        const std::array<Position, 1> start_history{start};
        const SearchRequest mismatch{after, limits, SearchHistoryView{start_history}};
        assert_invalid_argument([&] { (void)engine.search(mismatch); });

        const std::array<Position, 1> after_history{after};
        const SearchRequest reversed{start, limits, SearchHistoryView{after_history}};
        assert_invalid_argument([&] { (void)engine.search(reversed); });

        // 盤面が同じでも、手番が違えば一致しない
        const Position white_to_move =
            Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
        const SearchRequest side_mismatch{white_to_move, limits, SearchHistoryView{start_history}};
        assert_invalid_argument([&] { (void)engine.search(side_mismatch); });

        // 持ち駒が違えば一致しない
        const Position with_hand =
            Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1");
        const SearchRequest hand_mismatch{with_hand, limits, SearchHistoryView{start_history}};
        assert_invalid_argument([&] { (void)engine.search(hand_mismatch); });

        // 拒否された要求ではレガシー search は呼ばれない
        assert(legacy.calls == 0);
    }

    // c. 空の履歴は std::invalid_argument
    {
        LegacyEngine legacy;
        Engine& engine = legacy;
        const SearchLimits limits{};
        const SearchRequest empty{start, limits, SearchHistoryView{}};
        assert_invalid_argument([&] { (void)engine.search(empty); });
        assert(legacy.calls == 0);
    }

    // d. history_aware() の既定値は false
    {
        LegacyEngine legacy;
        const Engine& engine = legacy;
        assert(!engine.history_aware());
    }

    // e. 既存の search(position, limits) を override した派生クラスが、新しい search(request) を通して動く
    {
        std::unique_ptr<Engine> engine = std::make_unique<OverrideOnlyEngine>();
        const std::array<Position, 1> history{start};
        SearchLimits limits{};
        limits.node_limit = 7;
        const SearchRequest request{start, limits, SearchHistoryView{history}};

        const SearchResult result = engine->search(request);
        assert(result.nodes == 7);
        assert(result.info == "legacy-path");
        assert(!engine->history_aware());
    }

    // f. 3局面以上の履歴は、末尾が一致すればレガシー search に渡り、先頭側は既定の adapter では検証しない
    {
        LegacyEngine legacy;
        Engine& engine = legacy;
        Move reply{};
        reply.from = Square{3, 3};
        reply.to = Square{3, 4};
        const Position after_reply = after.after_move(reply);
        const std::array<Position, 3> history{start, after, after_reply};
        const SearchRequest request{after_reply, SearchLimits{}, SearchHistoryView{history}};

        const SearchResult result = engine.search(request);
        assert(legacy.calls == 1);
        assert(result.score_cp == 42);

        // 先頭の局面を差し替えても末尾が一致するため、既定の adapter は拒否しない（先頭の整合は呼び出し側の責務）
        const std::array<Position, 3> tail_only{after, after, after_reply};
        const SearchRequest tail_request{after_reply, SearchLimits{}, SearchHistoryView{tail_only}};
        (void)engine.search(tail_request);
        assert(legacy.calls == 2);
    }

    // g. USI の指し手列から履歴を作ると、先頭は初期局面、末尾は同じ手順で適用した局面になる（#217 段階3）
    {
        const std::array<std::string, 2> moves{"7g7f", "3c3d"};
        const std::vector<Position> history = build_usi_history(Position::startpos(), moves);
        assert(history.size() == 3);
        assert(detail::same_position(history[0], Position::startpos()));
        const Move first = *move_from_usi(Position::startpos(), "7g7f");
        assert(detail::same_position(history[1], Position::startpos().after_move(first)));
        assert(!detail::same_position(history.back(), history[1]));
        assert(history.back().side_to_move() == Color::Black);

        // 指し手が無ければ初期局面だけの履歴になる
        const std::array<std::string, 0> no_moves{};
        assert(build_usi_history(Position::startpos(), no_moves).size() == 1);
    }

    // h. 合法でない USI の指し手は std::invalid_argument で拒否する
    {
        const std::array<std::string, 1> illegal{"7g7e"};
        bool failed = false;
        try {
            (void)build_usi_history(Position::startpos(), illegal);
        } catch (const std::invalid_argument&) {
            failed = true;
        }
        assert(failed);
    }

    // i. 初期局面から銀の往復を3回（12手）行うと、初期局面が4回目に現れ、既存の裁定で千日手（引き分け）になる
    {
        const std::array<std::string, 12> moves{"7i6h", "3a4b", "6h7i", "4b3a", "7i6h", "3a4b",
                                                "6h7i", "4b3a", "7i6h", "3a4b", "6h7i", "4b3a"};
        const std::vector<Position> history = build_usi_history(Position::startpos(), moves);
        assert(history.size() == 13);
        const RepetitionResult repetition = adjudicate_repetition(history);
        assert(repetition.status == RepetitionStatus::Draw);
        assert(repetition.first_occurrence == 0);
        assert(repetition.fourth_occurrence == 12);
    }

    return 0;
}
