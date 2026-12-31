#include "kadoka/subway/subway_detail.hpp"

#include <sstream>

namespace kadoka::shogi::subway {

namespace {

/*
{
  "責務": { "square_json": "升を [筋,段] にする" },
  "引数": { "square": "升" },
  "戻り値": { "text": "JSON の配列" }
}
*/
std::string square_json(Square square) {
    return "[" + std::to_string(square.file) + "," + std::to_string(square.rank) + "]";
}

} // namespace

/*
{
  "責務": { "build_subway_detail": "手順を観測して詳細と集計を作る" },
  "引数": { "opening": "開始局面", "moves": "手順", "color": "見る側" },
  "戻り値": { "detail": "詳細" }
}
*/
SubwayDetail build_subway_detail(const Position& opening, const std::vector<Move>& moves, Color color) {
    SubwayDetail detail;
    RouteTracker tracker(color);
    Position position = opening;
    for (std::size_t ply = 0; ply <= moves.size(); ++ply) {
        if (ply > 0) {
            position = position.after_move(moves[ply - 1]);
        }
        const RouteSnapshot snapshot = tracker.observe(position);
        if (snapshot.subway_origin && !detail.tempo_to_underground) {
            detail.tempo_to_underground = static_cast<int>(ply);
        }
        detail.adopted = snapshot.subway_origin;
        detail.surfaced = snapshot.surfaced;
        detail.abandoned = snapshot.abandoned;
        detail.blocked_count += snapshot.blocked ? 1 : 0;
        detail.reroute_count = snapshot.reroute_count;
        if (snapshot.route) {
            ++detail.destination_heatmap[static_cast<std::size_t>(snapshot.route->destination_file - 1)];
        }
        if (snapshot.features.has_rook) {
            detail.route_map = build_track_graph(position, color);
        }
        detail.timeline.push_back(snapshot);
    }
    return detail;
}

/*
{
  "責務": { "subway_detail_json": "詳細を JSON にする（値は数値・真偽値・固定の語だけなので引用の処理は不要）" },
  "引数": { "detail": "詳細" },
  "戻り値": { "json": "1行の JSON" }
}
*/
std::string subway_detail_json(const SubwayDetail& detail) {
    std::ostringstream out;
    out << std::boolalpha << "{\"adopted\":" << detail.adopted << ",\"surfaced\":" << detail.surfaced
        << ",\"abandoned\":" << detail.abandoned << ",\"blocked_count\":" << detail.blocked_count
        << ",\"reroute_count\":" << detail.reroute_count << ",\"tempo_to_underground\":"
        << (detail.tempo_to_underground ? std::to_string(*detail.tempo_to_underground) : "null") << ",\"timeline\":[";
    for (std::size_t i = 0; i < detail.timeline.size(); ++i) {
        const RouteSnapshot& s = detail.timeline[i];
        out << (i ? "," : "") << "{\"state\":" << static_cast<int>(s.state)
            << ",\"rook\":" << (s.features.has_rook ? square_json(s.features.rook) : "null")
            << ",\"destination_file\":" << (s.route ? std::to_string(s.route->destination_file) : "null")
            << ",\"blocked\":" << s.blocked << ",\"rerouted\":" << s.rerouted
            << ",\"blocker\":" << (s.blocker ? square_json(*s.blocker) : "null") << "}";
    }
    out << "],\"route_map\":{\"nodes\":[";
    for (std::size_t i = 0; i < detail.route_map.nodes.size(); ++i) {
        out << (i ? "," : "") << square_json(detail.route_map.nodes[i].square);
    }
    out << "],\"edges\":[";
    for (std::size_t i = 0; i < detail.route_map.edges.size(); ++i) {
        out << (i ? "," : "") << "[" << detail.route_map.edges[i].from << "," << detail.route_map.edges[i].to << "]";
    }
    out << "]},\"destination_heatmap\":[";
    for (std::size_t i = 0; i < detail.destination_heatmap.size(); ++i) {
        out << (i ? "," : "") << detail.destination_heatmap[i];
    }
    out << "]}";
    return out.str();
}

} // namespace kadoka::shogi::subway
