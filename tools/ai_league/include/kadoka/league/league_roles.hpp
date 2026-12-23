#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::league {

/*
{
  "責務": {
    "LeagueRole": "リーグ内で個体が担う役割を識別する（Issue #234）。Historical と Specialist Exploiter は本Issueの対象外"
  }
}
*/
enum class LeagueRole {
    main,
    main_exploiter,
    league_exploiter,
};

/*
{
  "責務": {
    "Outcome": "対局結果を、その対局の対象個体の視点で表す"
  }
}
*/
enum class Outcome {
    win,
    draw,
    loss,
};

/*
{
  "責務": {
    "MatchupRecord": "ある個体が別の個体に対して得た勝ち・引き分け・負けの数を保持する"
  },
  "フィールド": {
    "wins": "勝ち数",
    "draws": "引き分け数",
    "losses": "負け数"
  }
}
*/
struct MatchupRecord {
    std::uint64_t wins = 0;
    std::uint64_t draws = 0;
    std::uint64_t losses = 0;

    /*
    {
      "責務": "games: 対局数の合計を返す",
      "戻り値": "wins + draws + losses"
    }
    */
    [[nodiscard]] std::uint64_t games() const noexcept;
};

/*
{
  "責務": {
    "MatchupMatrix": "個体どうしの対局成績を、個体の組ごとに保持する。Rating とは別に苦手な相手を判定する入力になる（Issue #234）"
  },
  "処理": "record() は対象個体の行と相手の行を同時に更新し、双方の成績を常に整合させる"
}
*/
class MatchupMatrix {
  public:
    /*
    {
      "責務": "record: 1局の結果を対象個体と相手の双方の成績へ反映する",
      "引数": {
        "subject": "結果の対象となる個体",
        "opponent": "対局相手",
        "outcome": "subject 視点の結果"
      },
      "例外": "subject と opponent が同一の場合は std::invalid_argument を送出する",
      "副作用": "subject 行に outcome を、opponent 行に反転した outcome を加算する"
    }
    */
    void record(const best::ParticipantId& subject, const best::ParticipantId& opponent, Outcome outcome);

    /*
    {
      "責務": "record_of: subject が opponent に対して得た成績を返す",
      "引数": {
        "subject": "成績を調べる個体",
        "opponent": "相手の個体"
      },
      "戻り値": "対局が無ければ全て0の MatchupRecord"
    }
    */
    [[nodiscard]] MatchupRecord record_of(const best::ParticipantId& subject,
                                          const best::ParticipantId& opponent) const;

    /*
    {
      "責務": "expected_score: subject が opponent に対して期待される得点率を、事前値で平滑化して返す",
      "引数": {
        "subject": "得点率を求める個体",
        "opponent": "相手の個体",
        "prior_games": "事前に加える事前対局数（0以上の有限値）"
      },
      "戻り値": "(wins + 0.5 * draws + 0.5 * prior_games) / (games + prior_games)。対局が無く prior_games が 0 の場合は 0.5",
      "例外": "prior_games が負または非有限の場合は std::invalid_argument を送出する"
    }
    */
    [[nodiscard]] double expected_score(const best::ParticipantId& subject, const best::ParticipantId& opponent,
                                        double prior_games) const;

  private:
    std::map<std::pair<std::string, std::string>, MatchupRecord> records_;
};

/*
{
  "責務": {
    "RoleQuota": "1つのリーグで各役割に割り当てる人数の上限を保持する。既定値は仮の値（Issue #234 で後続の実験により調整する）"
  },
  "フィールド": {
    "main": "Main の人数",
    "main_exploiter": "Main Exploiter の人数",
    "league_exploiter": "League Exploiter の人数"
  }
}
*/
struct RoleQuota {
    std::size_t main = 1;             // 仮の値（Issue #234 で後続調整）
    std::size_t main_exploiter = 1;   // 仮の値（Issue #234 で後続調整）
    std::size_t league_exploiter = 1; // 仮の値（Issue #234 で後続調整）
};

/*
{
  "責務": {
    "RatedParticipant": "役割割り当ての入力となる個体と現在の rating を保持する"
  },
  "フィールド": {
    "id": "個体ID",
    "rating": "割り当て時点の rating"
  }
}
*/
struct RatedParticipant {
    best::ParticipantId id;
    double rating = 1500.0;
};

/*
{
  "責務": {
    "RoleAssignment": "個体1つに割り当てた役割を保持する"
  },
  "フィールド": {
    "id": "個体ID",
    "role": "割り当てた役割"
  }
}
*/
struct RoleAssignment {
    best::ParticipantId id;
    LeagueRole role = LeagueRole::main;
};

/*
{
  "責務": {
    "PfspOptions": "PFSP（Prioritized Fictitious Self-Play）の重み付けと、対戦相手の抽選条件を保持する。既定値は仮の値（Issue #234 で後続調整）"
  },
  "フィールド": {
    "exponent": "重みの指数 p。0 なら一様、大きいほど苦手な相手を強く優先する",
    "seed": "抽選に使う乱数seed。同じ入力と seed から同じ相手を返す"
  }
}
*/
struct PfspOptions {
    double exponent = 2.0; // 仮の値（Issue #234 で後続調整）
    std::uint64_t seed = 0;
};

