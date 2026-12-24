#include "kadoka/carbon/carbon_model.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::carbon {

namespace {

// {
//   責務: [ReferencePoint: ダイヤモンド美濃の基準の1升（升と必要な駒の種類）を保持する],
//   フィールド: [square: 先手側の視点の升] [type: 必要な駒の種類]
// }
struct ReferencePoint {
    shogi::Square square{};
    shogi::PieceType type{shogi::PieceType::None};
};

// {
//   責務: [make_square: 筋と段から升を作る],
//   引数: [file: 筋（1〜9）] [rank: 段（1〜9）],
//   戻り値: [square: 作った升],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::Square make_square(int file, int rank) {
    return shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

// {
//   責務: [reference_points: 指定側の視点でダイヤモンド美濃の基準の4升を返す],
//   処理: [1: 先手側の視点の4升（3八銀・4七銀・4九金・5八金）を置く] [2: 後手側は盤を180度回転して置く],
//   引数: [side: 評価する側],
//   戻り値: [points: 基準の4升と駒の種類],
//   副作用: [なし],
//   エラー: [なし]
// }
std::array<ReferencePoint, kDiamondReferenceCount> reference_points(shogi::Color side) {
    std::array<ReferencePoint, kDiamondReferenceCount> points{{
        {make_square(3, 8), shogi::PieceType::Silver},
        {make_square(4, 7), shogi::PieceType::Silver},
        {make_square(4, 9), shogi::PieceType::Gold},
        {make_square(5, 8), shogi::PieceType::Gold},
    }};
    if (side == shogi::Color::White) {
        for (auto& point : points) {
            point.square = make_square(10 - point.square.file, 10 - point.square.rank);
        }
    }
    return points;
}

// {
//   責務: [chebyshev_distance: 2つの升の距離（王手の距離と同じ、斜めも1）を返す],
//   引数: [lhs: 一方の升] [rhs: もう一方の升],
//   戻り値: [distance: 筋と段の差の大きい方],
//   副作用: [なし],
//   エラー: [なし]
// }
int chebyshev_distance(shogi::Square lhs, shogi::Square rhs) {
    const int df = std::abs(static_cast<int>(lhs.file) - static_cast<int>(rhs.file));
    const int dr = std::abs(static_cast<int>(lhs.rank) - static_cast<int>(rhs.rank));
    return std::max(df, dr);
}

// {
//   責務: [is_own_guard: 指定側の金または銀の駒かを判定する],
//   引数: [piece: 判定する駒] [side: 指定側],
//   戻り値: [guard: 指定側の金または銀なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_own_guard(const shogi::Piece& piece, shogi::Color side) {
    return piece.color == side && (piece.type == shogi::PieceType::Gold || piece.type == shogi::PieceType::Silver);
}

// {
//   責務: [guard_step_attacks: 金または銀1枚の利き（1手で届く升）に目標の升が含まれるかを調べる],
//   処理: [1: 先手は段の小さい方を前とし、後手は逆にする] [2: 金は前3・横2・後1、銀は前3・斜め後2の升を利きとする] [3: 目標との筋・段の差が利きに含まれるかを返す],
//   引数: [piece: 駒（金・銀以外は false）] [from: 駒の升] [target: 目標の升] [side: 駒の側],
//   戻り値: [attacks: 利きに含まれれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool guard_step_attacks(const shogi::Piece& piece, shogi::Square from, shogi::Square target, shogi::Color side) {
    const int forward = side == shogi::Color::Black ? -1 : 1;
    const int df = static_cast<int>(target.file) - static_cast<int>(from.file);
    const int dr = static_cast<int>(target.rank) - static_cast<int>(from.rank);
    const bool near_file = df >= -1 && df <= 1;
    if (piece.type == shogi::PieceType::Gold) {
        return (dr == forward && near_file) || (dr == 0 && (df == -1 || df == 1)) || (dr == -forward && df == 0);
    }
    if (piece.type == shogi::PieceType::Silver) {
        return (dr == forward && near_file) || (dr == -forward && (df == -1 || df == 1));
    }
    return false;
}

