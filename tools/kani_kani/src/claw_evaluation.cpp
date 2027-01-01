#include "kadoka/kani_kani/claw_evaluation.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::kanikani {

namespace {

// 仮の値 #341: 各項の飽和の基準（この個数以上で項は 1.0 になる）
constexpr double kTwoClawSaturation = 2.0;    // 両銀の相互の支え
constexpr double kOverloadSaturation = 2.0;   // 複数の依存先になる守備駒
constexpr double kRemovalSaturation = 2.0;    // 守備駒を含む交換列
constexpr double kContinuitySaturation = 2.0; // 突破への依存
constexpr double kSecondWaveSaturation = 3.0; // 飛・角・桂で辺に関わる駒
constexpr double kSacrificeSaturation = 2.0;  // 捨て駒への依存

// {
//   責務: [check_weight: 重みが有限で0以上か検査する],
//   引数: [value: 検査する重み] [name: 項目名（エラー文に使う）],
//   処理: [1: 有限かつ0以上か確かめる],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [NaN・無限大・負の値なら invalid_argument]
// }
void check_weight(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " weight must be finite and non-negative");
    }
}

// {
//   責務: [saturate: 個数を飽和の基準で [0,1] に丸める],
//   引数: [count: 数えた個数] [basis: 飽和の基準（正）],
//   処理: [1: count / basis を求める] [2: 1.0 を上限にする],
//   戻り値: [値 [0,1]],
//   副作用: [なし],
//   エラー: [なし]
// }
double saturate(std::size_t count, double basis) {
    return std::min(1.0, static_cast<double>(count) / basis);
}

// {
//   責務: [is_attack_piece_kind: 飛・角・桂のいずれかか判定する（第二波の資源）],
//   引数: [kind: 頂点の種類],
//   処理: [1: Rook・Bishop・Knight のいずれかか調べる],
//   戻り値: [true なら第二波の資源],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_second_wave_kind(ClawNodeKind kind) {
    return kind == ClawNodeKind::Rook || kind == ClawNodeKind::Bishop || kind == ClawNodeKind::Knight;
}

} // namespace

ClawScore evaluate_claw_graph(const ClawGraph& graph, const ClawWeights& weights) {
    check_weight(weights.two_claw, "two_claw");
    check_weight(weights.central_overload, "central_overload");
    check_weight(weights.defender_removal, "defender_removal");
    check_weight(weights.attack_continuity, "attack_continuity");
    check_weight(weights.second_wave, "second_wave");
    check_weight(weights.sacrifice_penalty, "sacrifice_penalty");
    validate_claw_graph(graph);

    const std::size_t node_count = graph.nodes.size();
    std::vector<std::size_t> in_degree(node_count, 0);
    std::vector<bool> incident(node_count, false);
    std::size_t mutual_silver_support = 0;
    std::size_t exchange_with_defender = 0;
    std::size_t breakthrough_edges = 0;
    std::size_t sacrifice_edges = 0;

    for (const ClawEdge& edge : graph.edges) {
        in_degree[edge.to] += 1;
        incident[edge.from] = true;
        incident[edge.to] = true;
        const bool from_silver = graph.nodes[edge.from].kind == ClawNodeKind::AttackingSilver;
        const bool to_silver = graph.nodes[edge.to].kind == ClawNodeKind::AttackingSilver;
        const bool touches_defender = graph.nodes[edge.from].kind == ClawNodeKind::Defender ||
                                      graph.nodes[edge.to].kind == ClawNodeKind::Defender;
        switch (edge.kind) {
        case ClawEdgeKind::Support:
            if (from_silver && to_silver) {
                mutual_silver_support += 1;
            }
            break;
        case ClawEdgeKind::ExchangeSequence:
            if (touches_defender) {
                exchange_with_defender += 1;
            }
            break;
        case ClawEdgeKind::BreakthroughDependency:
            breakthrough_edges += 1;
            break;
        case ClawEdgeKind::SacrificeDependency:
            sacrifice_edges += 1;
            break;
        case ClawEdgeKind::DiscoveredLine:
            break;
        }
    }

    std::size_t overloaded_defenders = 0;
    std::size_t second_wave_pieces = 0;
    for (std::size_t i = 0; i < node_count; ++i) {
        const ClawNodeKind kind = graph.nodes[i].kind;
        if (kind == ClawNodeKind::Defender && in_degree[i] >= 2) {
            overloaded_defenders += 1;
        }
        if (is_second_wave_kind(kind) && incident[i]) {
            second_wave_pieces += 1;
        }
    }

    ClawScore score;
    score.two_claw_coordination = saturate(mutual_silver_support, kTwoClawSaturation);
    score.central_overload = saturate(overloaded_defenders, kOverloadSaturation);
    score.defender_removal = saturate(exchange_with_defender, kRemovalSaturation);
    score.attack_continuity = saturate(breakthrough_edges, kContinuitySaturation);
    score.second_wave = saturate(second_wave_pieces, kSecondWaveSaturation);
    score.sacrifice_dependency = saturate(sacrifice_edges, kSacrificeSaturation);
    score.total = weights.two_claw * score.two_claw_coordination + weights.central_overload * score.central_overload +
                  weights.defender_removal * score.defender_removal +
                  weights.attack_continuity * score.attack_continuity + weights.second_wave * score.second_wave -
                  weights.sacrifice_penalty * score.sacrifice_dependency;
    return score;
}

} // namespace kadoka::kanikani
