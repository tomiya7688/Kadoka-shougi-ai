#include "kadoka/ai_contracts/league_db_snapshot.hpp"

#include "kadoka/usi.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::ai_contracts {
namespace {

// {
//   "責務": "replay: 棋譜を再生して (局面キー, 手, 手番) の列にする",
//   "引数": {"game": "棋譜"},
//   "戻り値": "列",
//   "エラー": {"std::exception": "開始局面が不正、または違法手"}
// }
struct Ply {
    std::string key;
    std::string move;
    shogi::Color mover;
};

// {"責務": "replay: 全手を合法手として再生する", "引数": {"game": "棋譜"}, "戻り値": "手の列"}
std::vector<Ply> replay(const LeagueGame& game) {
    auto position = shogi::Position::from_sfen(game.start_sfen);
    std::vector<Ply> plies;
    plies.reserve(game.moves.size());
    for (const auto& text : game.moves) {
        const auto move = shogi::move_from_usi(position, text);
        if (!move)
            throw std::invalid_argument("illegal move in league game");
        plies.push_back({LeagueDBSnapshot::position_key(position), text, position.side_to_move()});
        position = position.after_move(*move);
    }
    return plies;
}

// {"責務": "fnv1a: FNV-1a 64 に文字列と区切りを足し込む", "引数": {"hash": "途中の値", "text": "文字列"}}
void fnv1a(std::uint64_t& hash, std::string_view text) {
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    hash ^= 0xffULL;
    hash *= 1099511628211ULL;
}

} // namespace

// {"責務": "position_key: SFEN の末尾の手数を除く", "引数": {"position": "局面"}, "戻り値": "キー"}
std::string LeagueDBSnapshot::position_key(const shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

// {"責務": "build: cutoff 内の正しい棋譜を集計する", "引数": {"games": "棋譜", "cutoff": "範囲"}, "戻り値": "snapshot"}
LeagueDBSnapshot LeagueDBSnapshot::build(std::vector<LeagueGame> games, LeagueSnapshotCutoff cutoff) {
    if (cutoff.ruleset.empty())
        throw std::invalid_argument("cutoff ruleset must not be empty");
    LeagueDBSnapshot snapshot;
    snapshot.cutoff_ = std::move(cutoff);
    std::sort(games.begin(), games.end(),
              [](const LeagueGame& a, const LeagueGame& b) { return a.game_id < b.game_id; });

    // 同じ game_id が2件以上ある棋譜は、どれが正しいか決められないので全て除外する
    std::set<std::string> duplicated;
    for (std::size_t i = 1; i < games.size(); ++i)
        if (games[i].game_id == games[i - 1].game_id)
            duplicated.insert(games[i].game_id);

    for (const auto& game : games) {
        if (game.ruleset != snapshot.cutoff_.ruleset || game.timestamp_ms > snapshot.cutoff_.max_timestamp_ms)
            continue;
        std::vector<Ply> plies;
        try {
            if (game.game_id.empty() || duplicated.contains(game.game_id))
                throw std::invalid_argument("missing or duplicated game_id");
            plies = replay(game);
        } catch (const std::exception&) {
            ++snapshot.rejected_count_;
            continue;
        }
        for (const auto& ply : plies) {
            auto& stats = snapshot.positions_[ply.key].moves[ply.move];
            ++stats.count;
            if (game.result == LeagueGameResult::Draw)
                ++stats.draws;
            else if ((game.result == LeagueGameResult::BlackWin) == (ply.mover == shogi::Color::Black))
                ++stats.wins;
            else
                ++stats.losses;
        }
        ++snapshot.game_count_;
        snapshot.max_game_id_ = game.game_id;
        snapshot.max_timestamp_ms_ = std::max(snapshot.max_timestamp_ms_, game.timestamp_ms);
    }

    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto& [key, position] : snapshot.positions_) {
        fnv1a(hash, key);
        for (const auto& [move, stats] : position.moves) {
            fnv1a(hash, move);
            for (const auto value : {stats.count, stats.wins, stats.draws, stats.losses})
                fnv1a(hash, std::to_string(value));
        }
    }
    snapshot.checksum_ = hash;
    return snapshot;
}

// {"責務": "find: 局面の統計を引く", "引数": {"position": "局面"}, "戻り値": "統計または null"}
const LeaguePositionStats* LeagueDBSnapshot::find(const shogi::Position& position) const {
    const auto found = positions_.find(position_key(position));
    return found == positions_.end() ? nullptr : &found->second;
}

// {"責務": "identity: snapshot の識別子を作る", "戻り値": "文字列"}
std::string LeagueDBSnapshot::identity() const {
    return "league_db_v" + std::to_string(kLeagueSnapshotSchemaVersion) + ";ruleset=" + cutoff_.ruleset +
           ";cutoff_ms=" + std::to_string(cutoff_.max_timestamp_ms) + ";games=" + std::to_string(game_count_) +
           ";checksum=" + std::to_string(checksum_);
}

} // namespace kadoka::ai_contracts
