#pragma once

/* {
  "責務": {"search_algorithms": "4つの探索ファミリ（αβ・MCTS・Expectimax・Beam）の反復関数を、ゲーム非依存の型から作る（#210）"},
  "依存": ["kadoka/search_family/family_strategy.hpp"],
  "補足": [
    "ゲームは SearchGame を満たす型で渡す。evaluate と terminal_value は手番側の視点で返す",
    "反復関数は iteration が 0 の時に内部状態を作り直すため、同じ Strategy を続けて呼べる。複数スレッドでの同時呼び出しは不可",
    "ノード数は、手か偶然の結果で作った局面を1つ調べるごとに1と数える"
  ]
}
*/

#include "kadoka/search_family/family_strategy.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::search_family {

/* {
  "責務": {"SearchGame": "探索の反復関数が必要とするゲームの操作を表す概念"},
  "要件": [
    "State と Move の型を持つ",
    "static constexpr bool alternates: 手を指すと評価の視点が相手に移る（2人零和）なら true、1人ゲームなら false",
    "legal_moves(state): 合法手の列。空なら終局",
    "apply(state, move): 手を適用した局面",
    "evaluate(state): 手番側から見た静的評価（有限値）",
    "terminal_value(state): 合法手が無い局面の手番側から見た評価（有限値）"
  ],
  "補足": ["偶然の分岐を持つゲームは chance_outcomes(state) を追加する（ChanceGame）"]
}
*/
template <class G>
concept SearchGame = requires(const G& game, const typename G::State& state, const typename G::Move& move) {
    { G::alternates } -> std::convertible_to<bool>;
    { game.legal_moves(state) } -> std::convertible_to<std::vector<typename G::Move>>;
    { game.apply(state, move) } -> std::convertible_to<typename G::State>;
    { game.evaluate(state) } -> std::convertible_to<double>;
    { game.terminal_value(state) } -> std::convertible_to<double>;
};

/* {
  "責務": {"ChanceGame": "偶然の分岐（chance node）を持つゲームを表す概念"},
  "要件": [
    "chance_outcomes(state): 偶然の局面なら（確率, 結果の局面）の列、手番の局面なら空の列",
    "確率は正で、合計は1",
    "偶然の結果は手番を動かさない（結果の局面の評価は、偶然の局面と同じ視点）"
  ]
}
*/
template <class G>
concept ChanceGame = SearchGame<G> && requires(const G& game, const typename G::State& state) {
    { game.chance_outcomes(state) } -> std::convertible_to<std::vector<std::pair<double, typename G::State>>>;
};

/* {
  "責務": {"SearchOptions": "反復関数の調整値を保持する"},
  "フィールド": {
    "beam_width": "Beam で各深さに残す局面の数。1以上",
    "exploration": "MCTS の UCB1 の探索係数。0以上",
    "value_scale": "MCTS で評価値を tanh(評価/value_scale) に縮める尺度。正の値"
  },
  "補足": ["既定値はすべて #210 の仮の値。設計書 SEARCH_FAMILY_V1 の baseline を参照"]
}
*/
struct SearchOptions {
    std::size_t beam_width = 16; // #210 仮
    double exploration = 1.4;    // #210 仮
    double value_scale = 600.0;  // #210 仮
};

/* {
  "責務": {"StabilityConfidence": "αβ・Expectimax・Beam の信頼度を、最善手が続いた反復の数から求める"},
  "処理": ["1: 最善手が前回と同じなら連続数を1増やし、違えば1に戻す", "2: 信頼度を 1 - 1/連続数 にする"],
  "フィールド": {"last_": "前回の最善手", "streak_": "同じ最善手が続いた反復の数"},
  "補足": ["1回目は0、2回目で0.5、3回目で約0.67。追加の探索を使わず、評価の尺度にも依らない（#210）"]
}
*/
template <class Move> class StabilityConfidence {
  public:
    /* {
      "責務": {"update": "今回の最善手を記録して信頼度を返す"},
      "処理": ["1: 前回と比べて連続数を更新する", "2: 1 - 1/連続数 を返す"],
      "引数": {"best": "今回の最善手"},
      "戻り値": {"confidence": "0以上1未満"},
      "副作用": "内部の連続数を更新する",
      "エラー": {}
    }
    */
    double update(const Move& best) {
        streak_ = last_.has_value() && *last_ == best ? streak_ + 1 : 1;
        last_ = best;
        return 1.0 - 1.0 / static_cast<double>(streak_);
    }

  private:
    std::optional<Move> last_;
    std::uint64_t streak_ = 0;
};

