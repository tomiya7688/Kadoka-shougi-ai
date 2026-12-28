#include "kadoka/tabu/strategy_search.hpp"

#include <algorithm>
#include <climits>
#include <deque>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace kadoka::tabu {

namespace {

// {
//   責務: [shuffled: 0からcount-1の番号を乱数で並べ替える（標準ライブラリの実装差に依存しない）],
//   引数: [count: 番号の数] [engine: 乱数],
//   戻り値: [並べ替えた番号の列],
//   処理: [1: 番号を並べる] [2: Fisher-Yatesで交換する]
// }
std::vector<std::size_t> shuffled(std::size_t count, std::mt19937_64& engine) {
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), std::size_t{0});
    for (std::size_t i = count; i > 1; --i) {
        std::swap(order[i - 1], order[static_cast<std::size_t>(engine() % i)]);
    }
    return order;
}

// {
//   責務: [Node: 展開済みの根1つの葉の評価表を保持する],
//   フィールド: [info: 応手一覧] [leaves: 応手ごとの返し手の評価（未評価は空）] [reply_order: 応手の並べ順] [answer_order: 返し手の並べ順] [visits: 現在の根になった回数] [covered: 全応手に評価があるか]
// }
struct Node {
    const StrategyRoot* info = nullptr;
    std::vector<std::vector<std::optional<int>>> leaves{};
    std::vector<std::size_t> reply_order{};
    std::vector<std::vector<std::size_t>> answer_order{};
    std::size_t visits = 0;
    bool covered = false;
};

// {
//   責務: [Solution: 解（戦略）を根の手と応手ごとの返し手で表す],
//   フィールド: [root: 根の手の番号] [answers: 応手ごとの返し手の番号（終局する応手は未使用）]
// }
struct Solution {
    std::size_t root = 0;
    std::vector<std::size_t> answers{};
};

// {
//   責務: [Score: 戦略の良さを保証値と最悪の応手の数で比べる],
//   フィールド: [value: 全応手の最小値] [critical: 最小値になる応手の数（少ないほど良い）]
// }
struct Score {
    int value = INT_MIN;
    std::size_t critical = 0;
    // {
    //   責務: [better_than: この戦略が他より良いかを返す],
    //   引数: [other: 比べる戦略の良さ],
    //   戻り値: [保証値が高い、または同じで最悪の応手が少なければtrue],
    //   処理: [1: 保証値を比べる] [2: 同じなら数を比べる]
    // }
    [[nodiscard]] bool better_than(const Score& other) const {
        return value > other.value || (value == other.value && critical < other.critical);
    }
};

// {
//   責務: [Search: 1回の戦略探索の状態（評価表・禁止リスト・指標）を保持して進める],
//   フィールド: [problem_: 戦略空間] [config_: 設定] [engine_: 乱数] [nodes_: 根ごとの評価表] [root_order_: 根の並べ順]
//   [answer_tabu_: 外した返し手の禁止列] [root_tabu_: 離れた根の禁止列] [result_: 結果] [halted_: 停止したか] [walk_best_: 訪れた戦略の最良値]
// }
class Search {
  public:
    // {
    //   責務: [Search: 探索の状態を初期化する],
    //   引数: [problem: 戦略空間] [config: 設定],
    //   戻り値: [なし],
    //   処理: [1: 根の並べ順をseedで決める]
    // }
    Search(const StrategyProblem& problem, const StrategyConfig& config)
        : problem_(problem), config_(config), engine_(config.seed), nodes_(problem.root_count),
          root_order_(shuffled(problem.root_count, engine_)) {}

    // {
    //   責務: [run: 方式に応じた探索を最後まで進める],
    //   引数: [なし],
    //   戻り値: [探索の結果],
    //   処理: [1: 方式を選んで進める]
    // }
    StrategyResult run() {
        if (problem_.root_count == 0) {
            result_.stop = StrategyStop::NoCandidates;
        } else if (config_.mode == StrategyMode::RandomWithoutReplacement) {
            run_random();
        } else {
            run_walk();
        }
        return result_;
    }

