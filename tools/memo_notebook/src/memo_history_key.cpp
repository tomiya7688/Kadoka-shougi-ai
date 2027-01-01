#include "kadoka/memo/memo_history_key.hpp"

#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::memo {

ExactHistoryKey exactHistoryKeyOf(std::string_view initial_position_sfen,
                                  const kadoka::shogi::ai_package::PathHistory& history) {
    if (initial_position_sfen.empty()) {
        throw std::invalid_argument("初期局面の SFEN が空です");
    }
    // identity は現在局面と着手列だけを符号化する。初期局面は長さ付きで前置し、初期局面が違う履歴を別の鍵にする（#441）。
    std::string identity = history.identity();
    if (identity.empty()) {
        throw std::invalid_argument("経路履歴の identity が空です");
    }
    std::string key = "init:" + std::to_string(initial_position_sfen.size()) + ":";
    key.append(initial_position_sfen);
    key.push_back('|');
    key.append(identity);
    return ExactHistoryKey{std::move(key)};
}

} // namespace kadoka::memo