namespace detail {

/* {
  "責務": {"Budget": "1反復で使えるノード数と期限を管理する"},
  "処理": ["1: take のたびに使用数を増やす", "2: ノード数か期限に達したら false を返し、以後も打ち切り扱いにする"],
  "フィールド": {
    "limit": "この反復で使えるノード数",
    "deadline": "期限。nullopt なら時間では打ち切らない",
    "used": "使ったノード数",
    "aborted": "打ち切ったか"
  },
  "補足": ["最初の1ノードは期限を過ぎていても使える（反復は1ノード以上を使う契約のため）"]
}
*/
struct Budget {
    std::uint64_t limit = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline;
    std::uint64_t used = 0;
    bool aborted = false;

    /* {
      "責務": {"take": "1ノード分の予算を取る"},
      "処理": ["1: ノード数と期限を確かめる", "2: 余裕があれば使用数を増やす"],
      "引数": {},
      "戻り値": {"taken": "取れたら true"},
      "副作用": "used と aborted を更新する。期限がある時は時計を読む",
      "エラー": {}
    }
    */
    bool take() {
        if (aborted || used >= limit ||
            (used > 0 && deadline.has_value() && std::chrono::steady_clock::now() >= *deadline)) {
            aborted = true;
            return false;
        }
        ++used;
        return true;
    }
};

/* {
  "責務": {"deadline_from": "要求の time_limit から、いま起点の期限を作る"},
  "処理": ["1: time_limit があれば現在時刻に足す"],
  "引数": {"limits": "要求の制限"},
  "戻り値": {"deadline": "期限。time_limit が無ければ nullopt"},
  "副作用": "時計を読む",
  "エラー": {}
}
*/
inline std::optional<std::chrono::steady_clock::time_point> deadline_from(const ai_technique::DecisionLimits& limits) {
    if (!limits.time_limit.has_value())
        return std::nullopt;
    return std::chrono::steady_clock::now() + *limits.time_limit;
}

/* {
  "責務": {"chance_of": "偶然の局面なら結果の列を、そうでなければ空の列を返す"},
  "処理": ["1: ChanceGame なら chance_outcomes を呼ぶ", "2: 確率が正で合計が1か確かめる"],
  "引数": {"game": "ゲーム", "state": "局面"},
  "戻り値": {"outcomes": "（確率, 局面）の列"},
  "副作用": "なし",
  "エラー": {"logic_error": "確率が正でない、または合計が1でない"}
}
*/
template <SearchGame G>
std::vector<std::pair<double, typename G::State>> chance_of(const G& game, const typename G::State& state) {
    std::vector<std::pair<double, typename G::State>> outcomes;
    if constexpr (ChanceGame<G>) {
        outcomes = game.chance_outcomes(state);
        double total = 0.0;
        for (const auto& outcome : outcomes) {
            if (!(outcome.first > 0.0))
                throw std::logic_error("chance probability must be positive");
            total += outcome.first;
        }
        if (!outcomes.empty() && std::abs(total - 1.0) > 1e-9)
            throw std::logic_error("chance probabilities must sum to 1");
    }
    return outcomes;
}

/* {
  "責務": {"negamax": "深さ固定の NegaMax。Prune が true なら α-β の枝刈りをし、偶然の局面は期待値にする"},
  "処理": [
    "1: 偶然の局面なら各結果の評価を確率で重み付けする（深さは減らさない）",
    "2: 深さ0なら静的評価を返す",
    "3: 合法手が無ければ終局の評価を返す",
    "4: 子を再帰で調べ、視点が移るゲームは符号を反転して最大を取る"
  ],
  "引数": {"game": "ゲーム", "state": "局面", "depth": "残りの深さ", "alpha": "下限", "beta": "上限", "budget": "予算"},
  "戻り値": {"value": "手番側から見た評価。budget.aborted なら使ってはいけない"},
  "副作用": "budget を更新する",
  "エラー": {"logic_error": "偶然の確率が不正"}
}
*/
template <bool Prune, SearchGame G>
double negamax(const G& game, const typename G::State& state, const unsigned depth, double alpha, const double beta,
               Budget& budget) {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    const auto outcomes = chance_of(game, state);
    if (!outcomes.empty()) {
        double expected = 0.0;
        for (const auto& outcome : outcomes) {
            if (!budget.take())
                return 0.0;
            expected += outcome.first * negamax<Prune>(game, outcome.second, depth, -infinity, infinity, budget);
        }
        return expected;
    }
    if (depth == 0)
        return game.evaluate(state);
    const std::vector<typename G::Move> moves = game.legal_moves(state);
    if (moves.empty())
        return game.terminal_value(state);
    double best = -infinity;
    for (const auto& move : moves) {
        if (!budget.take())
            return 0.0;
        const typename G::State child = game.apply(state, move);
        const double value = G::alternates ? -negamax<Prune>(game, child, depth - 1, -beta, -alpha, budget)
                                           : negamax<Prune>(game, child, depth - 1, alpha, beta, budget);
        if (budget.aborted)
            return 0.0;
        best = std::max(best, value);
        if constexpr (Prune) {
            alpha = std::max(alpha, value);
            if (alpha >= beta)
                break;
        }
    }
    return best;
}

/* {
  "責務": {"depth_iteration": "反復深化の反復関数（αβ と Expectimax で共通）を作る"},
  "処理": [
    "1: iteration 0 で前回の結果と信頼度の状態を作り直す",
    "2: 深さ iteration+1 で根の手を順に調べる。前の反復の最善手を先に調べる",
    "3: 打ち切った時は、完了した前の反復の結果を返す。無ければ調べ終えた根の手の最善（深さ0）を返す"
  ],
  "引数": {"game": "ゲーム（反復関数が複写を持つ）"},
  "戻り値": {"iterate": "IterationFunction"},
  "副作用": "反復関数は時計を読む（time_limit がある時）",
  "エラー": {"logic_error": "偶然の確率が不正"}
}
*/
template <bool Prune, SearchGame G> IterationFunction<typename G::State, typename G::Move> depth_iteration(G game) {
    using State = typename G::State;
    using Move = typename G::Move;
    /* 反復をまたいで持つ状態 */
    struct Memory {
        std::optional<IterationOutcome<Move>> completed;
        StabilityConfidence<Move> stability;
        std::optional<std::chrono::steady_clock::time_point> deadline;
    };
    auto memory = std::make_shared<Memory>();
    return [game = std::move(game), memory](const ai_technique::DecisionRequest<State, Move>& request,
                                            const std::uint64_t iteration, const std::uint64_t remaining) {
        constexpr double infinity = std::numeric_limits<double>::infinity();
        if (iteration == 0)
            *memory = Memory{std::nullopt, {}, deadline_from(request.limits)};
        Budget budget{remaining, memory->deadline};
        const auto depth = static_cast<unsigned>(iteration + 1);

        std::vector<Move> order(request.legal_moves.begin(), request.legal_moves.end());
        if (memory->completed.has_value()) {
            const auto found = std::find(order.begin(), order.end(), memory->completed->best);
            if (found != order.end())
                std::rotate(order.begin(), found, found + 1);
        }

        Move best = order.front();
        double best_value = -infinity;
        for (const Move& move : order) {
            if (!budget.take())
                break;
            const State child = game.apply(request.state, move);
            /* 根では同点の手を区別しなくてよいため、現在の最善を下限にして枝刈りする */
            const double value = G::alternates ? -negamax<Prune>(game, child, depth - 1, -infinity, -best_value, budget)
                                               : negamax<Prune>(game, child, depth - 1, best_value, infinity, budget);
            if (budget.aborted)
                break;
            if (value > best_value) {
                best_value = value;
                best = move;
            }
        }

        IterationOutcome<Move> outcome;
        if (budget.aborted && memory->completed.has_value()) {
            outcome = *memory->completed;
            outcome.info = "partial_iteration_discarded";
        } else {
            outcome.best = best;
            outcome.score = std::isfinite(best_value) ? best_value : 0.0;
            outcome.depth = budget.aborted ? 0 : depth;
            if (!budget.aborted) {
                outcome.confidence = memory->stability.update(best);
                memory->completed = outcome;
            }
        }
        outcome.nodes = budget.used;
        return outcome;
    };
}

} // namespace detail

