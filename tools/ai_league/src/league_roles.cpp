#include "kadoka/league/league_roles.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::league {
namespace {

/* {
  "責務": {"is_participant_id": "ParticipantIdがsha256固定表記か検査する"},
  "引数": {"value": "検査するID"},
  "戻り値": "sha256:と小文字hex 64桁の形式ならtrue"
} */
bool is_participant_id(std::string_view value) {
    if (value.size() != 71 || value.substr(0, 7) != "sha256:")
        return false;
    for (const char character : value.substr(7)) {
        if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            return false;
    }
    return true;
}

/* {
  "責務": {"canonical_key": "2個体の組をID値の小さい順へ正規化する"},
  "引数": {"left": "一方の個体", "right": "他方の個体"},
  "戻り値": "正規順の組"
} */
std::pair<std::string, std::string> canonical_key(const best::ParticipantId& left, const best::ParticipantId& right) {
    if (left.value <= right.value)
        return {left.value, right.value};
    return {right.value, left.value};
}

/* {
  "責務": {"validate_pair": "対局成績に使う2個体のIDが有効で、互いに異なるか検査する"},
  "引数": {"left": "一方の個体", "right": "他方の個体"},
  "エラー": {"std::invalid_argument": "不正ID、または同一個体"}
} */
void validate_pair(const best::ParticipantId& left, const best::ParticipantId& right) {
    if (!is_participant_id(left.value) || !is_participant_id(right.value))
        throw std::invalid_argument("matchup participant ID must be a lowercase SHA-256 identifier");
    if (left == right)
        throw std::invalid_argument("matchup requires two different participants");
}

/* {
  "責務": {"split_records": "LF終端の行へ分け、先頭行がheaderであることを確認する"},
  "引数": {"serialized": "読み込む文書", "header": "期待する先頭行"},
  "戻り値": "headerを除いた行一覧",
  "エラー": {"std::runtime_error": "末尾LFがない、空行がある、headerが違う"}
} */
std::vector<std::string_view> split_records(std::string_view serialized, std::string_view header) {
    if (serialized.empty() || serialized.back() != '\n')
        throw std::runtime_error("record document must end with LF");
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start < serialized.size()) {
        const std::size_t end = serialized.find('\n', start);
        const std::string_view line = serialized.substr(start, end - start);
        if (line.empty())
            throw std::runtime_error("empty record line is not allowed");
        lines.push_back(line);
        start = end + 1;
    }
    if (lines.empty() || lines.front() != header)
        throw std::runtime_error("unknown document header");
    lines.erase(lines.begin());
    return lines;
}

/* {
  "責務": {"split_fields": "1行をtab区切りのfieldへ分割し、field数を検査する"},
  "引数": {"line": "分割する行", "expected": "期待するfield数"},
  "戻り値": "空fieldを保持したfield一覧",
  "エラー": {"std::runtime_error": "field数が違う"}
} */
std::vector<std::string_view> split_fields(std::string_view line, std::size_t expected) {
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t separator = line.find('\t', start);
        if (separator == std::string_view::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, separator - start));
        start = separator + 1;
    }
    if (fields.size() != expected)
        throw std::runtime_error("unexpected field count in record");
    return fields;
}

/* {
  "責務": {"parse_count": "数字fieldを非負整数として厳密に読み取る"},
  "引数": {"value": "読み取るfield"},
  "戻り値": "読み取った整数",
  "エラー": {"std::runtime_error": "数字以外を含む"}
} */
std::uint64_t parse_count(std::string_view value) {
    std::uint64_t result = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size())
        throw std::runtime_error("invalid count field");
    return result;
}

} /* namespace */

/* {
  "責務": {"league_role_name": "LeagueRoleを保存形式の英小文字名へ変換する"},
  "引数": {"role": "変換する役割"},
  "戻り値": "main / main_exploiter / league_exploiter / historical / specialist_exploiterのいずれか"
} */
std::string_view league_role_name(LeagueRole role) noexcept {
    switch (role) {
    case LeagueRole::main:
        return "main";
    case LeagueRole::main_exploiter:
        return "main_exploiter";
    case LeagueRole::league_exploiter:
        return "league_exploiter";
    case LeagueRole::historical:
        return "historical";
    case LeagueRole::specialist_exploiter:
        return "specialist_exploiter";
    }
    return "invalid";
}

