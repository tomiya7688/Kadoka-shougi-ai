#undef NDEBUG
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/search_history.hpp"
#include "kadoka/usi.hpp"

#include <cassert>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

using namespace kadoka::shogi;

namespace {

// レガシー search(position, limits) だけを実装し、呼び出し回数と受け取った局面の手数を記録する
class LegacyEngine final : public Engine {
  public:
    [[nodiscard]] std::string name() const override {
        return "legacy";
    }

    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits&) override {
        ++calls;
        last_position = position;
        SearchResult result{};
        result.score_cp = 7;
        return result;
    }

    int calls{0};
    std::optional<Position> last_position{};
};

// 現在の局面を USI の指し手列から作った履歴が、手順どおりの局面列と一致することを確かめる
bool same_sequence(const SearchHistory& history, const std::vector<Position>& expected) {
    const SearchHistoryView view = history.view();
    if (view.positions.size() != expected.size()) {
        return false;
    }
    for (std::size_t index = 0; index < expected.size(); ++index) {
        if (!detail::same_position(view.positions[index], expected[index])) {
            return false;
        }
    }
    return true;
}

} // namespace

int main() {
    const Position start = Position::startpos();

    // a. 指し手が無ければ、履歴は初期局面だけになる
    {
        const std::vector<std::string> no_moves{};
        const auto history = build_search_history(start, no_moves);
        assert(history.has_value());
        assert(history->size() == 1);
        assert(detail::same_position(history->current(), start));
        assert(same_sequence(*history, {start}));
    }

    // b. 合法な指し手列は、1手ごとの局面を時系列に並べた履歴になる
    {
        const std::vector<std::string> moves{"7g7f", "3c3d", "2g2f"};
        const auto history = build_search_history(start, moves);
        assert(history.has_value());

        const Position after_1 = start.after_move(*move_from_usi(start, "7g7f"));
        const Position after_2 = after_1.after_move(*move_from_usi(after_1, "3c3d"));
        const Position after_3 = after_2.after_move(*move_from_usi(after_2, "2g2f"));
        assert(history->size() == 4);
        assert(same_sequence(*history, {start, after_1, after_2, after_3}));
        assert(detail::same_position(history->current(), after_3));
    }

    // c. 途中に合法でない手があれば、履歴全体を作らない（nullopt）
    {
        const std::vector<std::string> moves{"7g7f", "7g7f"}; // 2手目は既に動いた駒の手として不正
        const auto history = build_search_history(start, moves);
        assert(!history.has_value());
    }

    // d. 形式が不正な指し手文字列も合法でないとして扱う
    {
        const std::vector<std::string> moves{"xx"};
        assert(!build_search_history(start, moves).has_value());
    }

    // e. 同じ局面が4回現れる手順（飛車の往復を3回）で、履歴の添字 0, 4, 8, 12 が同一局面になる
    {
        const std::vector<std::string> cycle{"2h3h", "8b7b", "3h2h", "7b8b"};
        std::vector<std::string> moves;
        for (int round = 0; round < 3; ++round) {
            moves.insert(moves.end(), cycle.begin(), cycle.end());
        }
        const auto history = build_search_history(start, moves);
        assert(history.has_value());
        assert(history->size() == 13);

        const SearchHistoryView view = history->view();
        std::size_t same_count = 0;
        for (const Position& position : view.positions) {
            if (detail::same_position(position, start)) {
                ++same_count;
            }
        }
        assert(same_count == 4);
    }

    // f. request は現在局面と履歴の末尾を一致させ、制限をそのまま渡す
    {
        const std::vector<std::string> moves{"7g7f", "3c3d"};
        const auto history = build_search_history(start, moves);
        assert(history.has_value());

        SearchLimits limits{};
        limits.depth_limit = 2;
        const SearchRequest request = history->request(limits);
        assert(&request.position == &history->current());
        assert(request.history.positions.size() == 3);
        assert(request.limits.depth_limit.value_or(0) == 2);
        assert(detail::same_position(request.history.positions.back(), request.position));
    }

    // g. 履歴を作った request は、レガシー search を持つ派生クラスでも変更なしで使える
    {
        const std::vector<std::string> moves{"7g7f"};
        const auto history = build_search_history(start, moves);
        assert(history.has_value());

        LegacyEngine legacy;
        Engine& engine = legacy;
        assert(!engine.history_aware());
        const SearchResult result = engine.search(history->request(SearchLimits{}));
        assert(legacy.calls == 1);
        assert(result.score_cp == 7);
        assert(legacy.last_position.has_value());
        assert(detail::same_position(*legacy.last_position, history->current()));
    }

    // h. append は末尾を1つ増やし、以前の履歴の初期局面は変えない
    {
        SearchHistory history(start);
        const Position after = start.after_move(*move_from_usi(start, "7g7f"));
        history.append(after);
        assert(history.size() == 2);
        assert(detail::same_position(history.current(), after));
        assert(detail::same_position(history.view().positions.front(), start));
    }

    return 0;
}
