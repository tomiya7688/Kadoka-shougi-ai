#include "kadoka/search_history.hpp"

#include "kadoka/usi.hpp"

#include <utility>

namespace kadoka::shogi {

SearchHistory::SearchHistory(Position initial) {
    // 初期局面を履歴の先頭に入れる（空の履歴は作らない）
    positions_.push_back(std::move(initial));
}

void SearchHistory::append(const Position& position) {
    // accepted legal move の後の局面を末尾へ足す
    positions_.push_back(position);
}

std::size_t SearchHistory::size() const noexcept {
    return positions_.size();
}

const Position& SearchHistory::current() const noexcept {
    // 構築時と append でだけ増えるため、末尾は常に存在する
    return positions_.back();
}

SearchHistoryView SearchHistory::view() const noexcept {
    return SearchHistoryView{std::span<const Position>(positions_)};
}

SearchRequest SearchHistory::request(const SearchLimits& limits) const noexcept {
    return SearchRequest{current(), limits, view()};
}

std::optional<SearchHistory> build_search_history(const Position& initial, std::span<const std::string> usi_moves) {
    SearchHistory history(initial);
    for (const std::string& text : usi_moves) {
        // 現在局面の合法手の中から一致する手を探す。合法でなければ全体を失敗にする
        const std::optional<Move> move = move_from_usi(history.current(), text);
        if (!move) {
            return std::nullopt;
        }
        history.append(history.current().after_move(*move));
    }
    return history;
}

} // namespace kadoka::shogi