/* {
  "責務": {"parse_league_role": "保存形式の名前をLeagueRoleへ変換する"},
  "引数": {"name": "league_role_nameと同じ名前"},
  "戻り値": "対応する役割",
  "エラー": {"std::invalid_argument": "未知の名前"}
} */
LeagueRole parse_league_role(std::string_view name) {
    constexpr std::array<LeagueRole, 5> roles{LeagueRole::main, LeagueRole::main_exploiter,
                                              LeagueRole::league_exploiter, LeagueRole::historical,
                                              LeagueRole::specialist_exploiter};
    for (const LeagueRole role : roles) {
        if (league_role_name(role) == name)
            return role;
    }
    throw std::invalid_argument("unknown league role name");
}

/* {
  "責務": {"assign": "登録済み参加者に役割を割り当てる。同じ個体の既存割当は置き換える"},
  "引数": {"registry": "登録済み個体のRegistry", "participant": "割り当てる個体のID", "role": "割り当てる役割"},
  "処理": ["未登録IDを拒否する", "roleがmainで別個体が既にMainなら拒否する", "割当を記録する"],
  "戻り値": "なし",
  "エラー": {"std::invalid_argument": "未登録ID、またはMainの重複"}
} */
void LeagueRoleTable::assign(const best::ParticipantRegistry& registry, const best::ParticipantId& participant,
                             LeagueRole role) {
    if (registry.find(participant) == nullptr)
        throw std::invalid_argument("league role target is not registered");
    if (role == LeagueRole::main) {
        for (const auto& [value, existing] : roles_) {
            if (existing == LeagueRole::main && value != participant.value)
                throw std::invalid_argument("main role is already assigned to another participant");
        }
    }
    roles_[participant.value] = role;
}

/* {
  "責務": {"role_of": "参加者に割り当てられた役割を検索する"},
  "引数": {"participant": "検索する個体ID"},
  "戻り値": "割当済みの役割、未割当ならstd::nullopt"
} */
std::optional<LeagueRole> LeagueRoleTable::role_of(const best::ParticipantId& participant) const noexcept {
    const auto found = roles_.find(participant.value);
    if (found == roles_.end())
        return std::nullopt;
    return found->second;
}

/* {
  "責務": {"main": "現在のMainの個体IDを返す"},
  "戻り値": "Mainの個体ID、未割当ならstd::nullopt"
} */
std::optional<best::ParticipantId> LeagueRoleTable::main() const {
    for (const auto& [value, role] : roles_) {
        if (role == LeagueRole::main)
            return best::ParticipantId{value};
    }
    return std::nullopt;
}

/* {
  "責務": {"roles": "割当内容をID順で参照する"},
  "戻り値": "ParticipantIdの値をkeyにした役割map"
} */
const std::map<std::string, LeagueRole>& LeagueRoleTable::roles() const noexcept {
    return roles_;
}

/* {
  "責務": {"serialize_league_roles": "役割割当をversion付きのtab区切りテキストへ変換する"},
  "引数": {"table": "保存する役割表"},
  "戻り値": "UTF-8のkadoka.league_roles.v1文書。ID順のR行を持つ"
} */
std::string serialize_league_roles(const LeagueRoleTable& table) {
    std::string output = "kadoka.league_roles.v1\n";
    for (const auto& [value, role] : table.roles()) {
        output += "R\t";
        output += value;
        output += '\t';
        output += league_role_name(role);
        output += '\n';
    }
    return output;
}

/* {
  "責務": {"deserialize_league_roles": "保存文書を読み、Registryに登録済みの個体だけを役割へ復元する"},
  "引数": {"registry": "登録済み個体のRegistry", "serialized": "読み込む文書"},
  "戻り値": "復元した役割表",
  "エラー": {"std::runtime_error": "文書の構文が不正", "std::invalid_argument": "未登録ID・不明な役割・Mainの重複"}
} */
LeagueRoleTable deserialize_league_roles(const best::ParticipantRegistry& registry, std::string_view serialized) {
    LeagueRoleTable table;
    for (const std::string_view line : split_records(serialized, "kadoka.league_roles.v1")) {
        const std::vector<std::string_view> fields = split_fields(line, 3);
        if (fields[0] != "R")
            throw std::runtime_error("unknown league role record");
        table.assign(registry, best::ParticipantId{std::string(fields[1])}, parse_league_role(fields[2]));
    }
    return table;
}