// {
//   責務: [escape_covered_by_guard: 空き升を、玉を除く守る側の金銀の利きが守っているかを調べる],
//   処理: [1: 盤上の守る側の金と銀を順に見る] [2: 玉の利きは数えない（玉の隣の升は玉自身が必ず利くため）] [3: 1枚でも利きが届けば true],
//   引数: [position: 局面（変更しない）] [side: 守る側] [target: 空き升],
//   戻り値: [covered: 守られていれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool escape_covered_by_guard(const shogi::Position& position, shogi::Color side, shogi::Square target) {
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const shogi::Square square = make_square(file, rank);
            const shogi::Piece& piece = position.at(square);
            if (is_own_guard(piece, side) && guard_step_attacks(piece, square, target, side)) {
                return true;
            }
        }
    }
    return false;
}

// {
//   責務: [reachable_from_king: 指定の頂点を取り除いた後、玉から辿れる頂点を調べる],
//   処理: [1: 玉（先頭）から幅優先で辺を辿る] [2: 取り除いた頂点は通らない],
//   引数: [graph: 守備結合グラフ] [removed: 取り除く頂点の印（頂点数と同じ長さ）],
//   戻り値: [reached: 玉から辿れる頂点の印],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<bool> reachable_from_king(const BondGraph& graph, const std::vector<bool>& removed) {
    const std::size_t n = graph.nodes.size();
    std::vector<bool> reached(n, false);
    if (!graph.king_present || n == 0) {
        return reached;
    }
    std::vector<std::size_t> queue{0};
    reached[0] = true;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const std::size_t current = queue[head];
        for (const std::size_t next : graph.adjacency[current]) {
            if (!reached[next] && !removed[next]) {
                reached[next] = true;
                queue.push_back(next);
            }
        }
    }
    return reached;
}

// {
//   責務: [survives_removal: 指定の守備駒を取り除いた後も、残る守備駒がすべて玉と繋がるかを調べる],
//   処理: [1: 取り除く印を作る] [2: 玉から辿れる頂点を求める] [3: 残る守備駒がすべて辿れるかを返す],
//   引数: [graph: 守備結合グラフ] [mask: 取り除く守備駒の印（bit i は守備駒 i+1 に対応）],
//   戻り値: [connected: 残る守備駒がすべて玉と繋がれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool survives_removal(const BondGraph& graph, std::uint32_t mask) {
    const std::size_t n = graph.nodes.size();
    std::vector<bool> removed(n, false);
    for (std::size_t i = 1; i < n; ++i) {
        removed[i] = ((mask >> (i - 1)) & 1U) != 0;
    }
    const std::vector<bool> reached = reachable_from_king(graph, removed);
    for (std::size_t i = 1; i < n; ++i) {
        if (!removed[i] && !reached[i]) {
            return false;
        }
    }
    return true;
}

// {
//   責務: [popcount_bits: 32ビットの値の立っているビットの数を返す（移植性のため自前で数える）],
//   引数: [bits: 数える値],
//   戻り値: [count: 立っているビットの数],
//   副作用: [なし],
//   エラー: [なし]
// }
int popcount_bits(std::uint32_t bits) {
    int count = 0;
    while (bits != 0) {
        bits &= bits - 1;
        ++count;
    }
    return count;
}

// {
//   責務: [count_reachable: 玉から辿れる頂点の数を数える],
//   引数: [graph: 守備結合グラフ],
//   戻り値: [count: 玉を含む連結成分の頂点数（玉が無ければ0）],
//   副作用: [なし],
//   エラー: [なし]
// }
int count_reachable(const BondGraph& graph) {
    const std::vector<bool> removed(graph.nodes.size(), false);
    const std::vector<bool> reached = reachable_from_king(graph, removed);
    return static_cast<int>(std::count(reached.begin(), reached.end(), true));
}

} // namespace

// {
//   責務: [compute_diamond_territory: 指定側の金銀と基準のダイヤモンド美濃の一致度（DiamondAffinity）を求める],
//   処理: [1: 基準の4升を指定側の視点で求める] [2: 各升に同じ種類の金銀があるかを数える] [3: 一致数から affinity と完成の有無を求める],
//   引数: [position: 局面（変更しない）] [side: 評価する側],
//   戻り値: [territory: 一致度],
//   副作用: [なし],
//   エラー: [なし]
// }
DiamondTerritory compute_diamond_territory(const shogi::Position& position, shogi::Color side) {
    DiamondTerritory territory;
    for (const auto& point : reference_points(side)) {
        const shogi::Piece& piece = position.at(point.square);
        if (piece.color == side && piece.type == point.type) {
            ++territory.matched;
        }
    }
    territory.total = kDiamondReferenceCount;
    territory.affinity = static_cast<double>(territory.matched) / static_cast<double>(territory.total);
    territory.complete = territory.matched == territory.total;
    return territory;
}

