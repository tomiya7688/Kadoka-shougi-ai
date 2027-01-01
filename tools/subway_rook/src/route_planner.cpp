#include "kadoka/subway/route_planner.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace kadoka::shogi::subway {

namespace {

// 初期値（Issue #338）。遮断の危険のうち、降下路の駒1つあたりの重み
constexpr int kPreparationBlockage = 2; // 初期値 #338
// 初期値（Issue #338）。路線の筋の「意外さ」の基準の筋（中央の5筋）
constexpr int kCentralFile = 5;

/*
{
  "責務": { "make_square": "筋と段から升を作る" },
  "引数": { "file": "筋（1〜9）", "rank": "段（1〜9）" },
  "戻り値": { "square": "升" }
}
*/
Square make_square(int file, int rank) {
    return Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

/*
{
  "責務": { "forward_step": "色の敵陣方向の段の増減を返す" },
  "引数": { "color": "手番側の色" },
  "戻り値": { "step": "先手は -1、後手は +1" }
}
*/
int forward_step(Color color) {
    return color == Color::Black ? -1 : 1;
}

/*
{
  "責務": { "enemy_pressure_near": "行き先の筋の周り3筋・敵陣寄りの3段にある相手の駒数を数える（遮断の危険の目安）" },
  "処理": ["file-1..file+1 と、最下段から敵陣方向へ3段の範囲で敵駒を数える"],
  "引数": { "position": "局面", "color": "飛車の持ち主", "file": "行き先の筋", "home_rank": "自陣最下段" },
  "戻り値": { "count": "敵駒の数" }
}
*/
int enemy_pressure_near(const Position& position, Color color, int file, int home_rank) {
    const Color enemy = opposite(color);
    int count = 0;
    for (int target = std::max(1, file - 1); target <= std::min(9, file + 1); ++target) {
        for (int k = 0; k < 3; ++k) {
            const int rank = home_rank + forward_step(color) * k;
            if (rank < 1 || rank > 9) {
                continue;
            }
            const Piece& piece = position.at(make_square(target, rank));
            if (!piece.empty() && piece.color == enemy) {
                ++count;
            }
        }
    }
    return count;
}

/*
{
  "責務": { "has_forward_exit": "行き先の升から敵陣方向へ1手で出られるかを判定する" },
  "処理": ["1段先の升が盤内で、空または敵駒なら真"],
  "引数": { "position": "局面", "color": "飛車の持ち主", "square": "行き先の升" },
  "戻り値": { "exit": "出口があれば true" }
}
*/
bool has_forward_exit(const Position& position, Color color, Square square) {
    const int rank = static_cast<int>(square.rank) + forward_step(color);
    if (rank < 1 || rank > 9) {
        return false;
    }
    const Piece& piece = position.at(make_square(square.file, rank));
    return piece.empty() || piece.color != color;
}

} // namespace

/*
{
  "責務": { "build_track_graph": "手番側の飛車について、降下路と最下段の横移動を升と辺の graph にする" },
  "処理": [
    "飛車が無ければ空の graph を返す",
    "先頭に飛車の現在地を置く",
    "最下段でない時は、同じ筋の最下段へ降下する節を作る。最下段が自駒なら作らない。降下路の駒数を preparation にする",
    "最下段の基点から左右へ空升を進み、最初の駒で止まる（敵駒は取り込みの節として入れて止まる）"
  ],
  "引数": {
    "position": "局面（変更しない）",
    "color": "飛車の持ち主"
  },
  "戻り値": { "graph": "Track Graph" }
}
*/
TrackGraph build_track_graph(const Position& position, Color color) {
    TrackGraph graph;
    const TerritoryFeatures features = extract_territory(position, color);
    if (!features.has_rook) {
        return graph;
    }
    TrackNode root;
    root.square = features.rook;
    graph.nodes.push_back(root);

    std::size_t base = 0;
    if (features.distance_to_home > 0) {
        const Square target = make_square(features.rook.file, features.home_rank);
        const Piece& occupant = position.at(target);
        if (!occupant.empty() && occupant.color == color) {
            return graph;
        }
        TrackNode entry;
        entry.square = target;
        entry.parent = 0;
        entry.cost = 1;
        entry.capture = !occupant.empty();
        const int step = features.home_rank > features.rook.rank ? 1 : -1;
        for (int rank = features.rook.rank + step; rank != features.home_rank; rank += step) {
            if (!position.at(make_square(features.rook.file, rank)).empty()) {
                ++entry.preparation;
            }
        }
        graph.nodes.push_back(entry);
        graph.edges.push_back(TrackEdge{0, 1});
        base = 1;
    }

    // 最下段の横移動。1手で動ける先を辺にする
    const TrackNode base_node = graph.nodes[base];
    for (const int direction : {-1, 1}) {
        for (int file = base_node.square.file + direction; file >= 1 && file <= 9; file += direction) {
            const Piece& piece = position.at(make_square(file, features.home_rank));
            if (!piece.empty() && piece.color == color) {
                break;
            }
            TrackNode node;
            node.square = make_square(file, features.home_rank);
            node.parent = base;
            node.cost = base_node.cost + 1;
            node.preparation = base_node.preparation;
            node.capture = !piece.empty();
            graph.nodes.push_back(node);
            graph.edges.push_back(TrackEdge{base, graph.nodes.size() - 1});
            if (!piece.empty()) {
                break;
            }
        }
    }
    return graph;
}

/*
{
  "責務": { "plan_routes": "Track Graph の最下段の各升を行き先とし、RouteScore の高い順に路線を並べる（Route Planner）" },
  "処理": [
    "build_track_graph で graph を作る",
    "最下段の各節を行き先として、経路・降下先・敵陣への出口・整理駒・手数・遮断の危険・薄さを求める",
    "route_score = weakness*薄さ + flexibility*到達升数 + surprise*|file-5| - tempo*手数 - blockage*遮断 を計算する",
    "score の高い順、同点は筋の小さい順に並べる"
  ],
  "引数": {
    "position": "局面（変更しない）",
    "color": "飛車の持ち主",
    "weights": "RouteScore の重み"
  },
  "戻り値": { "routes": "路線の列（良い順）。飛車が無い、または通れる行き先が無ければ空" }
}
*/
std::vector<RookRoute> plan_routes(const Position& position, Color color, const RouteWeights& weights) {
    const TrackGraph graph = build_track_graph(position, color);
    if (graph.nodes.empty()) {
        return {};
    }
    const int home_rank = extract_territory(position, color).home_rank;

    // 最下段で到達できる升の数（柔軟性）
    int flexibility = 0;
    for (const TrackNode& node : graph.nodes) {
        if (static_cast<int>(node.square.rank) == home_rank) {
            ++flexibility;
        }
    }

    std::vector<RookRoute> routes;
    for (std::size_t index = 0; index < graph.nodes.size(); ++index) {
        const TrackNode& node = graph.nodes[index];
        if (static_cast<int>(node.square.rank) != home_rank) {
            continue;
        }
        // 親を辿って経路を作る（現在地 -> 行き先）
        std::vector<Square> path;
        for (std::size_t cursor = index; cursor != kNoNode; cursor = graph.nodes[cursor].parent) {
            path.push_back(graph.nodes[cursor].square);
        }
        std::reverse(path.begin(), path.end());

        RookRoute route;
        route.entry = path.front();
        for (const Square square : path) {
            if (static_cast<int>(square.rank) == home_rank) {
                route.entry = square;
                break;
            }
        }
        route.underground_rank = home_rank;
        route.path = path;
        route.destination_file = node.square.file;
        route.surface_exit = has_forward_exit(position, color, node.square);
        route.preparation_moves = node.preparation;
        route.estimated_tempo = node.cost + node.preparation;
        route.blockage_risk =
            kPreparationBlockage * node.preparation + enemy_pressure_near(position, color, node.square.file, home_rank);
        route.destination_weakness = destination_weakness(position, color, node.square.file);
        route.route_score = weights.weakness * route.destination_weakness + weights.flexibility * flexibility +
                            weights.surprise * std::abs(node.square.file - kCentralFile) -
                            weights.tempo * route.estimated_tempo - weights.blockage * route.blockage_risk;
        routes.push_back(std::move(route));
    }

    std::sort(routes.begin(), routes.end(), [](const RookRoute& lhs, const RookRoute& rhs) {
        if (lhs.route_score != rhs.route_score) {
            return lhs.route_score > rhs.route_score;
        }
        return lhs.destination_file < rhs.destination_file;
    });
    return routes;
}

} // namespace kadoka::shogi::subway