/* {
  "責務": {"record_result": "確定した1局の結果を両参加者の対局成績へ加算する"},
  "引数": {"black": "先手の個体ID", "white": "後手の個体ID", "result": "先手視点の対局結果"},
  "処理": ["不正IDと自己対局を拒否する", "組の正規順に勝ち数または引分け数を加算する"],
  "戻り値": "なし",
  "エラー": {"std::invalid_argument": "不正ID、または自己対局"}
} */
void MatchupMatrix::record_result(const best::ParticipantId& black, const best::ParticipantId& white,
                                  GameResult result) {
    validate_pair(black, white);
    MatchupCount& count = entries_[canonical_key(black, white)];
    const bool black_is_first = black.value < white.value;
    switch (result) {
    case GameResult::black_win:
        (black_is_first ? count.first_wins : count.second_wins) += 1;
        break;
    case GameResult::white_win:
        (black_is_first ? count.second_wins : count.first_wins) += 1;
        break;
    case GameResult::draw:
        count.draws += 1;
        break;
    }
}

/* {
  "責務": {"record": "視点の参加者から見た2個体の対局成績を返す"},
  "引数": {"focal": "視点の個体ID", "opponent": "相手の個体ID"},
  "戻り値": "勝ち・負け・引分けの局数。対局が無ければ0を含む成績"
} */
MatchupRecord MatchupMatrix::record(const best::ParticipantId& focal, const best::ParticipantId& opponent) const {
    const auto found = entries_.find(canonical_key(focal, opponent));
    if (found == entries_.end())
        return {};
    const MatchupCount& count = found->second;
    const bool focal_is_first = focal.value < opponent.value;
    MatchupRecord record;
    record.wins = focal_is_first ? count.first_wins : count.second_wins;
    record.losses = focal_is_first ? count.second_wins : count.first_wins;
    record.draws = count.draws;
    return record;
}

/* {
  "責務": {"win_probability": "視点の参加者が相手に勝つ確率を、未対局の0.5へ寄せて推定する"},
  "引数": {"focal": "視点の個体ID", "opponent": "相手の個体ID"},
  "戻り値": "(勝ち + 引分けの半分 + 1) / (対局数 + 2)。0より大きく1より小さい",
  "処理": ["対局成績を視点から取り出す", "1勝1敗の事前分布を加えて割る"]
} */
double MatchupMatrix::win_probability(const best::ParticipantId& focal, const best::ParticipantId& opponent) const {
    const MatchupRecord record = this->record(focal, opponent);
    const double games = static_cast<double>(record.wins + record.losses + record.draws);
    const double wins = static_cast<double>(record.wins) + 0.5 * static_cast<double>(record.draws) + 1.0;
    return wins / (games + 2.0);
}

/* {
  "責務": {"entries": "正規順の組ごとの対局成績を参照する"},
  "戻り値": "組の正規順をkeyにした成績map"
} */
const std::map<std::pair<std::string, std::string>, MatchupCount>& MatchupMatrix::entries() const noexcept {
    return entries_;
}

/* {
  "責務": {"matchup_matrix_from_history": "RatingStoreの対局履歴から成績表を作る"},
  "引数": {"store": "対局履歴を持つRatingStore"},
  "戻り値": "履歴の全対局を追加したMatchupMatrix",
  "エラー": {"std::invalid_argument": "履歴に不正な対局がある場合"}
} */
MatchupMatrix matchup_matrix_from_history(const RatingStore& store) {
    MatchupMatrix matrix;
    for (const RatingHistoryEntry& entry : store.history())
        matrix.record_result(entry.black, entry.white, entry.result);
    return matrix;
}