// {
//   責務: [build_bond_graph: 指定側の玉と守備駒から守備結合グラフと各指標を作る],
//   処理: [1: 玉を探し、無ければ空のグラフを返す] [2: 玉に近い金銀を守備駒として採用する（上限 kMaxDefenders）] [3: 隣接を辺にして攻撃の状態を求める] [4: 最小カット・冗長性・過負荷・崩れの危険を求める],
//   引数: [position: 局面（変更しない）] [side: 守る側],
//   戻り値: [graph: 守備結合グラフ],
//   副作用: [なし],
//   エラー: [なし]
// }
BondGraph build_bond_graph(const shogi::Position& position, shogi::Color side) {
    BondGraph graph;
    std::optional<shogi::Square> king{};
    for (int file = 1; file <= 9 && !king; ++file) {
        for (int rank = 1; rank <= 9 && !king; ++rank) {
            const shogi::Square square = make_square(file, rank);
            const shogi::Piece& piece = position.at(square);
            if (piece.color == side && piece.type == shogi::PieceType::King) {
                king = square;
            }
        }
    }
    if (!king) {
        return graph;
    }

    // 玉に近い順（同距離は筋・段の順）に守備駒を採用する。決定的な順序にするため
    struct Candidate {
        shogi::Square square;
        int distance;
    };
    std::vector<Candidate> candidates;
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const shogi::Square square = make_square(file, rank);
            const int distance = chebyshev_distance(square, *king);
            if (distance >= 1 && distance <= 2 && is_own_guard(position.at(square), side)) {
                candidates.push_back({square, distance});
            }
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const Candidate& lhs, const Candidate& rhs) { return lhs.distance < rhs.distance; });
    if (candidates.size() > kMaxDefenders) {
        candidates.resize(kMaxDefenders);
    }

    const shogi::Color attacker = shogi::opposite(side);
    graph.king_present = true;
    graph.king_attacked = shogi::is_square_attacked(position, *king, attacker);
    graph.nodes.push_back({*king, true, graph.king_attacked, 0, false});
    for (const auto& candidate : candidates) {
        const bool attacked = shogi::is_square_attacked(position, candidate.square, attacker);
        // 取り返しの近似: 味方の利きがこの升に届くか（固定の結合を取り返す辺の仮の定義 #339）
        const bool recapture = shogi::is_square_attacked(position, candidate.square, side);
        graph.nodes.push_back({candidate.square, false, attacked, 0, recapture});
    }

    // 隣接（Chebyshev 距離1）を支持の辺とする
    const std::size_t n = graph.nodes.size();
    graph.adjacency.assign(n, {});
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            if (chebyshev_distance(graph.nodes[i].square, graph.nodes[j].square) == 1) {
                graph.adjacency[i].push_back(j);
                graph.adjacency[j].push_back(i);
                ++graph.edge_count;
            }
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        graph.nodes[i].degree = static_cast<int>(graph.adjacency[i].size());
    }
    const std::size_t pairs = n * (n - 1) / 2;
    graph.bond_density = pairs == 0 ? 0.0 : static_cast<double>(graph.edge_count) / static_cast<double>(pairs);

    const std::size_t defenders = n - 1;
    int risky = 0;
    for (std::size_t i = 1; i < n; ++i) {
        const BondNode& node = graph.nodes[i];
        if (node.attacked) {
            ++graph.attacked_defenders;
            if (!node.recapture_support) {
                ++graph.unrecaptured_attacked_defenders;
            }
        }
        if (node.degree == 0) {
            ++graph.unsupported_defenders;
        }
        if (node.attacked && node.degree <= 1) {
            ++graph.local_overload;
        }
        if (node.degree == 0 || (node.attacked && node.degree <= 1)) {
            ++risky;
        }
    }
    graph.fracture_risk = defenders == 0 ? 0.0 : static_cast<double>(risky) / static_cast<double>(defenders);

    // 最小カット: 守備駒を取り除いて、残る守備駒が玉と繋がらなくなる最小の枚数。
    // 守備駒の数は kMaxDefenders 以下なので、全部分集合を調べても小さい
    if (defenders == 0) {
        graph.min_cut = 0;
    } else {
        int best = static_cast<int>(defenders);
        const std::uint32_t total = 1U << defenders;
        for (std::uint32_t mask = 0; mask < total; ++mask) {
            const int size = popcount_bits(mask);
            if (size >= best) {
                continue;
            }
            if (!survives_removal(graph, mask)) {
                best = size;
            }
        }
        graph.min_cut = best;
    }

    // 冗長性: 守備駒を1枚取り除いても、残りが玉と繋がり続ける割合
    if (defenders == 0) {
        graph.critical_redundancy = 1.0;
    } else {
        int redundant = 0;
        for (std::size_t i = 0; i < defenders; ++i) {
            if (survives_removal(graph, 1U << i)) {
                ++redundant;
            }
        }
        graph.critical_redundancy = static_cast<double>(redundant) / static_cast<double>(defenders);
    }

    // 脱出路の保護: 玉の隣の空き升のうち、守る側の利きが届くものを数える（盤外は除く）
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            const int file = static_cast<int>(king->file) + df;
            const int rank = static_cast<int>(king->rank) + dr;
            if ((df == 0 && dr == 0) || file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const shogi::Square square = make_square(file, rank);
            if (!position.at(square).empty()) {
                continue;
            }
            ++graph.escape_squares;
            if (escape_covered_by_guard(position, side, square)) {
                ++graph.protected_escape_squares;
            }
        }
    }
    return graph;
}

