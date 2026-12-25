#include "kadoka/seismic/seismic_board_rules.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace kadoka::seismic {

namespace {

// 盤面の升の数（9x9）
constexpr std::size_t kSquareCount = 81;
// 玉の周辺の升の数（8近傍）
constexpr int kKingNeighbourCount = 8;
// 利きが両側にある升の安定度（#390 の仮の値。仕様が未確定）
constexpr double kContestedStability = 0.5; // #390
// 相手の利きだけがある升の安定度（#390 の仮の値。守りが無い攻めを最も弱いとする）
constexpr double kUndefendedStability = 0.0; // #390
// 同じ側の隣接の伝わりやすさ（#390 の仮の値。仕様が未確定）
constexpr double kAdjacencyCoupling = 0.5; // #390

/* {
  "責務": "[stability_of_cell: 駒のある升の安定度を、守りと攻めの有無から決める]",
  "処理": "[1: 守りと攻めの両方があれば 0.5 を返す] [2: 攻めだけなら 0 を返す] [3: それ以外は 1 を返す]",
  "引数": "[cell: 駒のある升の入力]",
  "戻り値": "[stability: 安定度（[0,1]）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double stability_of_cell(const BoardCell& cell) {
    if (cell.attacked && cell.defended)
        return kContestedStability;
    if (cell.attacked)
        return kUndefendedStability;
    return 1.0;
}

/* {
  "責務": "[is_adjacent: 2つの升の番号が8近傍で隣り合うかを返す]",
  "処理": "[1: 筋と段の差を求める] [2: 差がともに1以下で、升が同じでなければ真を返す]",
  "引数": "[a: 升の番号（0以上80以下）] [b: 升の番号（0以上80以下）]",
  "戻り値": "[adjacent: 隣り合えば真]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_adjacent(std::size_t a, std::size_t b) {
    const int file_diff = static_cast<int>(a % 9) - static_cast<int>(b % 9);
    const int rank_diff = static_cast<int>(a / 9) - static_cast<int>(b / 9);
    const bool near_file = file_diff >= -1 && file_diff <= 1;
    const bool near_rank = rank_diff >= -1 && rank_diff <= 1;
    return a != b && near_file && near_rank;
}

} // namespace

StructuralGraph build_structural_graph(std::span<const BoardCell> cells) {
    if (cells.size() != kSquareCount) {
        throw std::invalid_argument("盤面の升の数は81である必要があります");
    }
    for (const BoardCell& cell : cells) {
        if (cell.occupied && (cell.side != 0 && cell.side != 1)) {
            throw std::invalid_argument("駒の側は0（先手）か1（後手）である必要があります");
        }
    }

    StructuralGraph graph;
    for (std::size_t square = 0; square < kSquareCount; ++square) {
        const BoardCell& cell = cells[square];
        if (!cell.occupied)
            continue;
        StructuralNode node;
        node.id = static_cast<std::uint32_t>(square);
        node.type = StructuralFeatureType::MaterialSupport;
        node.square = static_cast<int>(square);
        node.stability = stability_of_cell(cell);
        graph.nodes.push_back(node);
    }

    // 同じ側の駒が8近傍で隣り合うとき、両向きに辺を作る（升の昇順）
    for (std::size_t from = 0; from < kSquareCount; ++from) {
        if (!cells[from].occupied)
            continue;
        for (std::size_t to = 0; to < kSquareCount; ++to) {
            if (!cells[to].occupied || !is_adjacent(from, to))
                continue;
            if (cells[from].side != cells[to].side)
                continue;
            StructuralEdge edge;
            edge.support = static_cast<std::uint32_t>(from);
            edge.dependent = static_cast<std::uint32_t>(to);
            edge.coupling = kAdjacencyCoupling;
            graph.edges.push_back(edge);
        }
    }
    return graph;
}

double key_square_occupation_sensitivity(int occupied_neighbours) {
    if (occupied_neighbours < 0 || occupied_neighbours > kKingNeighbourCount) {
        throw std::invalid_argument("玉の周辺の駒の数は0以上8以下である必要があります");
    }
    return static_cast<double>(occupied_neighbours) / static_cast<double>(kKingNeighbourCount);
}

double mobility_reduction_sensitivity(int free_moves, int legal_moves) {
    if (free_moves < 0 || free_moves > kKingNeighbourCount) {
        throw std::invalid_argument("玉が行ける升の数は0以上8以下である必要があります");
    }
    if (legal_moves < 0 || legal_moves > free_moves) {
        throw std::invalid_argument("玉の合法手数は0以上、玉が行ける升の数以下である必要があります");
    }
    return static_cast<double>(free_moves - legal_moves) / static_cast<double>(kKingNeighbourCount);
}

} // namespace kadoka::seismic