/* {
  "責務": {"make_alpha_beta_iteration": "反復深化の α-β（NegaMax）の反復関数を作る"},
  "処理": ["1: 枝刈りありの depth_iteration を作る"],
  "引数": {"game": "偶然の分岐を持たないゲーム"},
  "戻り値": {"iterate": "反復 i が深さ i+1 を探索する IterationFunction"},
  "副作用": "なし",
  "エラー": {},
  "補足": ["偶然の分岐があるゲームは、窓の枝刈りが期待値を壊すため受け付けない。Expectimax を使う"]
}
*/
template <SearchGame G>
    requires(!ChanceGame<G>)
IterationFunction<typename G::State, typename G::Move> make_alpha_beta_iteration(G game) {
    return detail::depth_iteration<true>(std::move(game));
}

/* {
  "責務": {"make_expectimax_iteration": "反復深化の Expectimax の反復関数を作る"},
  "処理": ["1: 枝刈りなしの depth_iteration を作る。偶然の局面は期待値にする"],
  "引数": {"game": "ゲーム。偶然の分岐が無ければ全幅の NegaMax と同じ"},
  "戻り値": {"iterate": "反復 i が手の深さ i+1 を探索する IterationFunction"},
  "副作用": "なし",
  "エラー": {}
}
*/
template <SearchGame G> IterationFunction<typename G::State, typename G::Move> make_expectimax_iteration(G game) {
    return detail::depth_iteration<false>(std::move(game));
}