// {
//   責務: [classify_carbon_state: 一致度・結合グラフ・補助フラグから Carbon State を決める],
//   処理: [1: 玉が無ければ Outside] [2: 破壊・放出・再構築・由来のフラグを順に見る] [3: 完成の有無と攻撃・崩れの危険で Diamond・Compressed・Defect を決める] [4: 一致数で MinoSeed・Bonding・FreeCarbon を決める],
//   引数: [territory: 一致度] [graph: 守備結合グラフ] [flags: 補助フラグ],
//   戻り値: [state: 炭素の状態],
//   副作用: [なし],
//   エラー: [なし]
// }
CarbonState classify_carbon_state(const DiamondTerritory& territory, const BondGraph& graph, const CarbonFlags& flags) {
    if (!graph.king_present) {
        return CarbonState::Outside;
    }
    if (flags.fractured) {
        return CarbonState::Fracture;
    }
    if (flags.releasing) {
        return CarbonState::Sublimation;
    }
    if (flags.rebuilding) {
        return CarbonState::Recrystallizing;
    }
    if (flags.descendant) {
        return CarbonState::Descendant;
    }
    const bool risk = graph.fracture_risk > 0.0;
    if (territory.complete) {
        if (risk) {
            return CarbonState::Defect;
        }
        const bool pressured = graph.king_attacked || graph.attacked_defenders > 0;
        return pressured ? CarbonState::Compressed : CarbonState::Diamond;
    }
    if (risk) {
        return CarbonState::Defect;
    }
    if (territory.matched >= 2) {
        return CarbonState::Bonding;
    }
    if (territory.matched == 1) {
        return CarbonState::MinoSeed;
    }
    return CarbonState::FreeCarbon;
}

// {
//   責務: [allocation_value: 金銀を囲いへ入れる価値（AllocationValue）を求める],
//   処理: [1: 利得の各項を足す] [2: 減点の各項を引く],
//   引数: [terms: 価値の各項],
//   戻り値: [value: AllocationValue（cp）],
//   副作用: [なし],
//   エラー: [なし]
// }
double allocation_value(const AllocationTerms& terms) {
    const double gains = terms.king_safety_gain + terms.long_horizon_survival_gain + terms.opponent_attack_suppression +
                         terms.familiarity;
    const double losses =
        terms.attack_resource_loss + terms.completion_tempo + terms.initiative_loss + terms.flexibility_loss;
    return gains - losses;
}

