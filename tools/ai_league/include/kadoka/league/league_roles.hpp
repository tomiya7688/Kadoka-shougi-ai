#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/rating_store.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::league {

/* {
  "責務": {"LeagueRole": "AI Poolで参加者が担う役割を表す"},
  "補足": {"main": "Kadoka Best候補", "main_exploiter": "現在Mainの弱点を狙う", "league_exploiter": "Pool全体の穴を狙う", "historical": "凍結済みcheckpointで対局しない", "specialist_exploiter": "局面種別の弱点を狙う"}
} */
enum class LeagueRole { main, main_exploiter, league_exploiter, historical, specialist_exploiter };

/* {
  "責務": {"league_role_name": "LeagueRoleを保存形式の英小文字名へ変換する"},
  "引数": {"role": "変換する役割"},
  "戻り値": "main / main_exploiter / league_exploiter / historical / specialist_exploiterのいずれか"
} */
[[nodiscard]] std::string_view league_role_name(LeagueRole role) noexcept;

/* {
  "責務": {"parse_league_role": "保存形式の名前をLeagueRoleへ変換する"},
  "引数": {"name": "league_role_nameと同じ名前"},
  "戻り値": "対応する役割",
  "エラー": {"std::invalid_argument": "未知の名前"}
} */
[[nodiscard]] LeagueRole parse_league_role(std::string_view name);

/* {
  "責務": {"LeagueRoleTable": "登録済み参加者へ役割を割り当て、Mainを常に1個体だけに保つ"},
  "フィールド": {"roles_": "ParticipantIdの値をkeyにした役割map（ID順）"},
  "補足": {"制約": "割当対象はParticipantRegistryに登録済みであること。Mainは同時に1個体だけ"}
} */
class LeagueRoleTable {
  public:
    /* {
      "責務": {"assign": "登録済み参加者に役割を割り当てる。同じ個体の既存割当は置き換える"},
      "引数": {"registry": "登録済み個体のRegistry", "participant": "割り当てる個体のID", "role": "割り当てる役割"},
      "処理": ["未登録IDを拒否する", "roleがmainで別個体が既にMainなら拒否する", "割当を記録する"],
      "戻り値": "なし",
      "エラー": {"std::invalid_argument": "未登録ID、またはMainの重複"}
    } */
    void assign(const best::ParticipantRegistry& registry, const best::ParticipantId& participant, LeagueRole role);

    /* {
      "責務": {"role_of": "参加者に割り当てられた役割を検索する"},
      "引数": {"participant": "検索する個体ID"},
      "戻り値": "割当済みの役割、未割当ならstd::nullopt"
    } */
    [[nodiscard]] std::optional<LeagueRole> role_of(const best::ParticipantId& participant) const noexcept;

    /* {
      "責務": {"main": "現在のMainの個体IDを返す"},
      "戻り値": "Mainの個体ID、未割当ならstd::nullopt"
    } */
    [[nodiscard]] std::optional<best::ParticipantId> main() const;

    /* {
      "責務": {"roles": "割当内容をID順で参照する"},
      "戻り値": "ParticipantIdの値をkeyにした役割map"
    } */
    [[nodiscard]] const std::map<std::string, LeagueRole>& roles() const noexcept;

  private:
    std::map<std::string, LeagueRole> roles_;
};

/* {
  "責務": {"serialize_league_roles": "役割割当をversion付きのtab区切りテキストへ変換する"},
  "引数": {"table": "保存する役割表"},
  "戻り値": "UTF-8のkadoka.league_roles.v1文書。ID順のR行を持つ"
} */
[[nodiscard]] std::string serialize_league_roles(const LeagueRoleTable& table);

/* {
  "責務": {"deserialize_league_roles": "保存文書を読み、Registryに登録済みの個体だけを役割へ復元する"},
  "引数": {"registry": "登録済み個体のRegistry", "serialized": "読み込む文書"},
  "戻り値": "復元した役割表",
  "エラー": {"std::runtime_error": "文書の構文が不正", "std::invalid_argument": "未登録ID・不明な役割・Mainの重複"}
} */
[[nodiscard]] LeagueRoleTable deserialize_league_roles(const best::ParticipantRegistry& registry,
                                                       std::string_view serialized);

