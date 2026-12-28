#pragma once

// {
//   "責務": "リーグの棋譜から作る不変の LeagueDBSnapshot と、局面ごとの着手統計の読み取りを提供する",
//   "補足": ["依存: kadoka_shogi_core", "DB GO/INDEX/MINOR（#345/#346/#351）が共有する。棋譜ファイルからの読み込みは #346 で接続する"]
// }

#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::ai_contracts {

// 集計の形式の版。集計内容を変えたら上げる。
inline constexpr int kLeagueSnapshotSchemaVersion = 1;

// {"責務": "LeagueGameResult: 対局の勝者を表す"}
enum class LeagueGameResult { BlackWin, WhiteWin, Draw };

// {
//   "責務": "LeagueGame: snapshot の入力となる1局",
//   "フィールド": {"game_id": "一意なID（ULID なら辞書順が時刻順）", "timestamp_ms": "終局時刻", "ruleset": "ルール識別子", "start_sfen": "開始局面", "moves": "USI の指し手", "result": "結果"}
// }
struct LeagueGame {
    std::string game_id{};
    std::int64_t timestamp_ms{0};
    std::string ruleset{};
    std::string start_sfen{};
    std::vector<std::string> moves{};
    LeagueGameResult result{LeagueGameResult::Draw};
};

// {
//   "責務": "LeagueMoveStats: ある局面である手が指された回数と、指した側の勝敗",
//   "フィールド": {"count": "回数", "wins": "指した側の勝ち", "draws": "引き分け", "losses": "指した側の負け"}
// }
struct LeagueMoveStats {
    std::uint64_t count{0};
    std::uint64_t wins{0};
    std::uint64_t draws{0};
    std::uint64_t losses{0};
};

// {"責務": "LeaguePositionStats: 局面の着手統計", "フィールド": {"moves": "USI の手から統計（手の辞書順）"}}
struct LeaguePositionStats {
    std::map<std::string, LeagueMoveStats> moves{};
};

// {
//   "責務": "LeagueSnapshotCutoff: snapshot に含める棋譜の範囲",
//   "フィールド": {"ruleset": "対象のルール（完全一致）", "max_timestamp_ms": "この時刻以下の棋譜だけを含める"}
// }
struct LeagueSnapshotCutoff {
    std::string ruleset{};
    std::int64_t max_timestamp_ms{0};
};

// {
//   "責務": "LeagueDBSnapshot: cutoff で固定した不変の集計",
//   "補足": ["作成後は変更できない。違法手を含む棋譜と重複 game_id は丸ごと除外する", "強さや勝敗による絞り込みはしない"],
//   "フィールド": {"cutoff_": "範囲", "positions_": "局面キーから統計", "max_game_id_": "含めた最大の game_id", "max_timestamp_ms_": "含めた最新の時刻", "game_count_": "含めた局数", "rejected_count_": "壊れた棋譜の数", "checksum_": "集計内容の FNV-1a"}
// }
class LeagueDBSnapshot {
  public:
    // {
    //   "責務": "build: 棋譜の列から snapshot を作る",
    //   "処理": ["game_id 順に並べる", "cutoff 外を除く", "全手が合法な棋譜だけを集計する", "checksum を求める"],
    //   "引数": {"games": "棋譜", "cutoff": "範囲"},
    //   "戻り値": "snapshot",
    //   "エラー": {"std::invalid_argument": "cutoff の ruleset が空"}
    // }
    [[nodiscard]] static LeagueDBSnapshot build(std::vector<LeagueGame> games, LeagueSnapshotCutoff cutoff);

    // {"責務": "position_key: 手数を除いた SFEN を局面キーにする", "引数": {"position": "局面"}, "戻り値": "キー"}
    [[nodiscard]] static std::string position_key(const shogi::Position& position);

    // {"責務": "find: 局面の統計を返す", "引数": {"position": "局面"}, "戻り値": "統計（未知の局面は null。寿命は snapshot と同じ）"}
    [[nodiscard]] const LeaguePositionStats* find(const shogi::Position& position) const;

    // {"責務": "identity: 参加者の identity に含める snapshot の識別子を返す", "戻り値": "版・ruleset・cutoff・局数・checksum の文字列"}
    [[nodiscard]] std::string identity() const;

    // {"責務": "game_count: 含めた局数を返す", "戻り値": "局数"}
    [[nodiscard]] std::size_t game_count() const noexcept {
        return game_count_;
    }

    // {"責務": "rejected_count: 壊れていて除外した局数を返す", "戻り値": "局数"}
    [[nodiscard]] std::size_t rejected_count() const noexcept {
        return rejected_count_;
    }

    // {"責務": "position_count: 局面の種類数を返す", "戻り値": "局面数"}
    [[nodiscard]] std::size_t position_count() const noexcept {
        return positions_.size();
    }

    // {"責務": "max_game_id: 含めた最大の game_id を返す", "戻り値": "ID（0局なら空）"}
    [[nodiscard]] const std::string& max_game_id() const noexcept {
        return max_game_id_;
    }

    // {"責務": "max_timestamp_ms: 含めた最新の時刻を返す", "戻り値": "時刻（0局なら0）"}
    [[nodiscard]] std::int64_t max_timestamp_ms() const noexcept {
        return max_timestamp_ms_;
    }

    // {"責務": "checksum: 集計内容の checksum を返す", "戻り値": "FNV-1a 64"}
    [[nodiscard]] std::uint64_t checksum() const noexcept {
        return checksum_;
    }

  private:
    // {"責務": "LeagueDBSnapshot: build からだけ作る"}
    LeagueDBSnapshot() = default;

    LeagueSnapshotCutoff cutoff_{};
    std::map<std::string, LeaguePositionStats, std::less<>> positions_{};
    std::string max_game_id_{};
    std::int64_t max_timestamp_ms_{0};
    std::size_t game_count_{0};
    std::size_t rejected_count_{0};
    std::uint64_t checksum_{0};
};

} // namespace kadoka::ai_contracts