// {
//   責務: [estimate_allocation_terms: 結合の前後の局面から価値の各項を推定する],
//   処理: [1: 一致数の増分を玉の安全性・攻撃資源の損失に割り当てる] [2: 連結の冗長性を長期の生存に割り当てる] [3: 完成までの手数と既に使った手数を減点にする],
//   引数: [before: 結合前の一致度] [after: 結合後の一致度] [after_graph: 結合後の守備結合グラフ] [tempo_used: 既に使った結合手数],
//   戻り値: [terms: 価値の各項],
//   副作用: [なし],
//   エラー: [なし]
// }
AllocationTerms estimate_allocation_terms(const DiamondTerritory& before, const DiamondTerritory& after,
                                          const BondGraph& after_graph, int tempo_used) {
    const int gained = std::max(0, after.matched - before.matched);
    AllocationTerms terms;
    terms.king_safety_gain = 40.0 * gained;                                             // 初期値 #339
    terms.long_horizon_survival_gain = 60.0 * after_graph.critical_redundancy * gained; // 初期値 #339
    terms.opponent_attack_suppression = 15.0 * gained;                                  // 初期値 #339
    terms.familiarity = 10.0 * after.matched;                                           // 初期値 #339
    terms.attack_resource_loss = 60.0 * gained;                                         // 初期値 #339
    terms.completion_tempo = 5.0 * (after.total - after.matched);                       // 初期値 #339
    terms.initiative_loss = 10.0 * std::max(0, tempo_used);                             // 初期値 #339
    terms.flexibility_loss = 10.0 * after.matched;                                      // 初期値 #339
    return terms;
}

// {
//   責務: [should_allocate_bond: 価値と攻撃資源から、金銀を囲いへ入れてよいかを決める],
//   処理: [1: 価値が正であることを確かめる] [2: 攻撃資源が kMinAttackResources 以上あることを確かめる],
//   引数: [value: AllocationValue] [attack_resources_left: 未固定の攻撃資源の数],
//   戻り値: [allowed: 両方満たせば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool should_allocate_bond(double value, int attack_resources_left) {
    return value > 0.0 && attack_resources_left >= kMinAttackResources;
}

// {
//   責務: [fortify_allowed: 囲いを増やす手を許してよいかを決める（無限補強の禁止）],
//   処理: [1: 玉が無ければ偽] [2: 結合の手数が kCompletionTempoCap に達していれば偽] [3: 完成済みで崩れの危険が無ければ偽] [4: それ以外は真],
//   引数: [territory: 一致度] [graph: 守備結合グラフ] [bond_moves_used: 既に使った結合手数],
//   戻り値: [allowed: 補強してよければ true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool fortify_allowed(const DiamondTerritory& territory, const BondGraph& graph, int bond_moves_used) {
    if (!graph.king_present) {
        return false;
    }
    if (bond_moves_used >= kCompletionTempoCap) {
        return false;
    }
    if (territory.complete && graph.fracture_risk <= 0.0) {
        return false;
    }
    return true;
}