  private:
    // {
    //   責務: [stopped: 停止理由が確定したかを調べる（時間上限も確認する）],
    //   引数: [なし],
    //   戻り値: [止めるならtrue],
    //   処理: [1: 停止済みか確認する] [2: should_stopを確認する],
    //   副作用: [halted_ と停止理由を書き換える]
    // }
    bool stopped() {
        if (!halted_ && problem_.should_stop && problem_.should_stop()) {
            halt(StrategyStop::TimeLimit);
        }
        return halted_;
    }

    // {
    //   責務: [halt: 探索を止めて理由を記録する（最初の理由を残す）],
    //   引数: [reason: 停止理由],
    //   戻り値: [なし],
    //   処理: [1: 未停止なら理由を記録する]
    // }
    void halt(StrategyStop reason) {
        if (!halted_) {
            halted_ = true;
            result_.stop = reason;
        }
    }

    // {
    //   責務: [node: 根を展開して評価表を返す],
    //   引数: [root: 根の番号],
    //   戻り値: [評価表。予算切れはnullptr],
    //   処理: [1: 未展開ならexpandを呼ぶ] [2: 応手と返し手の並べ順を決める] [3: 終局だけで保証値が定まるかを反映する]
    // }
    Node* node(std::size_t root) {
        Node& n = nodes_[root];
        if (n.info != nullptr) {
            return &n;
        }
        const StrategyRoot* info = problem_.expand(root);
        if (info == nullptr) {
            halt(StrategyStop::BudgetExhausted);
            return nullptr;
        }
        n.info = info;
        n.reply_order = shuffled(info->replies.size(), engine_);
        for (const auto& reply : info->replies) {
            n.leaves.emplace_back(reply.answer_keys.size());
            n.answer_order.push_back(shuffled(reply.answer_keys.size(), engine_));
        }
        refresh(root);
        return &n;
    }

    // {
    //   責務: [refresh: 根の保証値を評価表から求め直して最良を更新する（全応手に評価がある時だけ）],
    //   引数: [root: 根の番号],
    //   戻り値: [なし],
    //   処理: [1: 応手ごとの最大の返し手を取る] [2: 未評価の応手があれば何もしない] [3: 最小値が最良を超えれば更新する]
    // }
    void refresh(std::size_t root) {
        Node& n = nodes_[root];
        int value = INT_MAX;
        if (n.info->terminal) {
            value = *n.info->terminal;
        } else {
            for (std::size_t r = 0; r < n.info->replies.size(); ++r) {
                std::optional<int> reply = n.info->replies[r].terminal;
                if (!reply) {
                    for (const auto& leaf : n.leaves[r]) {
                        if (leaf && (!reply || *leaf > *reply)) {
                            reply = leaf;
                        }
                    }
                }
                if (!reply) {
                    return;
                }
                value = std::min(value, *reply);
            }
            if (value == INT_MAX) {
                return;
            }
        }
        n.covered = true;
        if (!result_.best_root) {
            result_.first_value = value;
        }
        if (!result_.best_root || value > result_.best_value) {
            result_.best_root = root;
            result_.best_value = value;
        }
    }

    // {
    //   責務: [leaf: 葉を評価する（評価済みは再利用する）],
    //   引数: [root: 根] [reply: 応手] [answer: 返し手],
    //   戻り値: [評価値。予算切れ・時間切れは空],
    //   処理: [1: 表にあれば返す] [2: 停止を確認して評価し、保証値を更新する]
    // }
    std::optional<int> leaf(std::size_t root, std::size_t reply, std::size_t answer) {
        auto& slot = nodes_[root].leaves[reply][answer];
        if (slot) {
            return slot;
        }
        if (stopped()) {
            return std::nullopt;
        }
        const std::optional<int> value = problem_.leaf(root, reply, answer);
        if (!value) {
            halt(StrategyStop::BudgetExhausted);
            return std::nullopt;
        }
        slot = value;
        ++result_.evaluations;
        refresh(root);
        return value;
    }