/* {
  "責務": {"serialize_matchup_matrix": "対局成績表をversion付きのtab区切りテキストへ変換する"},
  "引数": {"matrix": "保存する成績表"},
  "戻り値": "UTF-8のkadoka.matchup_matrix.v1文書。正規順の組ごとのM行を持つ"
} */
std::string serialize_matchup_matrix(const MatchupMatrix& matrix) {
    std::string output = "kadoka.matchup_matrix.v1\n";
    for (const auto& [key, count] : matrix.entries()) {
        output += "M\t" + key.first + '\t' + key.second + '\t' + std::to_string(count.first_wins) + '\t' +
                  std::to_string(count.second_wins) + '\t' + std::to_string(count.draws) + '\n';
    }
    return output;
}

/* {
  "責務": {"deserialize_matchup_matrix": "保存文書から対局成績表を復元する"},
  "引数": {"serialized": "読み込む文書"},
  "戻り値": "復元した成績表",
  "エラー": {"std::runtime_error": "文書の構文が不正", "std::invalid_argument": "不正ID・組の順序違反・重複・対局数0"}
} */
MatchupMatrix deserialize_matchup_matrix(std::string_view serialized) {
    MatchupMatrix matrix;
    for (const std::string_view line : split_records(serialized, "kadoka.matchup_matrix.v1")) {
        const std::vector<std::string_view> fields = split_fields(line, 6);
        if (fields[0] != "M")
            throw std::runtime_error("unknown matchup record");
        const best::ParticipantId first{std::string(fields[1])};
        const best::ParticipantId second{std::string(fields[2])};
        validate_pair(first, second);
        if (!(first.value < second.value))
            throw std::invalid_argument("matchup pair must be stored in canonical order");
        MatchupCount count;
        count.first_wins = parse_count(fields[3]);
        count.second_wins = parse_count(fields[4]);
        count.draws = parse_count(fields[5]);
        if (count.first_wins + count.second_wins + count.draws == 0)
            throw std::invalid_argument("matchup record must contain at least one game");
        const auto [entry, inserted] = matrix.entries_.emplace(std::make_pair(first.value, second.value), count);
        (void)entry;
        if (!inserted)
            throw std::invalid_argument("duplicate matchup pair");
    }
    return matrix;
}

/* {
  "責務": {"pfsp_weight": "推定勝率から、負け越す相手ほど大きいPFSP重みを返す"},
  "引数": {"win_probability": "視点の推定勝率"},
  "戻り値": "(1 - 勝率)の2乗。勝率が低い相手ほど大きい"
} */
double pfsp_weight(double win_probability) noexcept {
    const double loss_probability = 1.0 - win_probability;
    return loss_probability * loss_probability;
}

/* {
  "責務": {"candidate_opponents": "役割に従ってfocalが対局すべき相手候補を返す"},
  "引数": {"roles": "役割表", "focal": "対局を計画する個体"},
  "戻り値": "候補の個体ID一覧。historicalは空、mainとleague_exploiterは他の全個体、main_exploiterとspecialist_exploiterはMainのみ（Mainが未割当なら空）",
  "エラー": {"std::invalid_argument": "focalに役割が割り当てられていない"},
  "補足": {"specialist_exploiter": "局面種別による絞り込みは未実装（依存: 局面種別の分類Issue）"}
} */
std::vector<best::ParticipantId> candidate_opponents(const LeagueRoleTable& roles, const best::ParticipantId& focal) {
    const std::optional<LeagueRole> focal_role = roles.role_of(focal);
    if (!focal_role)
        throw std::invalid_argument("focal participant has no league role");

    std::vector<best::ParticipantId> candidates;
    switch (*focal_role) {
    case LeagueRole::historical:
        return candidates;
    case LeagueRole::main_exploiter:
    case LeagueRole::specialist_exploiter:
        if (const std::optional<best::ParticipantId> main = roles.main())
            candidates.push_back(*main);
        return candidates;
    case LeagueRole::main:
    case LeagueRole::league_exploiter:
        break;
    }

    for (const auto& [value, role] : roles.roles()) {
        (void)role;
        if (value != focal.value)
            candidates.push_back(best::ParticipantId{value});
    }
    return candidates;
}