// {
//   責務: [predict_fracture: 次に崩れる地点と崩壊までの手数、脱出路を予測する],
//   処理: [1: 崩れ点の得点（未支持2点・攻撃1点・支持1以下1点）が最大の守備駒を選ぶ] [2: 崩れの危険があれば min_cut（1以上）を手数にする] [3: 玉の隣の攻撃されていない空き升を探す],
//   引数: [position: 局面（変更しない）] [side: 守る側] [graph: 守備結合グラフ],
//   戻り値: [prediction: 崩壊の予測],
//   副作用: [なし],
//   エラー: [なし]
// }
FracturePrediction predict_fracture(const shogi::Position& position, shogi::Color side, const BondGraph& graph) {
    FracturePrediction prediction;
    if (!graph.king_present) {
        return prediction;
    }
    prediction.attacker_resources_needed = graph.min_cut;

    int best_score = 0;
    for (std::size_t i = 1; i < graph.nodes.size(); ++i) {
        const BondNode& node = graph.nodes[i];
        const int score = (node.degree == 0 ? 2 : 0) + (node.attacked ? 1 : 0) + (node.degree <= 1 ? 1 : 0);
        if (score > best_score) {
            best_score = score;
            prediction.next_break_node = i;
        }
    }

    if (graph.fracture_risk > 0.0) {
        prediction.moves_to_fracture = std::max(1, graph.min_cut);
    }

    const shogi::Square king = graph.nodes.front().square;
    const shogi::Color attacker = shogi::opposite(side);
    for (int df = -1; df <= 1 && !prediction.escape_available; ++df) {
        for (int dr = -1; dr <= 1 && !prediction.escape_available; ++dr) {
            const int file = static_cast<int>(king.file) + df;
            const int rank = static_cast<int>(king.rank) + dr;
            if ((df == 0 && dr == 0) || file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const shogi::Square square = make_square(file, rank);
            if (position.at(square).empty() && !shogi::is_square_attacked(position, square, attacker)) {
                prediction.escape_available = true;
            }
        }
    }
    prediction.counterattack_window = prediction.escape_available ? 2 : 0; // 初期値 #339
    return prediction;
}

// {
//   責務: [recrystallization_options: 崩れた後に玉の連結成分から組み直す候補を列挙する],
//   処理: [1: 玉と繋がる頂点数（残った連結成分）を求める] [2: 4候補それぞれの組み直し数と生存価値を求める],
//   引数: [graph: 守備結合グラフ],
//   戻り値: [options: 候補の列（smaller_cluster・alternate_mino・emergency_shelter・upper_structure の順）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<RebuildOption> recrystallization_options(const BondGraph& graph) {
    const int kept = count_reachable(graph);
    const std::array<std::pair<const char*, int>, 4> targets{{
        {"smaller_cluster", kRecrystallizeSmallCluster},
        {"alternate_mino", kRecrystallizeAlternateMino},
        {"emergency_shelter", kRecrystallizeEmergencyShelter},
        {"upper_structure", kRecrystallizeUpperStructure},
    }};
    std::vector<RebuildOption> options;
    for (const auto& [name, target] : targets) {
        RebuildOption option;
        option.name = name;
        option.target_size = target;
        option.rebuild_cost = std::max(0, target - kept);
        option.survival_value = std::min(kept, target);
        options.push_back(option);
    }
    return options;
}

// {
//   責務: [choose_pressure_response: 攻撃圧に応じた受け方を選ぶ（硬さだけで受け続けない）],
//   処理: [1: 攻撃が無ければ結合を続けるか放出する] [2: 玉が攻撃されていれば崩れの危険で退避か攻め駒交換] [3: 崩れの危険があれば弱点を補強] [4: 資源不足なら放出、完成不能なら諦める],
//   引数: [inputs: 攻撃圧と資源の状態],
//   戻り値: [response: 受け方],
//   副作用: [なし],
//   エラー: [なし]
// }
PressureResponse choose_pressure_response(const PressureInputs& inputs) {
    if (!inputs.king_attacked && inputs.attacked_defenders == 0) {
        return inputs.bond_allowed ? PressureResponse::ContinueBonding : PressureResponse::ReleaseDefender;
    }
    if (inputs.king_attacked) {
        return inputs.fracture_risk > 0.0 ? PressureResponse::EvacuateKing : PressureResponse::ExchangeAttacker;
    }
    if (inputs.fracture_risk > 0.0) {
        return PressureResponse::ReinforceDefect;
    }
    if (inputs.attack_resources_left < kMinAttackResources) {
        return PressureResponse::ReleaseDefender;
    }
    if (!inputs.completion_possible) {
        return PressureResponse::AbandonDiamond;
    }
    return PressureResponse::ExchangeAttacker;
}

// {
//   責務: [should_release_defender: 安全になり守備駒を攻撃へ放出してよいかを決める],
//   処理: [1: 玉が存在すること] [2: 玉が攻撃されていないこと] [3: 攻撃された守備駒が無いこと] [4: 崩れの危険が無いこと] を全て満たすかを見る,
//   引数: [graph: 守備結合グラフ],
//   戻り値: [release: 放出してよければ true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool should_release_defender(const BondGraph& graph) {
    return graph.king_present && !graph.king_attacked && graph.attacked_defenders == 0 && graph.fracture_risk <= 0.0;
}