    // {
    //   責務: [build: 根の戦略を作る。前の解と同じ応手には同じ返し手を引き継ぐ],
    //   引数: [root: 根] [previous: 引き継ぎ元の解（無ければnullptr）],
    //   戻り値: [戦略。停止した時は空],
    //   処理: [1: 応手ごとに引き継ぎ・評価済みの最良・並べ順の先頭の順で返し手を選ぶ] [2: 葉を評価する]
    // }
    std::optional<Solution> build(std::size_t root, const Solution* previous) {
        Node* n = node(root);
        if (n == nullptr) {
            return std::nullopt;
        }
        Solution solution{root, std::vector<std::size_t>(n->info->replies.size(), 0)};
        if (n->info->terminal) {
            return solution;
        }
        for (const std::size_t r : n->reply_order) {
            const StrategyReply& reply = n->info->replies[r];
            if (reply.terminal) {
                continue;
            }
            std::optional<std::size_t> chosen;
            if (previous != nullptr) {
                chosen = inherited(*previous, *n, r);
            }
            if (!chosen) {
                for (const std::size_t a : n->answer_order[r]) {
                    if (n->leaves[r][a] && (!chosen || *n->leaves[r][a] > *n->leaves[r][*chosen])) {
                        chosen = a;
                    }
                }
            }
            solution.answers[r] = chosen.value_or(n->answer_order[r].front());
            if (!leaf(root, r, solution.answers[r])) {
                return std::nullopt;
            }
        }
        return solution;
    }

    // {
    //   責務: [inherited: 前の解で同じ応手に使った返し手が今の根でも合法なら返す],
    //   引数: [previous: 前の解] [n: 今の根の評価表] [r: 今の応手],
    //   戻り値: [返し手の番号。無ければ空],
    //   処理: [1: 応手のkeyを照合する] [2: 返し手のkeyを照合する]
    // }
    std::optional<std::size_t> inherited(const Solution& previous, const Node& n, std::size_t r) const {
        const StrategyRoot& old = *nodes_[previous.root].info;
        for (std::size_t q = 0; q < old.replies.size(); ++q) {
            if (old.replies[q].key != n.info->replies[r].key || old.replies[q].terminal) {
                continue;
            }
            const auto key = old.replies[q].answer_keys[previous.answers[q]];
            const auto& keys = n.info->replies[r].answer_keys;
            const auto found = std::find(keys.begin(), keys.end(), key);
            if (found != keys.end()) {
                return static_cast<std::size_t>(found - keys.begin());
            }
        }
        return std::nullopt;
    }

    // {
    //   責務: [value_of: 応手1つの値（終局値または選んだ返し手の葉）を返す],
    //   引数: [s: 戦略] [r: 応手],
    //   戻り値: [根の手番側の視点の値],
    //   処理: [1: 終局ならその値] [2: それ以外は評価表の値]
    // }
    int value_of(const Solution& s, std::size_t r) const {
        const Node& n = nodes_[s.root];
        const auto& reply = n.info->replies[r];
        return reply.terminal ? *reply.terminal : *n.leaves[r][s.answers[r]];
    }

    // {
    //   責務: [score: 戦略の保証値と最悪の応手の数を求める],
    //   引数: [s: 戦略（全ての葉が評価済み）],
    //   戻り値: [良さ],
    //   処理: [1: 全応手の最小値と数を数える]
    // }
    Score score(const Solution& s) const {
        const Node& n = nodes_[s.root];
        if (n.info->terminal) {
            return {*n.info->terminal, 0};
        }
        Score out{INT_MAX, 0};
        for (std::size_t r = 0; r < n.info->replies.size(); ++r) {
            const int v = value_of(s, r);
            if (v < out.value) {
                out = {v, 1};
            } else if (v == out.value) {
                ++out.critical;
            }
        }
        return out;
    }

