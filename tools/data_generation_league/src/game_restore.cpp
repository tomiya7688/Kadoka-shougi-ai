#include "kadoka/datagen/game_restore.hpp"

#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::datagen {

RestoredHistory restore_history(std::string_view initial_sfen, const std::vector<std::string>& usi_moves) {
    // 初期局面を解析する。不正な SFEN は Position::from_sfen が invalid_argument を送出する
    shogi::Position position = shogi::Position::from_sfen(initial_sfen);

    RestoredHistory history;
    history.sfen_by_ply.reserve(usi_moves.size() + 1);
    history.sfen_by_ply.push_back(position.to_sfen());

    for (std::size_t index = 0; index < usi_moves.size(); ++index) {
        // 合法手の中から一致する指し手を探す。見つからなければ非合法として拒否する
        const std::optional<shogi::Move> move = shogi::move_from_usi(position, usi_moves[index]);
        if (!move) {
            throw std::invalid_argument("illegal move in history at index " + std::to_string(index));
        }
        position = position.after_move(*move);
        history.sfen_by_ply.push_back(position.to_sfen());
    }
    return history;
}

} // namespace kadoka::datagen