/* {
  "責務": {"rank_opponents": "候補をPFSP重みの高い順（同順はID順）に並べ替える"},
  "引数": {"matrix": "対局成績表", "focal": "視点の個体", "candidates": "相手候補の一覧"},
  "戻り値": "優先度の高い順の相手一覧",
  "エラー": {"std::invalid_argument": "候補にfocal自身または重複がある"}
} */
std::vector<OpponentPriority> rank_opponents(const MatchupMatrix& matrix, const best::ParticipantId& focal,
                                             const std::vector<best::ParticipantId>& candidates) {
    std::vector<OpponentPriority> ranked;
    ranked.reserve(candidates.size());
    std::set<std::string> seen;
    for (const best::ParticipantId& opponent : candidates) {
        if (opponent == focal)
            throw std::invalid_argument("focal participant cannot be its own opponent");
        if (!seen.insert(opponent.value).second)
            throw std::invalid_argument("duplicate opponent candidate");
        const double probability = matrix.win_probability(focal, opponent);
        ranked.push_back(OpponentPriority{opponent, probability, pfsp_weight(probability)});
    }
    std::sort(ranked.begin(), ranked.end(), [](const OpponentPriority& left, const OpponentPriority& right) {
        if (left.weight != right.weight)
            return left.weight > right.weight;
        return left.opponent.value < right.opponent.value;
    });
    return ranked;
}

/* {
  "責務": {"plan_opponents": "役割に従う候補をPFSP重みで並べ、focalの次の対局相手の優先順を作る"},
  "引数": {"roles": "役割表", "matrix": "対局成績表", "focal": "対局を計画する個体"},
  "戻り値": "優先度の高い順の相手一覧。候補が無ければ空",
  "エラー": {"std::invalid_argument": "focalに役割が割り当てられていない"}
} */
std::vector<OpponentPriority> plan_opponents(const LeagueRoleTable& roles, const MatchupMatrix& matrix,
                                             const best::ParticipantId& focal) {
    return rank_opponents(matrix, focal, candidate_opponents(roles, focal));
}

/* {
  "責務": {"promote_main": "候補を新しいMainへ昇格し、既存のMainを historical へ降格する。公式昇格判定は呼び出し側で済ませる"},
  "引数": {"table": "更新する役割表（失敗時は変更されない）", "registry": "登録済み個体のRegistry", "candidate": "新しいMainにする個体ID"},
  "処理": ["候補が既にMainなら何もしない", "既存のMainがあれば historical に変更する", "候補を main に割り当てる", "全処理を複製表で行い成功時だけ反映する"],
  "戻り値": "なし",
  "エラー": {"std::invalid_argument": "候補が未登録"}
} */
void promote_main(LeagueRoleTable& table, const best::ParticipantRegistry& registry,
                  const best::ParticipantId& candidate) {
    const std::optional<best::ParticipantId> current_main = table.main();
    if (current_main.has_value() && *current_main == candidate)
        return;
    // 途中で例外が出ても元の表を壊さないよう、複製表で順に割り当てる。
    LeagueRoleTable updated = table;
    if (current_main.has_value())
        updated.assign(registry, *current_main, LeagueRole::historical);
    updated.assign(registry, candidate, LeagueRole::main);
    table = std::move(updated);
}

/* {
  "責務": {"specialist_kind_name": "SpecialistKindを保存形式の英小文字名へ変換する"},
  "引数": {"kind": "変換する局面種別"},
  "戻り値": "opening / endgame / defense / aggressionのいずれか"
} */
std::string_view specialist_kind_name(SpecialistKind kind) noexcept {
    switch (kind) {
    case SpecialistKind::opening:
        return "opening";
    case SpecialistKind::endgame:
        return "endgame";
    case SpecialistKind::defense:
        return "defense";
    case SpecialistKind::aggression:
        return "aggression";
    }
    return "invalid";
}

/* {
  "責務": {"parse_specialist_kind": "保存形式の名前をSpecialistKindへ変換する"},
  "引数": {"name": "specialist_kind_nameと同じ名前"},
  "戻り値": "対応する局面種別",
  "エラー": {"std::invalid_argument": "未知の名前"}
} */
SpecialistKind parse_specialist_kind(std::string_view name) {
    constexpr std::array<SpecialistKind, 4> kinds{SpecialistKind::opening, SpecialistKind::endgame,
                                                  SpecialistKind::defense, SpecialistKind::aggression};
    for (const SpecialistKind kind : kinds) {
        if (specialist_kind_name(kind) == name)
            return kind;
    }
    throw std::invalid_argument("unknown specialist kind name");
}

} /* namespace kadoka::league */