    // {
    //   責務: [critical_reply: 返し手を変えられる最悪の応手を選ぶ],
    //   引数: [s: 戦略] [current: その良さ],
    //   戻り値: [応手の番号。最悪が終局だけなら空],
    //   処理: [1: 並べ順で最小値の応手を探す] [2: 終局の応手が最小なら改善できない]
    // }
    std::optional<std::size_t> critical_reply(const Solution& s, const Score& current) const {
        const Node& n = nodes_[s.root];
        if (n.info->terminal) {
            return std::nullopt;
        }
        std::optional<std::size_t> found;
        for (const std::size_t r : n.reply_order) {
            if (value_of(s, r) != current.value) {
                continue;
            }
            if (n.info->replies[r].terminal) {
                return std::nullopt;
            }
            if (!found && n.info->replies[r].answer_keys.size() > 1) {
                found = r;
            }
        }
        return found;
    }

    // {
    //   責務: [answer_move: 最悪の応手への返し手を変える近傍の中で最良の戦略を返す],
    //   引数: [s: 現在の戦略] [current: その良さ],
    //   戻り値: [移動先と良さ、外す返し手の禁止属性。候補が無ければ空],
    //   処理: [1: 禁止（aspirationで解除）を除く返し手を未評価優先で集める] [2: 評価して最良を選ぶ]
    // }
    std::optional<std::tuple<Solution, Score, bool>> answer_move(const Solution& s, const Score& current) {
        const auto critical = critical_reply(s, current);
        if (!critical) {
            return std::nullopt;
        }
        const std::size_t r = *critical;
        Node& n = nodes_[s.root];
        std::vector<std::size_t> fresh;
        std::vector<std::size_t> seen;
        for (const std::size_t a : n.answer_order[r]) {
            if (a != s.answers[r]) {
                (n.leaves[r][a] ? seen : fresh).push_back(a);
            }
        }
        std::stable_sort(seen.begin(), seen.end(),
                         [&n, r](std::size_t x, std::size_t y) { return *n.leaves[r][x] > *n.leaves[r][y]; });
        fresh.insert(fresh.end(), seen.begin(), seen.end());

        std::optional<std::tuple<Solution, Score, bool>> best;
        std::size_t taken = 0;
        for (const std::size_t a : fresh) {
            if (taken >= config_.answer_neighborhood) {
                break;
            }
            const bool tabu = std::find(answer_tabu_.begin(), answer_tabu_.end(), std::make_tuple(s.root, r, a)) !=
                              answer_tabu_.end();
            // 禁止中の返し手は評価済みなので、追加の評価なしでaspirationを判定できる
            if (tabu && !(config_.aspiration && n.leaves[r][a])) {
                continue;
            }
            Solution next = s;
            next.answers[r] = a;
            if (!leaf(s.root, r, a)) {
                return std::nullopt;
            }
            const Score next_score = score(next);
            if (tabu && next_score.value <= walk_best_) {
                continue;
            }
            ++taken;
            if (!best || next_score.better_than(std::get<1>(*best))) {
                best = std::make_tuple(std::move(next), next_score, tabu);
            }
        }
        return best;
    }

