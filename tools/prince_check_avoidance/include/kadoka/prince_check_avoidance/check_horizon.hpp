#pragma once

/* { "責務": { "check_horizon": "候補手ごとの王手経路の数・CheckRouteSuppression・一様方策による P(Check≤H) の浅い推定を提供する（王子様 #410）" }, "依存": [ "kadoka_shogi_core", "check_routes" ], "補足": [ "H=2 は H=1 と同じ値になる。王手は相手の手番（奇数手目）にしか起きないため", "確率は相手と自分の合法手を一様に選ぶ仮定の下での値であり、探索の評価ではない" ] } */

#include "kadoka/prince_check_avoidance/check_routes.hpp"

namespace kadoka::prince_check {

/* { "責務": { "CandidateCheckProfile": "候補手1手の王手に関する診断値（経路数・抑止数・P(Check≤1)・P(Check≤3)・CheckabilityMap）を表す" }, "フィールド": { "route_count_after": "候補手の後に相手が王手できる合法手の数（CheckRouteCount(a)）", "route_count_before": "候補手を指さず相手が手番だった場合の王手手の数（ヌルムーブの近似）", "route_suppression": "route_count_before から route_count_after を引いた値（CheckRouteSuppression(a) の近似）", "legal_replies_after": "候補手の後の相手の合法手の数", "within1": "一様方策で次の相手手に王手が指される確率", "within3": "一様方策で3手以内（相手・自分・相手）に王手が指される確率の浅い推定", "map": "候補手の後の王手手の着地点ごとの数（CheckabilityMap）" }, "補足": [ "route_suppression は負にもなる（候補手が王手経路を増やす場合）" ] } */
struct CandidateCheckProfile {
    std::size_t route_count_after{0};
    std::size_t route_count_before{0};
    long long route_suppression{0};
    std::size_t legal_replies_after{0};
    double within1{0.0};
    double within3{0.0};
    CheckabilityMap map{};
};

/* { "責務": { "uniform_check_probability": "相手と自分の合法手を一様に選ぶ前提で、相手が H 手以内に王手を指す確率を求める" }, "処理": [ "horizon が 1 か 3 以外なら拒否する", "相手の合法手が無ければ 0 を返す（詰みは呼び出し側の Outcome Floor で扱う）", "H=1 は王手手の数を合法手の数で割る", "H=3 は相手の非王手手ごとに、自分の一様な応手後の相手の王手確率を加える" ], "引数": { "after_candidate": "候補手を指した後の局面（手番は相手）", "horizon": "1 か 3" }, "戻り値": { "probability": "0 以上 1 以下の確率" }, "副作用": {}, "エラー": { "invalid_argument": "horizon が 1 か 3 以外の場合、または合法手の適用に失敗した場合" } } */
[[nodiscard]] double uniform_check_probability(const shogi::Position& after_candidate, int horizon);

/* { "責務": { "analyze_candidate": "候補手1手について王手に関する診断値をまとめて求める" }, "処理": [ "候補手を指した後の局面で相手の王手経路を走査する", "候補手を指さず相手が手番だった局面（手番を入れ替えた局面）で王手経路を走査する", "抑止数・一様方策の確率・CheckabilityMap を求める" ], "引数": { "position": "自分が手番の局面", "candidate": "position の合法手" }, "戻り値": { "profile": "候補手の王手診断値" }, "副作用": {}, "エラー": { "invalid_argument": "candidate を適用できない場合" } } */
[[nodiscard]] CandidateCheckProfile analyze_candidate(const shogi::Position& position, const shogi::Move& candidate);

} // namespace kadoka::prince_check
