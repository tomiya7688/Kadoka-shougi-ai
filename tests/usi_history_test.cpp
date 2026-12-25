#undef NDEBUG
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <initializer_list>
#include <string>
#include <vector>

using namespace kadoka::shogi;

namespace {

/*
{
  "責務": { "to_moves": "固定の指し手列を USI 文字列のベクタにする" },
  "引数": { "texts": "空白で区切らない個々の指し手文字列" },
  "戻り値": { "moves": "build_usi_history に渡せる形の指し手列" }
}
*/
std::vector<std::string> to_moves(std::initializer_list<const char*> texts) {
    std::vector<std::string> moves;
    for (const char* text : texts) {
        moves.emplace_back(text);
    }
    return moves;
}

} // namespace

int main() {
    const Position base = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");

    // 手が無ければ初期局面だけの履歴になる（#217 の不変条件: 先頭は初期局面）
    {
        const std::vector<std::string> none;
        const auto history = build_usi_history(base, none);
        assert(history.has_value());
        assert(history->size() == 1);
        assert((*history)[0].to_sfen() == base.to_sfen());
    }

    // 手の列を順に適用し、末尾が現局面、先頭が初期局面になる（#217）
    {
        const std::vector<std::string> moves = to_moves({"5i4i", "5a4a"});
        const auto history = build_usi_history(base, moves);
        assert(history.has_value());
        assert(history->size() == 3);
        assert((*history)[0].to_sfen() == base.to_sfen());

        const Position after_first = base.after_move(*move_from_usi(base, "5i4i"));
        assert((*history)[1].to_sfen() == after_first.to_sfen());
        const Position after_second = after_first.after_move(*move_from_usi(after_first, "5a4a"));
        assert(history->back().to_sfen() == after_second.to_sfen());
    }

    // 合法でない手が一つでもあれば全体を失敗にする（途中まで作った履歴は返さない）
    {
        const std::vector<std::string> bad = to_moves({"5i4i", "5i5a"});
        assert(!build_usi_history(base, bad).has_value());
    }

    // USI の moves から作った履歴を裁定に渡すと、連結した履歴の裁定と同じ結果になる（4回目で引き分け）
    {
        std::vector<std::string> cycle;
        for (int round = 0; round < 3; ++round) {
            for (const char* text : {"5i4i", "5a4a", "4i5i", "4a5a"}) {
                cycle.emplace_back(text);
            }
        }
        const auto history = build_usi_history(base, cycle);
        assert(history.has_value());
        assert(history->size() == 13);

        const RepetitionResult result = adjudicate_repetition(*history);
        assert(result.status == RepetitionStatus::Draw);
        assert(result.first_occurrence == 0);
        assert(result.fourth_occurrence == 12);

        // 途中の 8 手（3回目の出現まで）では、まだ裁定されない
        const std::vector<std::string> short_cycle(cycle.begin(), cycle.begin() + 8);
        const auto early = build_usi_history(base, short_cycle);
        assert(early.has_value());
        assert(adjudicate_repetition(*early).status == RepetitionStatus::None);
    }

    return 0;
}
