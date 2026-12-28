#include "kadoka/memo/memo_position.hpp"

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/memo/memo_history_key.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace kadoka::memo {

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/* {"責務": "countBucket: 駒数を 0 / 1 / 2-3 / 4以上の4段階にする（区切りは仮の値、#441）", "引数": {"count": "駒数"}, "戻り値": "段階 0..3", "副作用": "なし"} */
std::uint32_t countBucket(std::uint32_t count) {
    return count < 2 ? count : (count < 4 ? 2 : 3);
}

/* {"責務": "zoneOf: マスを 3x3 の区域番号にする", "引数": {"file": "筋 1..9", "rank": "段 1..9"}, "戻り値": "区域 0..8", "副作用": "なし"} */
std::uint32_t zoneOf(std::uint8_t file, std::uint8_t rank) {
    return static_cast<std::uint32_t>((rank - 1) / 3 * 3 + (file - 1) / 3);
}

/* {"責務": "applyMove: 状態へ合法手を1手適用する（鍵は更新しない）", "引数": {"state": "状態", "text": "USI の着手"}, "戻り値": "なし", "エラー": "合法でなければ std::invalid_argument", "副作用": "history と moves へ追加する"} */
void applyMove(ReplayedState& state, const std::string& text) {
    const auto move = kadoka::shogi::move_from_usi(state.history.back(), text);
    if (!move.has_value()) {
        throw std::invalid_argument("再生できない着手です: " + text);
    }
    state.history.push_back(state.history.back().after_move(*move));
    state.moves.push_back(text);
}

/* {"責務": "keyOf: 適用済みの局面列と着手列から完全な履歴鍵を作る", "引数": {"state": "状態"}, "戻り値": "鍵", "副作用": "なし"} */
ExactHistoryKey keyOf(const ReplayedState& state) {
    const std::string start = state.history.front().to_sfen();
    kadoka::shogi::ai_package::FullMovePathHistory path(start);
    for (std::size_t i = 0; i < state.moves.size(); ++i) {
        path.record(state.moves[i], state.history[i + 1].to_sfen());
    }
    return exactHistoryKeyOf(start, path);
}

} // namespace

CoarseCellKey coarseKeyOf(const Position& position) {
    std::array<std::uint32_t, 2> king_zone{9, 9};
    std::array<std::array<std::uint32_t, 9>, 2> zones{};
    std::array<std::uint32_t, 2> promoted{};
    std::array<std::uint32_t, 2> advanced{};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(Square{file, rank});
            if (piece.empty()) {
                continue;
            }
            const auto side = static_cast<std::size_t>(piece.color);
            if (piece.type == PieceType::King) {
                king_zone[side] = zoneOf(file, rank);
                continue;
            }
            ++zones[side][zoneOf(file, rank)];
            promoted[side] += piece.type >= PieceType::ProPawn ? 1 : 0;
            advanced[side] += (piece.color == Color::Black ? rank <= 3 : rank >= 7) ? 1 : 0;
        }
    }

    CoarseCellKey key{kAbstractionVersion, {}};
    key.features.push_back(static_cast<std::uint32_t>(position.side_to_move()));
    for (std::size_t side = 0; side < 2; ++side) {
        key.features.push_back(king_zone[side]);
        const auto& hand = side == 0 ? position.hands().black : position.hands().white;
        std::uint32_t hand_bits = 0;
        for (std::size_t i = 0; i < hand.size(); ++i) {
            hand_bits |= hand[i] > 0 ? (1U << i) : 0U;
        }
        key.features.push_back(hand_bits);
        for (const std::uint32_t count : zones[side]) {
            key.features.push_back(countBucket(count));
        }
        key.features.push_back(countBucket(promoted[side]));
        key.features.push_back(countBucket(advanced[side]));
    }
    // 進行度は20手ごとに区切り、5以上はまとめる（仮の値、#441）。
    key.features.push_back(std::min<std::uint32_t>((position.ply() - 1) / 20, 5));
    return key;
}

ReplayedState replayTrajectory(const std::string& initial_sfen, const std::vector<std::string>& moves) {
    ReplayedState state;
    state.history.push_back(Position::from_sfen(initial_sfen));
    state.key = keyOf(state);
    for (const std::string& text : moves) {
        applyMove(state, text);
    }
    state.key = keyOf(state);
    return state;
}

ReplayedState advanceState(const ReplayedState& state, const std::string& move) {
    ReplayedState next = state;
    applyMove(next, move);
    next.key = keyOf(next);
    return next;
}

bool verifyReplay(const std::string& initial_sfen, const CellRecord& record) {
    try {
        const ReplayedState state = replayTrajectory(initial_sfen, record.trajectory);
        return state.key.identity == record.exact_history_key.identity &&
               sameCoarseCell(coarseKeyOf(state.history.back()), record.coarse_key);
    } catch (const std::invalid_argument&) {
        return false;
    }
}

Snapshot snapshotOf(const ReplayedState& state) {
    return Snapshot{state.history.back().to_sfen(), state.key};
}

bool verifySnapshot(const std::string& initial_sfen, const std::vector<std::string>& moves, const Snapshot& snapshot) {
    try {
        const ReplayedState state = replayTrajectory(initial_sfen, moves);
        return state.history.back().to_sfen() == snapshot.sfen && state.key.identity == snapshot.key.identity;
    } catch (const std::invalid_argument&) {
        return false;
    }
}

} // namespace kadoka::memo
