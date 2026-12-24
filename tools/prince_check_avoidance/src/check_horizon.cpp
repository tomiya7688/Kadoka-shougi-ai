#include "kadoka/prince_check_avoidance/check_horizon.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <stdexcept>

namespace kadoka::prince_check {

/* { "責務": { "uniform_check_probability": "相手と自分の合法手を一様に選ぶ前提で、相手が H 手以内に王手を指す確率を求める" }, "処理": [ "horizon が 1 か 3 以外なら拒否する", "相手の合法手が無ければ 0 を返す", "H=1 は王手手の数を合法手の数で割る", "H=3 は相手の非王手手ごとに、自分の一様な応手後の相手の王手確率を加える" ], "引数": { "after_candidate": "候補手を指した後の局面（手番は相手）", "horizon": "1 か 3" }, "戻り値": { "probability": "0 以上 1 以下の確率" }, "副作用": {}, "エラー": { "invalid_argument": "horizon が 1 か 3 以外の場合、または合法手の適用に失敗した場合" } } */
double uniform_check_probability(const shogi::Position& after_candidate, const int horizon) {
    if (horizon != 1 && horizon != 3)
        throw std::invalid_argument("prince_check: horizon must be 1 or 3");

    const CheckScan first = scan_checks(after_candidate);
    if (first.legal_count == 0)
        return 0.0;
    const double within1 = static_cast<double>(first.routes.size()) / static_cast<double>(first.legal_count);
    if (horizon == 1)
        return within1;

    /* { "確認": "相手の非王手手ごとに、自分の一様な応手の後に相手が王手を指す確率を平均して加える" } */
    const shogi::Color mover = shogi::opposite(after_candidate.side_to_move());
    double tail = 0.0;
    const std::vector<shogi::Move> opponent_moves = shogi::generate_legal_moves(after_candidate);
    for (const shogi::Move& reply : opponent_moves) {
        const shogi::Position after_reply = after_candidate.after_move(reply);
        if (shogi::is_in_check(after_reply, mover))
            continue;
        const std::vector<shogi::Move> own_moves = shogi::generate_legal_moves(after_reply);
        if (own_moves.empty())
            continue;
        double average = 0.0;
        for (const shogi::Move& own : own_moves) {
            const CheckScan later = scan_checks(after_reply.after_move(own));
            if (later.legal_count == 0)
                continue;
            average += static_cast<double>(later.routes.size()) / static_cast<double>(later.legal_count);
        }
        tail += average / static_cast<double>(own_moves.size());
    }
    const double probability = within1 + tail / static_cast<double>(first.legal_count);
    return probability > 1.0 ? 1.0 : probability;
}

/* { "責務": { "analyze_candidate": "候補手1手について王手に関する診断値をまとめて求める" }, "処理": [ "候補手を指した後の局面で相手の王手経路を走査する", "候補手を指さず相手が手番だった局面（手番を入れ替えた局面）で王手経路を走査する", "抑止数・一様方策の確率・CheckabilityMap を求める" ], "引数": { "position": "自分が手番の局面", "candidate": "position の合法手" }, "戻り値": { "profile": "候補手の王手診断値" }, "副作用": {}, "エラー": { "invalid_argument": "candidate を適用できない場合" } } */
CandidateCheckProfile analyze_candidate(const shogi::Position& position, const shogi::Move& candidate) {
    const shogi::Color mover = position.side_to_move();
    const shogi::Position after = position.after_move(candidate);
    const CheckScan after_scan = scan_checks(after);
    const CheckScan before_scan = scan_checks(with_side_to_move(position, shogi::opposite(mover)));

    CandidateCheckProfile profile;
    profile.route_count_after = after_scan.routes.size();
    profile.route_count_before = before_scan.routes.size();
    profile.route_suppression =
        static_cast<long long>(profile.route_count_before) - static_cast<long long>(profile.route_count_after);
    profile.legal_replies_after = after_scan.legal_count;
    profile.within1 = after_scan.legal_count == 0
                          ? 0.0
                          : static_cast<double>(after_scan.routes.size()) / static_cast<double>(after_scan.legal_count);
    profile.within3 = uniform_check_probability(after, 3);
    profile.map = build_checkability_map(after_scan.routes);
    return profile;
}

} // namespace kadoka::prince_check
