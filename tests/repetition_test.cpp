#undef NDEBUG
#include "kadoka/repetition.hpp"

#include <cassert>
#include <span>
#include <vector>

using namespace kadoka::shogi;

namespace {

void append(std::vector<Position>& history, Move move) {
    history.push_back(history.back().after_move(move));
}

void append_quiet_king_cycle(std::vector<Position>& history) {
    append(history, Move{Square{5, 9}, Square{4, 9}, PieceType::None, false});
    append(history, Move{Square{5, 1}, Square{4, 1}, PieceType::None, false});
    append(history, Move{Square{4, 9}, Square{5, 9}, PieceType::None, false});
    append(history, Move{Square{4, 1}, Square{5, 1}, PieceType::None, false});
}

void append_black_check_cycle(std::vector<Position>& history) {
    append(history, Move{Square{4, 2}, Square{5, 2}, PieceType::None, false});
    append(history, Move{Square{5, 1}, Square{4, 1}, PieceType::None, false});
    append(history, Move{Square{5, 2}, Square{4, 2}, PieceType::None, false});
    append(history, Move{Square{4, 1}, Square{5, 1}, PieceType::None, false});
}

void append_white_check_cycle(std::vector<Position>& history) {
    append(history, Move{Square{4, 8}, Square{5, 8}, PieceType::None, false});
    append(history, Move{Square{5, 9}, Square{4, 9}, PieceType::None, false});
    append(history, Move{Square{5, 8}, Square{4, 8}, PieceType::None, false});
    append(history, Move{Square{4, 9}, Square{5, 9}, PieceType::None, false});
}

} // namespace

int main() {
    {
        std::vector<Position> history{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};

        append_quiet_king_cycle(history);
        append_quiet_king_cycle(history);
        assert(adjudicate_repetition(history).status == RepetitionStatus::None);

        append_quiet_king_cycle(history);
        const RepetitionResult result = adjudicate_repetition(history);
        assert(result.status == RepetitionStatus::Draw);
        assert(result.first_occurrence == 0);
        assert(result.fourth_occurrence == 12);
    }

    {
        std::vector<Position> history{Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1")};

        append_black_check_cycle(history);
        append_black_check_cycle(history);
        append_black_check_cycle(history);

        const RepetitionResult result = adjudicate_repetition(history);
        assert(result.status == RepetitionStatus::BlackLosesPerpetualCheck);
        assert(result.first_occurrence == 0);
        assert(result.fourth_occurrence == 12);
    }

    {
        std::vector<Position> history{Position::from_sfen("k8/9/9/9/9/9/9/5r3/4K4 w - 1")};

        append_white_check_cycle(history);
        append_white_check_cycle(history);
        append_white_check_cycle(history);

        const RepetitionResult result = adjudicate_repetition(history);
        assert(result.status == RepetitionStatus::WhiteLosesPerpetualCheck);
        assert(result.first_occurrence == 0);
        assert(result.fourth_occurrence == 12);
    }

    {
        const Position no_hand = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
        const Position pawn_in_hand = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 5");
        std::vector<Position> history{no_hand, pawn_in_hand, no_hand, pawn_in_hand, no_hand, pawn_in_hand};
        assert(adjudicate_repetition(history).status == RepetitionStatus::None);
    }

    // prefix と local path を連結すると、4回目の同一局面が local path 側で初めて現れる（千日手）
    {
        std::vector<Position> whole{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
        append_quiet_king_cycle(whole);
        append_quiet_king_cycle(whole);
        append_quiet_king_cycle(whole);
        const std::span<const Position> all(whole);

        // prefix は根の局面（index 8）まで。3回目までしか現れない
        const RepetitionResult before_root_end = adjudicate_search_path(all.first(9), std::span<const Position>{});
        assert(before_root_end.status == RepetitionStatus::None);

        // local path は根の次の4手。連結結果は全体の履歴と同じ裁定になる
        const RepetitionResult split = adjudicate_search_path(all.first(9), all.subspan(9));
        const RepetitionResult joined = adjudicate_repetition(whole);
        assert(split.status == RepetitionStatus::Draw);
        assert(split.status == joined.status);
        assert(split.first_occurrence == joined.first_occurrence);
        assert(split.fourth_occurrence == joined.fourth_occurrence);

        // 別の分割（prefix が初期局面だけ）でも同じ結果になる
        const RepetitionResult other_split = adjudicate_search_path(all.first(1), all.subspan(1));
        assert(other_split.status == joined.status);
        assert(other_split.fourth_occurrence == joined.fourth_occurrence);
    }

    // 連続王手の反復も、prefix と local path に分けても既存の裁定（黒の負け）と同じになる
    {
        std::vector<Position> whole{Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1")};
        append_black_check_cycle(whole);
        append_black_check_cycle(whole);
        append_black_check_cycle(whole);
        const std::span<const Position> all(whole);

        const RepetitionResult split = adjudicate_search_path(all.first(5), all.subspan(5));
        assert(split.status == RepetitionStatus::BlackLosesPerpetualCheck);
        assert(split.first_occurrence == 0);
        assert(split.fourth_occurrence == 12);
        assert(adjudicate_repetition(whole).status == split.status);
    }

    return 0;
}