namespace {

// {
//   責務: [position_for_side: 指定側が手番の局面を作る（合法手の生成を指定側について行うため）],
//   処理: [1: 手番が指定側なら複製を返す] [2: 違えばSFENの手番の欄を指定側へ書き換えて読み直す],
//   引数: [position: 局面（変更しない）] [side: 手番にしたい側],
//   戻り値: [turned: 手番が指定側の局面],
//   副作用: [なし],
//   エラー: [なし（to_sfen の出力は from_sfen で読み直せる）]
// }
shogi::Position position_for_side(const shogi::Position& position, shogi::Color side) {
    if (position.side_to_move() == side) {
        return position;
    }
    // SFEN は「盤面 手番 持ち駒 手数」の欄からなる。手番の欄（2番目）だけを書き換える
    const std::string sfen = position.to_sfen();
    const std::size_t board_end = sfen.find(' ');
    const std::size_t turn_end = sfen.find(' ', board_end + 1);
    const std::string turn = side == shogi::Color::Black ? "b" : "w";
    std::string rewritten = sfen.substr(0, board_end + 1) + turn;
    if (turn_end != std::string::npos) {
        rewritten += sfen.substr(turn_end);
    }
    return shogi::Position::from_sfen(rewritten);
}

// {
//   責務: [is_adjacent_square: 2つの升が隣接（周囲8方向）しているかを調べる],
//   引数: [a: 升] [b: 升],
//   戻り値: [adjacent: 隣接していれば true（同じ升は含めない）],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_adjacent_square(shogi::Square a, shogi::Square b) {
    const int df = std::abs(static_cast<int>(a.file) - static_cast<int>(b.file));
    const int dr = std::abs(static_cast<int>(a.rank) - static_cast<int>(b.rank));
    return df <= 1 && dr <= 1 && (df != 0 || dr != 0);
}

} // namespace

int counterattack_candidates(const shogi::Position& position, shogi::Color side, const BondGraph& graph) {
    if (!graph.king_present || graph.nodes.size() < 2) {
        return 0;
    }

    // 相手玉の升を探す（無ければ攻める先が無いので0）
    const shogi::Color attacker = shogi::opposite(side);
    std::optional<shogi::Square> enemy_king{};
    for (int file = 1; file <= 9 && !enemy_king; ++file) {
        for (int rank = 1; rank <= 9 && !enemy_king; ++rank) {
            const shogi::Square square = make_square(file, rank);
            const shogi::Piece& piece = position.at(square);
            if (piece.color == attacker && piece.type == shogi::PieceType::King) {
                enemy_king = square;
            }
        }
    }
    if (!enemy_king) {
        return 0;
    }

    // 攻撃されていない守備駒の升だけを候補にする（攻撃中の駒は放出の対象外）
    std::vector<shogi::Square> free_defenders;
    for (std::size_t i = 1; i < graph.nodes.size(); ++i) {
        if (!graph.nodes[i].attacked) {
            free_defenders.push_back(graph.nodes[i].square);
        }
    }

    // 指定側が手番の局面で合法手を生成し、相手玉の隣接升へ動ける守備駒を重複なしで数える
    const shogi::Position turned = position_for_side(position, side);
    std::vector<shogi::Square> movers;
    for (const shogi::Move& move : shogi::generate_legal_moves(turned)) {
        if (!move.from.has_value() || !is_adjacent_square(move.to, *enemy_king)) {
            continue;
        }
        const shogi::Square from = *move.from;
        const bool is_free = std::any_of(free_defenders.begin(), free_defenders.end(), [&from](shogi::Square s) {
            return s.file == from.file && s.rank == from.rank;
        });
        const bool seen = std::any_of(movers.begin(), movers.end(),
                                      [&from](shogi::Square s) { return s.file == from.file && s.rank == from.rank; });
        if (is_free && !seen) {
            movers.push_back(from);
        }
    }
    return static_cast<int>(movers.size());
}

// {
//   責務: [state_name: Carbon State の表示名を返す],
//   引数: [state: 炭素の状態],
//   戻り値: [name: 英字の名前（ログ用）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string state_name(CarbonState state) {
    switch (state) {
    case CarbonState::FreeCarbon:
        return "free_carbon";
    case CarbonState::MinoSeed:
        return "mino_seed";
    case CarbonState::Bonding:
        return "bonding";
    case CarbonState::Diamond:
        return "diamond";
    case CarbonState::Compressed:
        return "compressed";
    case CarbonState::Defect:
        return "defect";
    case CarbonState::Fracture:
        return "fracture";
    case CarbonState::Recrystallizing:
        return "recrystallizing";
    case CarbonState::Sublimation:
        return "sublimation";
    case CarbonState::Descendant:
        return "descendant";
    case CarbonState::Outside:
        return "outside";
    }
    return "unknown";
}

} // namespace kadoka::carbon