/* {
  "責務": {"make_mcts_iteration": "評価関数を葉の値にする MCTS（UCT）の反復関数を作る。1反復は1シミュレーション、1ノード"},
  "処理": [
    "1: iteration 0 で根と根の手を作り直す",
    "2: 選択: 未展開の手が無い手番の局面は UCB1、偶然の局面は（確率×訪問数 - 子の訪問数）が最大の結果を辿る",
    "3: 展開: 未展開の子を1つ作り、tanh(評価/value_scale) を葉の値にする。子が偶然の局面なら結果の局面まで辿る",
    "4: 逆伝播: 視点が移るゲームは手の辺ごとに符号を反転する",
    "5: 根の手は訪問数（同数なら平均値、さらに順番）で選ぶ"
  ],
  "引数": {"game": "ゲーム", "options": "探索係数と評価の尺度"},
  "戻り値": {"iterate": "IterationFunction。score は根の最善手の平均値（-1〜1）"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "value_scale が正でない、exploration が負", "logic_error": "偶然の確率が不正"},
  "補足": [
    "乱数のプレイアウトは使わない（同じ入力で同じ結果にするため）。偶然の局面も確率に比例した決定的な割り当てにする",
    "信頼度は全ての根の手を1回以上訪問するまで0。以後は visit_share_confidence（1回の訪問で1.0になり即停止するのを防ぐ）"
  ]
}
*/
template <SearchGame G>
IterationFunction<typename G::State, typename G::Move> make_mcts_iteration(G game, const SearchOptions options = {}) {
    using State = typename G::State;
    using Move = typename G::Move;
    if (!(options.value_scale > 0.0) || !(options.exploration >= 0.0))
        throw std::invalid_argument("value_scale must be positive and exploration must not be negative");
    /* 木の節点。value_sum は、この節点の局面の手番側から見た値の合計 */
    struct Node {
        State state;
        std::vector<Move> moves;
        std::vector<double> probabilities;
        std::vector<State> outcomes;
        std::vector<std::size_t> children;
        std::uint64_t visits = 0;
        double value_sum = 0.0;
        bool chance = false;
    };
    auto tree = std::make_shared<std::vector<Node>>();
    return [game = std::move(game), options, tree](const ai_technique::DecisionRequest<State, Move>& request,
                                                   const std::uint64_t iteration, const std::uint64_t) {
        const auto make_node = [&game](State state) {
            Node node{std::move(state)};
            for (auto& outcome : detail::chance_of(game, node.state)) {
                node.probabilities.push_back(outcome.first);
                node.outcomes.push_back(std::move(outcome.second));
            }
            node.chance = !node.outcomes.empty();
            if (!node.chance)
                node.moves = game.legal_moves(node.state);
            return node;
        };
        /* 手番の局面の葉の値。終局なら終局の評価を使う。偶然の局面は評価せず、結果まで辿る */
        const auto leaf_value = [&game, &options](const Node& node) {
            const double raw = node.moves.empty() ? game.terminal_value(node.state) : game.evaluate(node.state);
            return std::tanh(raw / options.value_scale);
        };
        if (iteration == 0) {
            tree->clear();
            Node root{request.state};
            root.moves.assign(request.legal_moves.begin(), request.legal_moves.end());
            tree->push_back(std::move(root));
        }

        std::vector<std::size_t> path{0};
        unsigned depth = 0;
        double value = 0.0;
        while (true) {
            const std::size_t current = path.back();
            Node& node = (*tree)[current];
            const std::size_t branches = node.chance ? node.outcomes.size() : node.moves.size();
            if (branches == 0) {
                value = std::tanh(game.terminal_value(node.state) / options.value_scale);
                break;
            }
            std::size_t chosen = 0;
            const bool expanding = !node.chance && node.children.size() < branches;
            if (node.chance) {
                /* 子の番号を結果の番号と揃えるため、偶然の局面は最初に全部の子を作る */
                if (node.children.empty()) {
                    std::vector<std::size_t> children;
                    std::vector<State> outcomes = node.outcomes;
                    for (State& outcome : outcomes) {
                        children.push_back(tree->size());
                        tree->push_back(make_node(std::move(outcome)));
                    }
                    (*tree)[current].children = std::move(children);
                }
                const Node& parent = (*tree)[current];
                double best_deficit = -std::numeric_limits<double>::infinity();
                for (std::size_t i = 0; i < branches; ++i) {
                    const double deficit = parent.probabilities[i] * static_cast<double>(parent.visits + 1) -
                                           static_cast<double>((*tree)[parent.children[i]].visits);
                    if (deficit > best_deficit) {
                        best_deficit = deficit;
                        chosen = i;
                    }
                }
                const std::size_t child = parent.children[chosen];
                path.push_back(child);
                if ((*tree)[child].visits == 0 && !(*tree)[child].chance) {
                    value = leaf_value((*tree)[child]);
                    break;
                }
                continue;
            }
            if (expanding) {
                chosen = node.children.size();
                Node child = make_node(game.apply(node.state, node.moves[chosen]));
                const bool child_chance = child.chance;
                if (!child_chance)
                    value = leaf_value(child);
                (*tree)[current].children.push_back(tree->size());
                path.push_back(tree->size());
                tree->push_back(std::move(child));
                ++depth;
                if (child_chance)
                    continue;
                break;
            }
            double best_bound = -std::numeric_limits<double>::infinity();
            for (std::size_t i = 0; i < branches; ++i) {
                const Node& child = (*tree)[node.children[i]];
                const double mean = child.value_sum / static_cast<double>(child.visits);
                const double bound = (G::alternates ? -mean : mean) +
                                     options.exploration * std::sqrt(std::log(static_cast<double>(node.visits)) /
                                                                     static_cast<double>(child.visits));
                if (bound > best_bound) {
                    best_bound = bound;
                    chosen = i;
                }
            }
            path.push_back(node.children[chosen]);
            ++depth;
        }

        /* 葉から根へ戻る。偶然の辺は視点を変えない */
        for (std::size_t i = path.size(); i-- > 0;) {
            Node& node = (*tree)[path[i]];
            ++node.visits;
            node.value_sum += value;
            if (G::alternates && i > 0 && !(*tree)[path[i - 1]].chance)
                value = -value;
        }

        const Node& root = tree->front();
        std::size_t best = 0;
        std::uint64_t best_visits = 0;
        double best_mean = 0.0;
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < root.children.size(); ++i) {
            const Node& child = (*tree)[root.children[i]];
            const double sum_mean = child.value_sum / static_cast<double>(child.visits);
            const double mean = G::alternates ? -sum_mean : sum_mean;
            total += child.visits;
            if (child.visits > best_visits || (child.visits == best_visits && mean > best_mean)) {
                best = i;
                best_visits = child.visits;
                best_mean = mean;
            }
        }
        IterationOutcome<Move> outcome;
        outcome.best = root.moves[best];
        outcome.score = best_mean;
        outcome.confidence =
            root.children.size() < root.moves.size() ? 0.0 : visit_share_confidence(best_visits, total);
        outcome.nodes = 1;
        outcome.depth = depth;
        return outcome;
    };
}

