#include "kadoka/subway/route_tracker.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace kadoka::shogi::subway {

namespace {

/*
{
  "責務": { "find_blocker": "飛車の筋から行き先の筋へ最下段を進み、最初に道を塞ぐ駒の升を返す" },
  "引数": { "position": "局面", "features": "特徴量", "file": "行き先の筋", "color": "飛車の持ち主" },
  "戻り値": { "blocker": "塞ぐ駒の升。無ければ空（行き先の敵駒は取れるので塞がない）" }
}
*/
std::optional<Square> find_blocker(const Position& position, const TerritoryFeatures& features, int file, Color color) {
    const int start = features.rook.file;
    const int step = file > start ? 1 : -1;
    for (int current = start; current != file;) {
        current += step;
        const Square square{static_cast<std::uint8_t>(current), static_cast<std::uint8_t>(features.home_rank)};
        const Piece& piece = position.at(square);
        if (!piece.empty() && (current != file || piece.color == color)) {
            return square;
        }
    }
    return std::nullopt;
}

} // namespace

/*
{
  "責務": { "RouteTracker": "見る側と重みを設定する" },
  "引数": { "color": "飛車の持ち主", "weights": "RouteScore の重み" }
}
*/
RouteTracker::RouteTracker(Color color, RouteWeights weights) : color_(color), weights_(weights) {}

/*
{
  "責務": { "observe": "局面を観測して Rerouting と Railway State を更新する" },
  "処理": [
    "特徴量と路線を作る。横に2升以上走れる地下の飛車なら subway_origin にする",
    "飛車が無い（取られた・成った）時は、出撃済みなら Descendant、そうでなければ Outside",
    "保持する行き先が使えれば路線の値だけ更新し、使えなければ塞いだ駒を特定して別の行き先へ迂回する",
    "路線が無い観測が kAbandonAfterBlocked 回続いたら放棄する",
    "転線・接近・迂回の文脈を作り classify_railway_state で状態を決める"
  ],
  "引数": { "position": "局面" },
  "戻り値": { "snapshot": "観測の結果" }
}
*/
RouteSnapshot RouteTracker::observe(const Position& position) {
    RouteSnapshot now;
    now.features = extract_territory(position, color_);
    now.subway_origin = previous_.subway_origin ||
                        (now.features.has_rook && now.features.underground && now.features.horizontal_reach >= 2);
    now.surfaced =
        previous_.surfaced || (now.subway_origin && now.features.has_rook && now.features.rook_in_enemy_camp);
    now.abandoned = previous_.abandoned;
    now.reroute_count = previous_.reroute_count;

    if (!now.features.has_rook) {
        now.state = now.surfaced ? RailwayState::Descendant : RailwayState::Outside;
        now.route = destination_;
        previous_ = now;
        return now;
    }

    // 出撃後に敵陣を出た飛車は、地下鉄由来の中終盤として扱う
    if (now.surfaced && !now.features.rook_in_enemy_camp) {
        now.state = RailwayState::Descendant;
        now.route = destination_;
        previous_ = now;
        return now;
    }

    // 地下にいる飛車の「今の筋に留まる」路線は、保持する行き先（到着）でなければ転線先にしない
    std::vector<RookRoute> routes = plan_routes(position, color_, weights_);
    std::erase_if(routes, [&](const RookRoute& route) {
        return now.features.underground && route.destination_file == now.features.rook.file &&
               (!destination_ || destination_->destination_file != route.destination_file);
    });
    if (!now.features.rook_in_enemy_camp) {
        const auto same_file = [&](const RookRoute& route) {
            return destination_ && route.destination_file == destination_->destination_file;
        };
        const auto kept = std::find_if(routes.begin(), routes.end(), same_file);
        if (kept != routes.end()) {
            destination_ = *kept;
            blocked_streak_ = 0;
        } else if (!routes.empty()) {
            if (destination_) {
                const int rook_file = now.features.rook.file;
                const int before = destination_->destination_file - rook_file;
                const int after = routes.front().destination_file - rook_file;
                now.blocked = true;
                now.rerouted = true;
                now.reversed = before * after < 0;
                now.blocker = find_blocker(position, now.features, destination_->destination_file, color_);
                ++now.reroute_count;
            }
            destination_ = routes.front();
            blocked_streak_ = 0;
        } else {
            // 一度も路線を持っていない局面（初期配置など）は、塞がれたとは数えない
            now.blocked = destination_.has_value() || now.subway_origin;
            if (destination_) {
                now.blocker = find_blocker(position, now.features, destination_->destination_file, color_);
            }
            if (++blocked_streak_ >= kAbandonAfterBlocked && now.subway_origin) {
                now.abandoned = true;
            }
        }
        now.attack_delayed = !routes.empty() && std::none_of(routes.begin(), routes.end(),
                                                             [](const RookRoute& route) { return route.surface_exit; });
    }
    now.route = destination_;

    RouteProgress progress = RouteProgress::None;
    const bool moved_sideways = previous_.features.has_rook && previous_.features.underground &&
                                now.features.underground && previous_.features.rook.file != now.features.rook.file;
    if (now.rerouted) {
        progress = RouteProgress::Rerouting;
    } else if (moved_sideways && destination_ && destination_->destination_file == now.features.rook.file) {
        progress = RouteProgress::TerminalApproach;
    } else if (moved_sideways) {
        progress = RouteProgress::Transfer;
    }
    now.state = routes.empty() && !now.features.rook_in_enemy_camp && now.features.underground
                    ? RailwayState::BlockedLine
                    : classify_railway_state(now.features, progress, false);
    previous_ = now;
    return now;
}

} // namespace kadoka::shogi::subway