/*
{
  "責務": {
    "ExploiterResetPolicy": "Exploiter を作り直す判定条件を保持する。既定値は仮の値（Issue #234 で後続調整）"
  },
  "フィールド": {
    "min_games": "判定に必要な最小対局数",
    "reset_threshold": "この得点率未満なら作り直す（0以上1以下）"
  }
}
*/
struct ExploiterResetPolicy {
    std::uint64_t min_games = 100; // 仮の値（Issue #234 で後続調整）
    double reset_threshold = 0.5;  // 仮の値（Issue #234 で後続調整）
};

/*
{
  "責務": "to_string: 役割を安定したID文字列へ変換する",
  "引数": "role: 変換する役割",
  "戻り値": "main / main_exploiter / league_exploiter のいずれか",
  "例外": "未定義の値は std::invalid_argument を送出する"
}
*/
[[nodiscard]] std::string_view to_string(LeagueRole role);

/*
{
  "責務": "pfsp_weight: 相手に対する得点率から PFSP の抽選重みを求める",
  "引数": {
    "expected_score": "自分の相手に対する得点率（0以上1以下）",
    "exponent": "重みの指数 p（0以上の有限値）"
  },
  "戻り値": "(1 - expected_score) の exponent 乗。exponent が 0 なら 1",
  "例外": "得点率が範囲外、または exponent が負・非有限の場合は std::invalid_argument を送出する"
}
*/
[[nodiscard]] double pfsp_weight(double expected_score, double exponent);

/*
{
  "責務": "select_pfsp_opponent: PFSP の重みに従って候補から対戦相手を1つ選ぶ",
  "引数": {
    "self": "対戦相手を選ぶ個体",
    "candidates": "候補の個体一覧（self を含んではならない）",
    "matrix": "対局成績",
    "options": "指数と seed"
  },
  "戻り値": "候補から重みに比例して選んだ個体。全候補の重みが0なら一様に選ぶ",
  "処理": "候補ごとに expected_score を求めて重みを作り、mt19937_64 の出力を 2^64 で割った値で累積重みから選ぶ",
  "例外": "候補が空、重複を含む、または self を含む場合は std::invalid_argument を送出する"
}
*/
[[nodiscard]] best::ParticipantId select_pfsp_opponent(const best::ParticipantId& self,
                                                       const std::vector<best::ParticipantId>& candidates,
                                                       const MatchupMatrix& matrix, const PfspOptions& options);

/*
{
  "責務": "select_opponent_for_role: 役割ごとの対戦相手の選び方に従って相手を1つ選ぶ",
  "引数": {
    "role": "対戦相手を選ぶ個体の役割",
    "self": "対戦相手を選ぶ個体",
    "main": "現在の Main の個体",
    "pool": "リーグの全個体（self を含んでよい）",
    "matrix": "対局成績",
    "options": "PFSP の指数と seed"
  },
  "戻り値": "Main と League Exploiter は PFSP で pool（self を除く）から選ぶ。Main Exploiter は main を返す",
  "例外": "Main Exploiter で self が main と同一、main が pool に無い、または候補が無い場合は std::invalid_argument を送出する"
}
*/
[[nodiscard]] best::ParticipantId select_opponent_for_role(LeagueRole role, const best::ParticipantId& self,
                                                           const best::ParticipantId& main,
                                                           const std::vector<best::ParticipantId>& pool,
                                                           const MatchupMatrix& matrix, const PfspOptions& options);

/*
{
  "責務": "assign_roles: rating の高い順に、役割の人数上限まで個体へ役割を割り当てる",
  "引数": {
    "candidates": "割り当て対象の個体と rating",
    "quota": "役割ごとの人数"
  },
  "戻り値": "rating 降順（同点は ID の昇順）で並べ、先頭から Main、Main Exploiter、League Exploiter の順に割り当てた一覧。上限を超えた個体は含めない",
  "例外": "候補数が quota の合計より少ない場合、または ID が重複する場合は std::invalid_argument を送出する"
}
*/
[[nodiscard]] std::vector<RoleAssignment> assign_roles(const std::vector<RatedParticipant>& candidates,
                                                       const RoleQuota& quota);

/*
{
  "責務": "should_reset_exploiter: Exploiter を作り直すべきかを、対象（現在の Main）に対する成績から判定する",
  "引数": {
    "record_vs_target": "Exploiter が現在の Main に対して得た成績",
    "policy": "判定条件"
  },
  "戻り値": "対局数が min_games 以上で、得点率が reset_threshold 未満なら true",
  "例外": "reset_threshold が 0 から 1 の範囲外、または非有限の場合は std::invalid_argument を送出する"
}
*/
[[nodiscard]] bool should_reset_exploiter(const MatchupRecord& record_vs_target, const ExploiterResetPolicy& policy);

} // namespace kadoka::league
