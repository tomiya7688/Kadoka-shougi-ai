#pragma once

/* {"責務": "通常の UCT、MCTS-Solver、証明数順位を加える PN-MCTS を同じ木と審判で実行し、比較できるようにする（Issue #436）", "依存": ["kadoka/proof_number/mcts_stats.hpp", "kadoka/proof_number/proposition_view.hpp"], "契約": {"Game": "proof_checker.hpp の契約と同じ"}, "補足": ["pn/dn は終局だけから作り、playout の推定値では変えない", "順位ボーナス式は本実装の定義で、原論文の式との一致は未確認（Issue #436）"]} */

#include "kadoka/proof_number/mcts_stats.hpp"
#include "kadoka/proof_number/proposition_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::proof_number {

/* {"責務": "SelectionMode: 比較する選択規則", "値": {"Uct": "証明情報を使わない UCT", "Solver": "解決済みの枝を選ばない MCTS-Solver", "PnUct": "Solver に証明数順位のボーナスを加える"}} */
enum class SelectionMode {
    Uct,
    Solver,
    PnUct,
};

/* {"責務": "PnMctsConfig: 対局中に固定する探索設定", "フィールド": {"mode": "選択規則", "exploration": "UCT の探索係数", "pn_weight": "順位ボーナスの重み", "proof_every": "この回数ごとに1回を証明優先の降下にする（固定比率の予算配分）。0 は無し。Uct では無視する", "rollout_limit": "playout の最大手数", "loss_check_budget": "着手前に強制敗北を調べる候補ごとの展開回数。0 は調べない", "draw_value": "引分の根側視点の価値", "seed": "乱数の種"}} */
struct PnMctsConfig {
    SelectionMode mode = SelectionMode::PnUct;
    double exploration = 1.414; // 仮の値、pilot 後に固定する（#436）
    double pn_weight = 1.0;     // 仮の値、ablation 後に固定する（#436）
    std::uint32_t proof_every = 0;
    std::uint32_t rollout_limit = 64; // 仮の値（#436）
    std::uint64_t loss_check_budget = 0;
    double draw_value = 0.0; // 引分は勝ちと負けの中間とする
    std::uint64_t seed = 1;
};

/* {"責務": "StopReason: 探索を止めた理由", "値": {"Budget": "反復回数の上限", "Solved": "根が確定", "Cancelled": "呼び出し側の停止要求", "NoMoves": "根が終局で着手が無い"}} */
enum class StopReason {
    Budget,
    Solved,
    Cancelled,
    NoMoves,
};

/* {"責務": "PnMctsResult: 着手と停止理由と根の状態", "フィールド": {"move": "選んだ着手。候補が無ければ空", "stop": "停止理由", "proven_win": "checker 確認済みの強制勝利なら true", "numbers": "根の pn/dn（checker 未確認の値を含む）", "iterations": "累計の反復回数"}} */
template <typename Move> struct PnMctsResult {
    std::optional<Move> move;
    StopReason stop = StopReason::Budget;
    bool proven_win = false;
    ProofNumbers numbers;
    std::uint64_t iterations = 0;
};