    // {
    //   責務: [root_move: 別の根へ移る近傍（構造が近い根を優先）の中で最良の戦略を返す],
    //   引数: [s: 現在の戦略],
    //   戻り値: [移動先と良さ。候補が無いか停止した時は空],
    //   処理: [1: 禁止でない根を、訪問が少なく構造が近い順に並べる] [2: 戦略を作って最良を選ぶ]
    // }
    std::optional<std::pair<Solution, Score>> root_move(const Solution& s) {
        std::vector<std::size_t> candidates;
        for (const std::size_t root : root_order_) {
            if (root != s.root && std::find(root_tabu_.begin(), root_tabu_.end(), root) == root_tabu_.end()) {
                candidates.push_back(root);
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(), [this, &s](std::size_t x, std::size_t y) {
            const bool rx = problem_.related && problem_.related(s.root, x);
            const bool ry = problem_.related && problem_.related(s.root, y);
            return std::make_pair(nodes_[x].visits, !rx) < std::make_pair(nodes_[y].visits, !ry);
        });
        std::optional<std::pair<Solution, Score>> best;
        for (std::size_t i = 0; i < candidates.size() && i < config_.root_neighborhood; ++i) {
            auto next = build(candidates[i], &s);
            if (!next) {
                return std::nullopt;
            }
            const Score next_score = score(*next);
            if (!best || next_score.better_than(best->second)) {
                best = std::make_pair(std::move(*next), next_score);
            }
        }
        return best;
    }

    // {
    //   責務: [forget: 禁止列の末尾に属性を加え、tenureを超えた古いものを捨てる],
    //   引数: [list: 禁止列] [item: 属性] [tenure: 保持数],
    //   戻り値: [なし],
    //   処理: [1: 加える] [2: 超過分を先頭から捨てる]
    // }
    template <typename T> void forget(std::deque<T>& list, const T& item, std::size_t tenure) const {
        if (config_.mode == StrategyMode::NoTabu) {
            return;
        }
        list.push_back(item);
        while (list.size() > tenure) {
            list.pop_front();
        }
    }

    // {
    //   責務: [run_walk: 現在の戦略の近傍を反復して移動する（tabuあり・なし）],
    //   処理: [1: 初期の根の戦略を作る] [2: 返し手の移動で改善すれば移る] [3: 改善できなければ根の移動と比べて悪化も許して移る]
    //   [4: 停滞したら訪問の少ない根へ移る] [5: 指標を記録する],
    //   引数: [なし],
    //   戻り値: [なし]
    // }
    void run_walk() {
        auto current = build(root_order_.front(), nullptr);
        if (!current) {
            return;
        }
        Score current_score = score(*current);
        walk_best_ = current_score.value;
        ++nodes_[current->root].visits;
        std::set<std::pair<std::size_t, std::vector<std::size_t>>> visited{{current->root, current->answers}};
        std::size_t stall = 0;
        std::size_t idle = 0;
        bool worsened = false;

        while (!stopped()) {
            if (result_.iterations >= config_.max_iterations) {
                halt(StrategyStop::IterationLimit);
                break;
            }
            const std::size_t before = result_.evaluations;
            std::optional<Solution> next;
            Score next_score;
            bool root_changed = false;

            if (config_.stall_limit > 0 && stall >= config_.stall_limit) {
                std::size_t target = root_order_.front();
                for (const std::size_t root : root_order_) {
                    if (nodes_[root].visits < nodes_[target].visits) {
                        target = root;
                    }
                }
                next = build(target, &*current);
                if (next) {
                    next_score = score(*next);
                    root_changed = true;
                    stall = 0;
                    ++result_.diversifications;
                }
            } else {
                auto answer = answer_move(*current, current_score);
                std::optional<std::pair<Solution, Score>> other;
                if (!halted_ && (!answer || !std::get<1>(*answer).better_than(current_score))) {
                    other = root_move(*current);
                }
                if (other && (!answer || other->second.better_than(std::get<1>(*answer)))) {
                    next = std::move(other->first);
                    next_score = other->second;
                    root_changed = true;
                } else if (answer) {
                    next = std::move(std::get<0>(*answer));
                    next_score = std::get<1>(*answer);
                    result_.aspirations += std::get<2>(*answer) ? 1 : 0;
                }
            }
            if (halted_) {
                break;
            }
            ++result_.iterations;
            idle = result_.evaluations == before ? idle + 1 : 0;
            if (idle >= config_.idle_limit) {
                halt(StrategyStop::SpaceExhausted);
                break;
            }
            if (!next) {
                // 全ての候補が禁止中なら最も古い禁止を解く
                if (!answer_tabu_.empty()) {
                    answer_tabu_.pop_front();
                }
                if (!root_tabu_.empty()) {
                    root_tabu_.pop_front();
                }
                ++stall;
                ++idle;
                continue;
            }

            if (root_changed) {
                forget(root_tabu_, current->root, config_.root_tenure);
                ++nodes_[next->root].visits;
            } else {
                for (std::size_t r = 0; r < current->answers.size(); ++r) {
                    if (current->answers[r] != next->answers[r]) {
                        forget(answer_tabu_, std::make_tuple(current->root, r, current->answers[r]),
                               config_.answer_tenure);
                    }
                }
            }
            worsened = worsened || current_score.better_than(next_score);
            current = std::move(next);
            current_score = next_score;
            if (!visited.insert({current->root, current->answers}).second) {
                ++result_.revisits;
            }
            if (current_score.value > walk_best_) {
                walk_best_ = current_score.value;
                result_.escapes += worsened ? 1 : 0;
                worsened = false;
                stall = 0;
            } else {
                ++stall;
            }
        }
    }

    // {
    //   責務: [run_random: 比較対照。根を一様に選び、未展開なら戦略を作り、展開済みなら未評価の葉を1つ無作為に評価する],
    //   処理: [1: 評価する葉が残る根を選ぶ] [2: 非復元で評価する],
    //   引数: [なし],
    //   戻り値: [なし]
    // }
    void run_random() {
        std::vector<std::size_t> alive = root_order_;
        while (!alive.empty() && !stopped()) {
            if (result_.iterations >= config_.max_iterations) {
                halt(StrategyStop::IterationLimit);
                return;
            }
            const std::size_t slot = static_cast<std::size_t>(engine_() % alive.size());
            const std::size_t root = alive[slot];
            if (nodes_[root].info == nullptr) {
                if (!build(root, nullptr)) {
                    return;
                }
            } else {
                Node& n = nodes_[root];
                std::vector<std::pair<std::size_t, std::size_t>> open;
                for (std::size_t r = 0; r < n.leaves.size(); ++r) {
                    for (std::size_t a = 0; a < n.leaves[r].size(); ++a) {
                        if (!n.info->replies[r].terminal && !n.leaves[r][a]) {
                            open.emplace_back(r, a);
                        }
                    }
                }
                if (open.empty() || n.info->terminal) {
                    alive.erase(alive.begin() + static_cast<std::ptrdiff_t>(slot));
                    continue;
                }
                const auto [r, a] = open[static_cast<std::size_t>(engine_() % open.size())];
                if (!leaf(root, r, a)) {
                    return;
                }
            }
            ++result_.iterations;
        }
        halt(StrategyStop::SpaceExhausted);
    }

    const StrategyProblem& problem_;
    const StrategyConfig& config_;
    std::mt19937_64 engine_;
    std::vector<Node> nodes_;
    std::vector<std::size_t> root_order_;
    std::deque<std::tuple<std::size_t, std::size_t, std::size_t>> answer_tabu_{};
    std::deque<std::size_t> root_tabu_{};
    StrategyResult result_{};
    bool halted_ = false;
    int walk_best_ = INT_MIN;
};

} // namespace

// {
//   責務: [run_strategy_search: 戦略空間を指定の方式で探索し、保証値が最大の根の手を返す],
//   処理: [1: 設定とcallbackを検査する] [2: Searchを走らせる],
//   引数: [problem: 戦略空間] [config: 探索の設定],
//   戻り値: [result: 最良の根・保証値・指標・停止理由],
//   副作用: [problem のcallbackを呼ぶ],
//   エラー: [answer_neighborhood が0、または必須callbackが空ならinvalid_argument]
// }
StrategyResult run_strategy_search(const StrategyProblem& problem, const StrategyConfig& config) {
    if (config.answer_neighborhood == 0 || !problem.expand || !problem.leaf) {
        throw std::invalid_argument("strategy search needs neighborhoods and callbacks");
    }
    return Search(problem, config).run();
}

} // namespace kadoka::tabu
