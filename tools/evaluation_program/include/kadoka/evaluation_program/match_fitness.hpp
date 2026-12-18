#pragma once

/*
{
  "責務": {},
  "補足": ["#319 Match fitness（ローカル版）。AI Pool / League の対局とは別で、League 登録と Hall of Fame の永続化は未実装", "対局による適応度を求める。Evaluation Program を αβ探索の葉の評価に使って固定の条件で先後を入れ替えて指し、勝率を返す", "alpha_beta_search.hpp（探索）", "kadoka_shogi_core（終局判定・着手）"]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

/*
{
  "責務": {"MatchSettings": "対局の固定条件（開始局面・手数上限・探索の深さとノード数）"},
  "フィールド": {"opening_sfens": "開始局面のSFEN（各局面を先後入れ替えて2局指す）", "max_plies": "手数の上限（超えたら駒の差で判定）", "search_depth": "αβ探索の深さ", "node_limit": "1手あたりの探索ノード数の上限"},
  "補足": ["#319 仮の値。値は既定の探索予算と同じ桁にした初期値で、学習の成績で調整する"]
}
*/
struct MatchSettings {
    std::vector<std::string> opening_sfens{};
    int max_plies = 40;               // #319 仮の値
    int search_depth = 1;             // #319 仮の値
    std::int64_t node_limit = 100000; // #319 仮の値
};

/*
{
  "責務": {"match_score": "subject の勝率（引き分けは0.5）を [0,1] で返す"},
  "処理": ["各開始局面について先手と後手を入れ替えて2局指す", "各手で手番側の評価器で探索して指す", "終局・手数上限で勝敗を決める", "全局の平均を返す"],
  "引数": {"subject": "評価する側の評価器", "reference": "相手の評価器", "settings": "対局の条件"},
  "戻り値": {"score": "subject の平均得点（勝ち1・引き分け0.5・負け0）"},
  "副作用": {},
  "エラー": {},
  "補足": ["開始局面が空、またはSFENが不正なら std::invalid_argument"]
}
*/
/*
{
  "責務": {"ScoreSummary": "対局の得点の平均と標準誤差（計測の枠。閾値の根拠に使う）"},
  "フィールド": {"mean": "平均得点", "standard_error": "平均の標準誤差（標本の標準偏差 / 局数の平方根）", "games": "局数"},
  "補足": ["局数が1未満なら平均は0、標準誤差は0", "League（#302）の局数が増えたら、閾値の根拠として同じ式で計測する"]
}
*/
struct ScoreSummary {
    double mean = 0.0;
    double standard_error = 0.0;
    std::size_t games = 0;
};

/*
{
  "責務": {"summarize_points": "局ごとの得点から平均と標準誤差を求める"},
  "処理": ["局数を数える", "平均を求める", "標本の標準偏差を求める", "局数の平方根で割って標準誤差にする"],
  "引数": {"points": "局ごとの得点（勝ち1・引き分け0.5・負け0）"},
  "戻り値": {"summary": "平均・標準誤差・局数"},
  "副作用": {},
  "エラー": {},
  "補足": ["空なら全て0を返す"]
}
*/
[[nodiscard]] ScoreSummary summarize_points(const std::vector<double>& points);

/*
{
  "責務": {"match_points": "subject の局ごとの得点を返す（match_score と同じ手順。先後入替え）"},
  "処理": ["各開始局面について先後を入れ替えて2局指す", "局ごとの得点を並べる"],
  "引数": {"subject": "評価する側の評価器", "reference": "相手の評価器", "settings": "対局の条件"},
  "戻り値": {"points": "局ごとの得点"},
  "副作用": {},
  "エラー": {},
  "補足": ["開始局面が空、またはSFENが不正なら std::invalid_argument"]
}
*/
[[nodiscard]] std::vector<double> match_points(const alpha_beta::Evaluator& subject,
                                               const alpha_beta::Evaluator& reference, const MatchSettings& settings);

[[nodiscard]] double match_score(const alpha_beta::Evaluator& subject, const alpha_beta::Evaluator& reference,
                                 const MatchSettings& settings);

/*
{
  "責務": {"LeagueResult": "League の1組の対局結果（相手・局数・得点）"},
  "フィールド": {"opponent_id": "相手の識別子（空でない ASCII の語）", "games": "局数（1以上）", "points": "得点（0以上 games 以下、0.5 刻み）"},
  "補足": ["#302 の League 本体が出す結果の入力形式。League 未実装のため、ここでは形式と検査だけを定める"]
}
*/
struct LeagueResult {
    std::string opponent_id;
    std::size_t games = 0;
    double points = 0.0;
};

/*
{
  "責務": {"parse_league_results": "League 結果の tab 区切りテキストを読み、形式を検査する"},
  "処理": ["1行目がヘッダー kadoka.league_results.v1 か確かめる", "各行を opponent_id・games・points に分ける", "値の範囲・0.5刻み・重複（相手ごとに1行）を検査する"],
  "引数": {"text": "LF 区切りのテキスト（末尾の改行を必要とする）"},
  "戻り値": {"results": "読んだ結果（相手の順）"},
  "副作用": {},
  "エラー": {},
  "補足": ["形式・範囲・重複の不正は std::invalid_argument"]
}
*/
[[nodiscard]] std::vector<LeagueResult>
parse_league_results(std::string_view text); // #302 League 結果の入力形式（PARTICIPANT_REGISTRY_V1 と同じ検査方針）

/*
{
  "責務": {"league_score": "League 結果から相手をまたいだ得点率を求める"},
  "処理": ["空なら例外にする", "得点の合計を局数の合計で割る"],
  "引数": {"results": "結果（parse_league_results で検査済みであること）"},
  "戻り値": {"score": "[0,1] の得点率"},
  "副作用": {},
  "エラー": {},
  "補足": ["空の結果は std::invalid_argument"]
}
*/
[[nodiscard]] double league_score(const std::vector<LeagueResult>& results);

/*
{
  "責務": {"LeagueProvider": "個体の式から League の結果を得る関数（League 本体の接続点）"},
  "補足": ["#302 の League が実装されるまで、呼び出し側が結果の供給元を与える"]
}
*/
using LeagueProvider = std::function<std::vector<LeagueResult>(
    const std::string& canonical_text)>; // #302 League 本体の接続点（未実装の依存）

/*
{
  "責務": {"procedural_openings": "乱数の種から、手続き的に生成した開始局面の SFEN を作る（学習用と保留用を種で分ける）"},
  "処理": ["初期局面から、合法手を乱数で選んで指定手数だけ進める", "終局になれば、そこで止める", "局面の SFEN を集める"],
  "引数": {"seed": "乱数の種", "count": "局面の数", "plies": "1局面あたりの手数"},
  "戻り値": {"sfens": "開始局面の SFEN"},
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::vector<std::string> procedural_openings(std::uint64_t seed, std::size_t count, int plies);

} // namespace kadoka::evaluation_program