/* {"責務": "PnMcts: 1局面の木探索。統計（N, W）と証明数（pn, dn）を別々に更新する", "フィールド": {"game_": "審判", "config_": "設定", "nodes_": "節点。0 が根", "rng_": "乱数", "iterations_": "累計の反復回数"}} */
template <typename Game> class PnMcts {
  public:
    using State = typename Game::State;
    using Move = typename Game::Move;

    /* {"責務": "PnMcts: 審判と根と設定を固定する", "処理": ["1: 設定を検査する", "2: 根の節点を作る"], "引数": {"game": "審判（寿命は呼び出し側が保証する）", "root": "根の局面", "config": "設定"}, "戻り値": {}, "副作用": "根の節点を作る", "エラー": {"std::invalid_argument": "係数が負か非有限、または引分の価値が範囲外"}} */
    PnMcts(const Game& game, State root, PnMctsConfig config) : game_(game), config_(config), rng_(config.seed) {
        if (!(config_.exploration >= 0.0 && std::isfinite(config_.exploration) && config_.pn_weight >= 0.0 &&
              std::isfinite(config_.pn_weight) && std::abs(config_.draw_value) <= 1.0))
            throw std::invalid_argument("PN-MCTS の設定が不正です");
        nodes_.push_back(make_node(std::move(root), std::nullopt));
    }

    /* {"責務": "run: 予算、根の確定、停止要求のいずれかまで反復し、着手を返す", "処理": ["1: 停止条件を調べて1反復ずつ進める", "2: 着手を選ぶ"], "引数": {"budget": "今回の反復回数の上限", "cancelled": "停止要求。空なら停止しない"}, "戻り値": {"result": "探索結果"}, "副作用": "木と乱数を更新する", "エラー": "審判の例外を伝える"} */
    PnMctsResult<Move> run(std::uint64_t budget, const std::function<bool()>& cancelled = {}) {
        StopReason stop = StopReason::Budget;
        for (std::uint64_t used = 0;; ++used) {
            if (nodes_[0].terminal.has_value()) {
                stop = StopReason::NoMoves;
                break;
            }
            if (uses_proof() && status_of(nodes_[0].numbers) != ProofStatus::Unknown) {
                stop = StopReason::Solved;
                break;
            }
            if (cancelled && cancelled()) {
                stop = StopReason::Cancelled;
                break;
            }
            if (used >= budget)
                break;
            iterate();
        }
        return decide(stop);
    }

  private:
    /* {"責務": "Node: 木の1節点", "フィールド": {"state": "局面", "move": "親からの着手", "terminal": "終局結果", "type": "OR/AND", "unexpanded": "未展開手", "children": "子の添字", "stats": "手番視点の統計", "numbers": "根側視点の pn/dn"}} */
    struct Node {
        State state;
        std::optional<Move> move;
        std::optional<Outcome> terminal;
        NodeType type = NodeType::Or;
        std::vector<Move> unexpanded;
        std::vector<std::size_t> children;
        VisitStats stats;
        ProofNumbers numbers;
    };

    /* {"責務": "uses_proof: 証明情報を選択に使う設定かを返す", "処理": ["1: Uct 以外なら使う"], "引数": {}, "戻り値": {"uses": "使うなら true"}, "副作用": "なし", "エラー": "なし"} */
    bool uses_proof() const {
        return config_.mode != SelectionMode::Uct;
    }

    /* {"責務": "make_node: 局面から節点を作る。終局は pn/dn を固定する", "処理": ["1: 手番と終局を調べる", "2: 非終局は合法手を未展開とする"], "引数": {"state": "局面", "move": "親からの着手"}, "戻り値": {"node": "節点"}, "副作用": "なし", "エラー": "審判の例外を伝える"} */
    Node make_node(State state, std::optional<Move> move) const {
        Node node;
        node.state = std::move(state);
        node.move = std::move(move);
        node.type = game_.root_to_move(node.state) ? NodeType::Or : NodeType::And;
        node.terminal = game_.terminal(node.state);
        if (node.terminal.has_value()) {
            node.numbers = *node.terminal == Outcome::RootWin ? ProofNumbers{0, kInfinity} : ProofNumbers{kInfinity, 0};
        } else {
            node.unexpanded = game_.legal_moves(node.state);
            node.numbers = update(node.type, {}, node.unexpanded.size());
        }
        return node;
    }

    /* {"責務": "value_of: 終局結果の根側視点の価値を返す", "処理": ["1: 勝ち 1、負け -1、引分は設定値"], "引数": {"outcome": "終局結果"}, "戻り値": {"value": "価値"}, "副作用": "なし", "エラー": "なし"} */
    double value_of(Outcome outcome) const {
        if (outcome == Outcome::Draw)
            return config_.draw_value;
        return outcome == Outcome::RootWin ? 1.0 : -1.0;
    }

    /* {"責務": "playout: 一様乱数の着手で終局まで進めた推定値を返す", "処理": ["1: 上限まで着手を選ぶ", "2: 終局ならその価値、打切りは推定値 0 とする（証明には使わない）"], "引数": {"state": "開始局面"}, "戻り値": {"value": "根側視点の推定値"}, "副作用": "乱数を進める", "エラー": "審判の例外を伝える"} */
    double playout(State state) {
        for (std::uint32_t ply = 0;; ++ply) {
            if (const auto outcome = game_.terminal(state); outcome.has_value())
                return value_of(*outcome);
            if (ply >= config_.rollout_limit)
                return 0.0;
            const auto moves = game_.legal_moves(state);
            if (moves.empty())
                throw std::logic_error("非終局の局面に合法手がありません");
            state = game_.apply(state, moves[rng_() % moves.size()]);
        }
    }

    /* {"責務": "select_uct: UCB1 に必要なら順位ボーナスを加えて子を選ぶ", "処理": ["1: 証明を使う場合は解決済みの子を除く", "2: 親の手番視点の Q と探索項を求める", "3: PnUct は OR で pn、AND で dn が小さい順の順位を加点する"], "引数": {"index": "親の添字（全合法手を展開済み）"}, "戻り値": {"child": "選んだ子の添字"}, "副作用": "なし", "エラー": {"std::logic_error": "候補が無い場合"}} */
    std::size_t select_uct(std::size_t index) const {
        const Node& parent = nodes_[index];
        std::vector<std::size_t> open;
        std::vector<std::uint32_t> keys;
        for (const std::size_t c : parent.children) {
            if (uses_proof() && status_of(nodes_[c].numbers) != ProofStatus::Unknown)
                continue;
            open.push_back(c);
            keys.push_back(parent.type == NodeType::Or ? nodes_[c].numbers.pn : nodes_[c].numbers.dn);
        }
        if (open.empty())
            throw std::logic_error("選べる子がありません");
        std::vector<std::uint32_t> ranks = keys;
        std::sort(ranks.begin(), ranks.end());
        ranks.erase(std::unique(ranks.begin(), ranks.end()), ranks.end());
        std::size_t best = open.front();
        double best_score = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < open.size(); ++i) {
            const Node& child = nodes_[open[i]];
            const double visits = static_cast<double>(child.stats.visits);
            double q = child.stats.value_sum / visits;
            if (child.type != parent.type)
                q = -q;
            double score =
                q + config_.exploration * std::sqrt(std::log(static_cast<double>(parent.stats.visits)) / visits);
            if (config_.mode == SelectionMode::PnUct && ranks.size() > 1) {
                const auto rank = std::lower_bound(ranks.begin(), ranks.end(), keys[i]) - ranks.begin();
                score += config_.pn_weight * (1.0 - static_cast<double>(rank) / static_cast<double>(ranks.size() - 1));
            }
            if (score > best_score) {
                best = open[i];
                best_score = score;
            }
        }
        return best;
    }

    /* {"責務": "select_proof: 証明優先の降下先を選ぶ。OR は pn 最小、AND は dn 最小の未解決の子", "処理": ["1: 最小の未解決の子を探す", "2: 未展開手（値 1）の方が小さければ空を返して展開させる"], "引数": {"index": "親の添字"}, "戻り値": {"child": "降りる子。展開する場合は空"}, "副作用": "なし", "エラー": "なし"} */
    std::optional<std::size_t> select_proof(std::size_t index) const {
        const Node& parent = nodes_[index];
        std::optional<std::size_t> best;
        std::uint32_t best_value = kInfinity;
        for (const std::size_t c : parent.children) {
            if (status_of(nodes_[c].numbers) != ProofStatus::Unknown)
                continue;
            const std::uint32_t value = parent.type == NodeType::Or ? nodes_[c].numbers.pn : nodes_[c].numbers.dn;
            if (!best.has_value() || value < best_value) {
                best = c;
                best_value = value;
            }
        }
        if (!parent.unexpanded.empty() && best_value > 1)
            return std::nullopt;
        return best;
    }

    /* {"責務": "iterate: 選択、展開、playout を1回行い、統計と証明数を別々に根へ反映する", "処理": ["1: 根から降りて1手を展開する（終局に達すれば展開しない）", "2: 末端の価値を求める", "3: 統計を backup する", "4: 経路の pn/dn を末端から更新する"], "引数": {}, "戻り値": {}, "副作用": "木と乱数を更新する", "エラー": "審判の例外を伝える"} */
    void iterate() {
        ++iterations_;
        const bool proof_turn = uses_proof() && config_.proof_every != 0 && iterations_ % config_.proof_every == 0;
        std::vector<std::size_t> path{0};
        while (!nodes_[path.back()].terminal.has_value()) {
            const std::size_t current = path.back();
            if (proof_turn) {
                if (const auto child = select_proof(current); child.has_value()) {
                    path.push_back(*child);
                    continue;
                }
            }
            if (!nodes_[current].unexpanded.empty()) {
                const Move move = nodes_[current].unexpanded.front();
                nodes_[current].unexpanded.erase(nodes_[current].unexpanded.begin());
                nodes_.push_back(make_node(game_.apply(nodes_[current].state, move), move));
                nodes_[current].children.push_back(nodes_.size() - 1);
                path.push_back(nodes_.size() - 1);
                break;
            }
            path.push_back(select_uct(current));
        }

        const Node& leaf = nodes_[path.back()];
        const double value = leaf.terminal.has_value() ? value_of(*leaf.terminal) : playout(leaf.state);
        for (const std::size_t i : path)
            backup(nodes_[i].stats, value_for_side(value, nodes_[i].type));
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            Node& node = nodes_[*it];
            if (node.terminal.has_value())
                continue;
            std::vector<ProofNumbers> numbers;
            numbers.reserve(node.children.size());
            for (const std::size_t c : node.children)
                numbers.push_back(nodes_[c].numbers);
            node.numbers = update(node.type, numbers, node.unexpanded.size());
        }
    }

    /* {"責務": "certificate: 証明済み節点の証跡を木から組み立てる", "処理": ["1: 終局は葉", "2: OR は証明済みの子1つ、AND は全応答を再帰する"], "引数": {"index": "証明済み（pn=0）の節点"}, "戻り値": {"certificate": "証跡。全応答が揃わなければ checker が拒否する"}, "副作用": "なし", "エラー": "なし"} */
    CertificateNode<Move> certificate(std::size_t index) const {
        const Node& node = nodes_[index];
        CertificateNode<Move> out;
        out.move = node.move;
        for (const std::size_t c : node.children) {
            if (status_of(nodes_[c].numbers) != ProofStatus::Proven)
                continue;
            out.children.push_back(certificate(c));
            if (node.type == NodeType::Or)
                break;
        }
        return out;
    }

    /* {"責務": "decide: 確認済みの勝ちを優先し、無ければ訪問回数順の安全な着手を返す", "処理": ["1: 根が証明済みなら証跡を checker で確認し、勝ちの手を返す", "2: 子を訪問回数の降順に並べ、未展開の手を後ろに続ける", "3: 設定があれば強制敗北を確認できた手を飛ばす（全て敗北なら先頭の候補）"], "引数": {"stop": "停止理由"}, "戻り値": {"result": "探索結果"}, "副作用": "なし", "エラー": "審判の例外を伝える"} */
    PnMctsResult<Move> decide(StopReason stop) const {
        const Node& root = nodes_[0];
        PnMctsResult<Move> result;
        result.stop = stop;
        result.numbers = root.numbers;
        result.iterations = iterations_;
        if (root.terminal.has_value())
            return result;
        if (uses_proof() && root.numbers.pn == 0) {
            const auto proof = certificate(0);
            if (check_certificate(game_, root.state, proof, std::nullopt).ok) {
                result.proven_win = true;
                // OR の根は証跡が選んだ手、AND の根はどの応手でも勝ちが変わらない
                if (root.type == NodeType::Or) {
                    result.move = proof.children.front().move;
                    return result;
                }
            }
        }
        std::vector<std::size_t> order = root.children;
        std::stable_sort(order.begin(), order.end(),
                         [&](std::size_t a, std::size_t b) { return nodes_[a].stats.visits > nodes_[b].stats.visits; });
        // 展開済みを訪問順に、続けて未展開の手を代替の候補にする
        std::vector<std::pair<Move, State>> candidates;
        for (const std::size_t c : order)
            candidates.emplace_back(*nodes_[c].move, nodes_[c].state);
        for (const Move& move : root.unexpanded)
            candidates.emplace_back(move, game_.apply(root.state, move));
        for (const auto& [move, state] : candidates) {
            // 敗北の回避は根側が指す時だけ意味を持つ
            if (config_.loss_check_budget != 0 && root.type == NodeType::Or &&
                prove_claim(game_, state, Claim::RootLoses, config_.loss_check_budget, std::nullopt))
                continue;
            result.move = move;
            return result;
        }
        // 全ての手が敗北なら先頭の候補を指す
        if (!candidates.empty())
            result.move = candidates.front().first;
        return result;
    }

    const Game& game_;
    PnMctsConfig config_;
    std::mt19937_64 rng_;
    std::vector<Node> nodes_;
    std::uint64_t iterations_ = 0;
};

} // namespace kadoka::proof_number