/* {
  "責務": {"make_beam_iteration": "各深さで上位 beam_width 個の局面だけを残す Beam 探索の反復関数を作る。1反復で1手深くする"},
  "処理": [
    "1: iteration 0 で根の手を展開する",
    "2: 残した局面を展開し、指した側から見た静的評価の上位 beam_width 個を残す",
    "3: 残した木を葉から根へ NegaMax（1人ゲームは最大値）でまとめ、根の手を選ぶ",
    "4: 予算切れの層は捨てる（最初の層だけは途中の結果を使う）"
  ],
  "引数": {"game": "偶然の分岐を持たないゲーム", "options": "beam_width"},
  "戻り値": {"iterate": "IterationFunction"},
  "副作用": "反復関数は時計を読む（time_limit がある時）",
  "エラー": {"invalid_argument": "beam_width が0"},
  "補足": [
    "残した子が無い局面は静的評価のまま扱う（深さが混ざる）",
    "展開する局面が無くなった反復は、前の結果を返して1ノードと数える（予算で必ず停止させるため）"
  ]
}
*/
template <SearchGame G>
    requires(!ChanceGame<G>)
IterationFunction<typename G::State, typename G::Move> make_beam_iteration(G game, const SearchOptions options = {}) {
    using State = typename G::State;
    using Move = typename G::Move;
    if (options.beam_width == 0)
        throw std::invalid_argument("beam_width must be at least 1");
    /* 残した局面。value は手番側から見た静的評価 */
    struct Node {
        State state;
        std::size_t parent = 0;
        std::size_t root_move = 0;
        double value = 0.0;
    };
    /* 反復をまたいで持つ状態。nodes[0] は根。親は必ず子より前に並ぶ */
    struct Memory {
        std::vector<Node> nodes;
        std::vector<std::size_t> frontier;
        StabilityConfidence<Move> stability;
        std::optional<std::chrono::steady_clock::time_point> deadline;
        unsigned depth = 0;
        IterationOutcome<Move> last;
    };
    auto memory = std::make_shared<Memory>();
    return [game = std::move(game), options, memory](const ai_technique::DecisionRequest<State, Move>& request,
                                                     const std::uint64_t iteration, const std::uint64_t remaining) {
        if (iteration == 0) {
            *memory = Memory{};
            memory->deadline = detail::deadline_from(request.limits);
            memory->nodes.push_back(Node{request.state});
            memory->frontier = {0};
            memory->last.best = request.legal_moves.front();
        }
        detail::Budget budget{remaining, memory->deadline};

        std::vector<Node> layer;
        for (const std::size_t index : memory->frontier) {
            const Node& node = memory->nodes[index];
            const std::vector<Move> moves =
                index == 0 ? std::vector<Move>(request.legal_moves.begin(), request.legal_moves.end())
                           : std::vector<Move>(game.legal_moves(node.state));
            for (std::size_t i = 0; i < moves.size(); ++i) {
                if (!budget.take())
                    break;
                State child = game.apply(node.state, moves[i]);
                const double value =
                    game.legal_moves(child).empty() ? game.terminal_value(child) : game.evaluate(child);
                layer.push_back(Node{std::move(child), index, index == 0 ? i : node.root_move, value});
            }
            if (budget.aborted)
                break;
        }

        if (layer.empty() || (budget.aborted && iteration > 0)) {
            IterationOutcome<Move> outcome = memory->last;
            outcome.nodes = std::max<std::uint64_t>(budget.used, 1);
            outcome.info = "layer_not_expanded";
            return outcome;
        }

        std::stable_sort(layer.begin(), layer.end(), [](const Node& left, const Node& right) {
            return G::alternates ? left.value < right.value : left.value > right.value;
        });
        if (layer.size() > options.beam_width)
            layer.erase(layer.begin() + static_cast<std::ptrdiff_t>(options.beam_width), layer.end());
        memory->frontier.clear();
        for (Node& node : layer) {
            memory->frontier.push_back(memory->nodes.size());
            memory->nodes.push_back(std::move(node));
        }
        ++memory->depth;

        /* 子は親より後ろにあるため、後ろから順に処理すれば子の値が先に確定する */
        std::vector<std::optional<double>> backed(memory->nodes.size());
        double best_value = -std::numeric_limits<double>::infinity();
        std::size_t best_root = 0;
        for (std::size_t i = memory->nodes.size(); i-- > 1;) {
            const Node& node = memory->nodes[i];
            const double own = backed[i].value_or(node.value);
            const double seen_by_parent = G::alternates ? -own : own;
            if (node.parent == 0) {
                /* 同点は先に残した（評価順が上の）手を選ぶ */
                if (seen_by_parent >= best_value) {
                    best_value = seen_by_parent;
                    best_root = node.root_move;
                }
            } else {
                backed[node.parent] = std::max(backed[node.parent].value_or(seen_by_parent), seen_by_parent);
            }
        }

        IterationOutcome<Move> outcome;
        outcome.best = request.legal_moves[best_root];
        outcome.score = best_value;
        outcome.confidence = memory->stability.update(outcome.best);
        outcome.nodes = budget.used;
        outcome.depth = memory->depth;
        memory->last = outcome;
        return outcome;
    };
}

} // namespace kadoka::search_family