/* {
  "責務": {"promote_main": "候補を新しいMainへ昇格し、既存のMainを historical へ降格する。公式昇格判定は呼び出し側で済ませる"},
  "引数": {"table": "更新する役割表（失敗時は変更されない）", "registry": "登録済み個体のRegistry", "candidate": "新しいMainにする個体ID"},
  "処理": ["候補が既にMainなら何もしない", "既存のMainがあれば historical に変更する", "候補を main に割り当てる", "全処理を複製表で行い成功時だけ反映する"],
  "戻り値": "なし",
  "エラー": {"std::invalid_argument": "候補が未登録"},
  "補足": {"依存": "公式モデル昇格ゲート（CHAMPION_GATE）の合格判定は未実装。その決定を受けて本関数を呼ぶ"}
} */
void promote_main(LeagueRoleTable& table, const best::ParticipantRegistry& registry,
                  const best::ParticipantId& candidate);

/* {
  "責務": {"SpecialistKind": "Specialist Exploiterが狙う局面種別を表す。既定は序盤・終盤・防御・攻撃の4種"},
  "補足": {"opening": "序盤", "endgame": "終盤", "defense": "防御", "aggression": "攻撃", "未実装": "局面種別の分類（局面種別Issue）が無いため、対局相手の絞り込みには使っていない"}
} */
enum class SpecialistKind { opening, endgame, defense, aggression };

/* {
  "責務": {"specialist_kind_name": "SpecialistKindを保存形式の英小文字名へ変換する"},
  "引数": {"kind": "変換する局面種別"},
  "戻り値": "opening / endgame / defense / aggressionのいずれか"
} */
[[nodiscard]] std::string_view specialist_kind_name(SpecialistKind kind) noexcept;

/* {
  "責務": {"parse_specialist_kind": "保存形式の名前をSpecialistKindへ変換する"},
  "引数": {"name": "specialist_kind_nameと同じ名前"},
  "戻り値": "対応する局面種別",
  "エラー": {"std::invalid_argument": "未知の名前"}
} */
[[nodiscard]] SpecialistKind parse_specialist_kind(std::string_view name);

/* {
  "責務": {"MatchupRecord": "視点の参加者から見た2個体の対局成績を表す"},
  "フィールド": {"wins": "視点の参加者の勝ち数", "losses": "視点の参加者の負け数", "draws": "引分け数"}
} */
struct MatchupRecord {
    std::uint64_t wins = 0;
    std::uint64_t losses = 0;
    std::uint64_t draws = 0;
};

/* {
  "責務": {"MatchupCount": "組の正規順（ID値の小さい方がfirst）で2個体の対局成績を保持する"},
  "フィールド": {"first_wins": "正規順のfirstの勝ち数", "second_wins": "正規順のsecondの勝ち数", "draws": "引分け数"}
} */
struct MatchupCount {
    std::uint64_t first_wins = 0;
    std::uint64_t second_wins = 0;
    std::uint64_t draws = 0;
};

/* {
  "責務": {"MatchupMatrix": "2個体ごとの対局成績を保持し、結果の追加で勝率推定を更新する"},
  "フィールド": {"entries_": "正規順の組をkeyにした対局成績map（対局の無い組は持たない）"},
  "補足": {"制約": "同じ個体同士の対局は登録しない"}
} */
class MatchupMatrix {
  public:
    /* {
      "責務": {"record_result": "確定した1局の結果を両参加者の対局成績へ加算する"},
      "引数": {"black": "先手の個体ID", "white": "後手の個体ID", "result": "先手視点の対局結果"},
      "処理": ["不正IDと自己対局を拒否する", "組の正規順に勝ち数または引分け数を加算する"],
      "戻り値": "なし",
      "エラー": {"std::invalid_argument": "不正ID、または自己対局"}
    } */
    void record_result(const best::ParticipantId& black, const best::ParticipantId& white, GameResult result);

    /* {
      "責務": {"record": "視点の参加者から見た2個体の対局成績を返す"},
      "引数": {"focal": "視点の個体ID", "opponent": "相手の個体ID"},
      "戻り値": "勝ち・負け・引分けの局数。対局が無ければ0を含む成績"
    } */
    [[nodiscard]] MatchupRecord record(const best::ParticipantId& focal, const best::ParticipantId& opponent) const;

    /* {
      "責務": {"win_probability": "視点の参加者が相手に勝つ確率を、未対局の0.5へ寄せて推定する"},
      "引数": {"focal": "視点の個体ID", "opponent": "相手の個体ID"},
      "戻り値": "(勝ち + 引分けの半分 + 1) / (対局数 + 2)。0より大きく1より小さい",
      "処理": ["対局成績を視点から取り出す", "1勝1敗の事前分布を加えて割る"]
    } */
    [[nodiscard]] double win_probability(const best::ParticipantId& focal, const best::ParticipantId& opponent) const;

