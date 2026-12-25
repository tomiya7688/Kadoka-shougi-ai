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

// 2つの裁定結果が状態と添字の両方で一致するかを返す
bool same_result(const RepetitionResult& lhs, const RepetitionResult& rhs) {
    return lhs.status == rhs.status && lhs.first_occurrence == rhs.first_occurrence &&
           lhs.fourth_occurrence == rhs.fourth_occurrence;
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

    // prefix と local_path を分けて渡しても、連結した履歴の裁定と同じ結果になる（#217）
    {
        std::vector<Position> quiet{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
        append_quiet_king_cycle(quiet);
        append_quiet_king_cycle(quiet);
        append_quiet_king_cycle(quiet);

        std::vector<Position> black_check{Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1")};
        append_black_check_cycle(black_check);
        append_black_check_cycle(black_check);
        append_black_check_cycle(black_check);

        std::vector<Position> white_check{Position::from_sfen("k8/9/9/9/9/9/9/5r3/4K4 w - 1")};
        append_white_check_cycle(white_check);
        append_white_check_cycle(white_check);
        append_white_check_cycle(white_check);

        const std::vector<std::vector<Position>*> histories{&quiet, &black_check, &white_check};
        for (const std::vector<Position>* history : histories) {
            const RepetitionResult expected = adjudicate_repetition(*history);
            // 分割点を先頭から末尾まで動かし、prefix と local_path の境界によらないことを確かめる
            for (std::size_t split = 0; split <= history->size(); ++split) {
                const std::span<const Position> all{*history};
                const RepetitionResult actual = adjudicate_repetition_prefix_path(all.first(split), all.subspan(split));
                assert(same_result(actual, expected));
            }
        }
    }

    // 4回目の出現が local_path の中にだけあるとき、prefix だけでは千日手にならず、合わせると成立する（#217）
    {
        std::vector<Position> history{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
        append_quiet_king_cycle(history);
        append_quiet_king_cycle(history);
        append_quiet_king_cycle(history);

        const std::span<const Position> all{history};
        // 出現は添字 0, 4, 8, 12。prefix に 0..8 を入れると 3 回しか含まれない
        assert(adjudicate_repetition(all.first(9)).status == RepetitionStatus::None);
        const RepetitionResult joined = adjudicate_repetition_prefix_path(all.first(9), all.subspan(9));
        assert(joined.status == RepetitionStatus::Draw);
        assert(joined.first_occurrence == 0);
        assert(joined.fourth_occurrence == 12);
    }

    // 両方が空なら None（履歴の無い探索要求を裁定しても例外にならない）
    {
        const std::span<const Position> empty{};
        assert(adjudicate_repetition_prefix_path(empty, empty).status == RepetitionStatus::None);
    }

    // 入力の局面列は変更されない（探索側は履歴を書き換えない）
    {
        std::vector<Position> history{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
        append_quiet_king_cycle(history);
        const std::size_t size_before = history.size();
        (void)adjudicate_repetition_prefix_path(std::span<const Position>{history}.first(2),
                                                std::span<const Position>{history}.subspan(2));
        assert(history.size() == size_before);
    }

    return 0;
}