    /* {
      "責務": {"entries": "正規順の組ごとの対局成績を参照する"},
      "戻り値": "組の正規順をkeyにした成績map"
    } */
    [[nodiscard]] const std::map<std::pair<std::string, std::string>, MatchupCount>& entries() const noexcept;

  private:
    friend MatchupMatrix deserialize_matchup_matrix(std::string_view serialized);

    std::map<std::pair<std::string, std::string>, MatchupCount> entries_;
};

/* {
  "責務": {"matchup_matrix_from_history": "RatingStoreの対局履歴から成績表を作る"},
  "引数": {"store": "対局履歴を持つRatingStore"},
  "戻り値": "履歴の全対局を追加したMatchupMatrix",
  "エラー": {"std::invalid_argument": "履歴に不正な対局がある場合"}
} */
[[nodiscard]] MatchupMatrix matchup_matrix_from_history(const RatingStore& store);

/* {
  "責務": {"serialize_matchup_matrix": "対局成績表をversion付きのtab区切りテキストへ変換する"},
  "引数": {"matrix": "保存する成績表"},
  "戻り値": "UTF-8のkadoka.matchup_matrix.v1文書。正規順の組ごとのM行を持つ"
} */
[[nodiscard]] std::string serialize_matchup_matrix(const MatchupMatrix& matrix);

/* {
  "責務": {"deserialize_matchup_matrix": "保存文書から対局成績表を復元する"},
  "引数": {"serialized": "読み込む文書"},
  "戻り値": "復元した成績表",
  "エラー": {"std::runtime_error": "文書の構文が不正", "std::invalid_argument": "不正ID・組の順序違反・重複・対局数0"}
} */
[[nodiscard]] MatchupMatrix deserialize_matchup_matrix(std::string_view serialized);

/* {
  "責務": {"OpponentPriority": "対局相手候補の優先度と、その根拠になった推定勝率を保持する"},
  "フィールド": {"opponent": "相手個体", "win_probability": "視点の推定勝率", "weight": "PFSP重み"}
} */
struct OpponentPriority {
    best::ParticipantId opponent;
    double win_probability = 0.5;
    double weight = 0.25;
};

/* {
  "責務": {"pfsp_weight": "推定勝率から、負け越す相手ほど大きいPFSP重みを返す"},
  "引数": {"win_probability": "視点の推定勝率"},
  "戻り値": "(1 - 勝率)の2乗。勝率が低い相手ほど大きい"
} */
[[nodiscard]] double pfsp_weight(double win_probability) noexcept;

/* {
  "責務": {"candidate_opponents": "役割に従ってfocalが対局すべき相手候補を返す"},
  "引数": {"roles": "役割表", "focal": "対局を計画する個体"},
  "戻り値": "候補の個体ID一覧。historicalは空、mainとleague_exploiterは他の全個体、main_exploiterとspecialist_exploiterはMainのみ（Mainが未割当なら空）",
  "エラー": {"std::invalid_argument": "focalに役割が割り当てられていない"},
  "補足": {"未実装": "specialist_exploiterの局面種別による絞り込みは未実装（依存: 局面種別の分類Issue）"}
} */
[[nodiscard]] std::vector<best::ParticipantId> candidate_opponents(const LeagueRoleTable& roles,
                                                                   const best::ParticipantId& focal);

/* {
  "責務": {"rank_opponents": "候補をPFSP重みの高い順（同順はID順）に並べ替える"},
  "引数": {"matrix": "対局成績表", "focal": "視点の個体", "candidates": "相手候補の一覧"},
  "戻り値": "優先度の高い順の相手一覧",
  "エラー": {"std::invalid_argument": "候補にfocal自身または重複がある"}
} */
[[nodiscard]] std::vector<OpponentPriority> rank_opponents(const MatchupMatrix& matrix,
                                                           const best::ParticipantId& focal,
                                                           const std::vector<best::ParticipantId>& candidates);

/* {
  "責務": {"plan_opponents": "役割に従う候補をPFSP重みで並べ、focalの次の対局相手の優先順を作る"},
  "引数": {"roles": "役割表", "matrix": "対局成績表", "focal": "対局を計画する個体"},
  "戻り値": "優先度の高い順の相手一覧。候補が無ければ空",
  "エラー": {"std::invalid_argument": "focalに役割が割り当てられていない"}
} */
[[nodiscard]] std::vector<OpponentPriority> plan_opponents(const LeagueRoleTable& roles, const MatchupMatrix& matrix,
                                                           const best::ParticipantId& focal);

} /* namespace kadoka::league */
