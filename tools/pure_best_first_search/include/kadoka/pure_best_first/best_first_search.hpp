#pragma once

// {
//   責務: [根手ごとの探索木と優先キューで最も有望な未展開葉を展開する、ゲーム非依存のBest-First探索を提供する],
//   依存: [標準ライブラリのみ（局面型・合法手・終局・評価はCallbacksで受け取る）]
// }

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::pure_best_first {

// 深さ上限。根の着手を1手目として数える（Issue #482 の実装仕様 v1）。
inline constexpr int kMaxSearchDepth = 4;

// 終局の基準点。勝ちは kTerminalScore - 深さ、負けは -(kTerminalScore - 深さ) とする。
inline constexpr double kTerminalScore = 1000000.0;

/*
{
  "責務": { "TerminalResult": "終局の結果を、判定対象の局面の手番側の視点で表す" },
  "補足": [
    "Win は手番側の勝ち、Loss は手番側の負け、Draw は引き分けを表す",
    "根視点への変換は探索側で行う"
  ]
}
*/
enum class TerminalResult : std::uint8_t {
    Win,
    Loss,
    Draw,
};

/*
{
  "責務": { "StopReason": "探索が止まった理由を表す" },
  "補足": [
    "Exhausted は展開可能な葉が無くなり、深さ上限で打ち切った葉も無いこと（木を読み切った）",
    "DepthLimit は展開可能な葉が無くなったが、深さ上限で打ち切った非終局の葉があること",
    "NodeBudget は展開回数の上限に達したこと",
    "Deadline は時間上限を過ぎたこと",
    "Cancelled は取り消し要求があったこと"
  ]
}
*/
enum class StopReason : std::uint8_t {
    Exhausted,
    DepthLimit,
    NodeBudget,
    Deadline,
    Cancelled,
};

/*
{
  "責務": { "Callbacks": "探索対象の状態に対する合法手・遷移・終局判定・静的評価を外部から受け取る" },
  "フィールド": {
    "legal_moves": "局面の合法手の列（決定的な順序）",
    "apply": "局面に手を指した後の局面を返す",
    "terminal": "経路（path[0] は根、path.back() が判定対象）の終局を、path.back() の手番側の視点で返す。終局でなければ空",
    "evaluate": "局面の静的評価値を、手番側の視点で返す"
  },
  "補足": [
    "State と Move は既定構築可能で、値として扱えること",
    "探索はこれらの関数だけを使い、独自の合法手生成をしない"
  ]
}
*/
template <typename State, typename Move> struct Callbacks {
    std::function<std::vector<Move>(const State&)> legal_moves{};
    std::function<State(const State&, const Move&)> apply{};
    std::function<std::optional<TerminalResult>(const std::vector<State>&)> terminal{};
    std::function<double(const State&)> evaluate{};
};

/*
{
  "責務": { "Options": "探索の深さ・展開回数・時間・取り消しの上限を保持する" },
  "フィールド": {
    "max_depth": "深さ上限（1以上、既定は kMaxSearchDepth）",
    "expansion_budget": "葉の展開回数の上限（0以上。固定値なので再現できる）",
    "time_limit": "時間上限（空なら時間制限なし）",
    "cancel": "取り消しフラグ（空なら取り消しなし）。呼び出し中に寿命が尽きないこと"
  },
  "補足": ["時間は各展開の前に確認するため、上限を少し超えることはある"]
}
*/
struct Options {
    int max_depth = kMaxSearchDepth;
    std::uint64_t expansion_budget = 1000;
    std::optional<std::chrono::milliseconds> time_limit{};
    const std::atomic<bool>* cancel = nullptr;
};

/*
{
  "責務": { "SearchOutcome": "探索の結果（最善手・根視点の値・消費量・到達深度・停止理由）を保持する" },
  "フィールド": {
    "best_move": "最善手。根に合法手が無ければ空",
    "value": "最善手の根視点の評価値",
    "expansions": "実行した葉の展開回数",
    "nodes_created": "生成したノード数（根の子を含み、根は含まない）",
    "evaluated_nodes": "静的評価を呼んだノード数（終局ノードは評価しないので含まない）",
    "generated_depth": "最大生成深度。作成したノードの深さの最大（根は0、根の子は1）",
    "expanded_depth": "最大展開深度。子を作ったノードの深さの最大（根だけなら0）",
    "completed_depth": "完全探索深度。この深さより浅い全ての非終局ノードを展開済みである最大の深さ",
    "elapsed": "探索にかかった時間（根の子の作成を含む）",
    "stop": "停止理由"
  }
}
*/
template <typename Move> struct SearchOutcome {
    std::optional<Move> best_move{};
    double value = 0.0;
    std::uint64_t expansions = 0;
    std::uint64_t nodes_created = 0;
    std::uint64_t evaluated_nodes = 0;
    int generated_depth = 0;
    int expanded_depth = 0;
    int completed_depth = 0;
    std::chrono::microseconds elapsed{0};
    StopReason stop = StopReason::Exhausted;
};

/*
{
  "責務": { "BestFirstSearch": "根手ごとの木を優先キューで展開し、根視点の値で最善手を選ぶ" },
  "処理": [
    "根の合法手ごとに木を作り、根の子を静的評価して開始時の合法 fallback を確保する",
    "根の子の値が最大の木を選び、その木の best path 上の未展開葉を展開する（取れなければ優先キューから取る）",
    "展開後は相手層を min、自分層を max で祖先へ伝播する",
    "展開回数・時間・取り消しの上限に達したら止め、根の子の最大値の手を返す"
  ],
  "補足": [
    "優先キューは深さの浅い順、同じ深さは作成順。展開済みになった葉の古い要素は version と状態で破棄する",
    "値は常に根視点。ノードの深さが偶数なら根側が手番、奇数なら相手側が手番"
  ]
}
*/
template <typename State, typename Move> class BestFirstSearch {
  public:
    using CallbacksType = Callbacks<State, Move>;
    using OutcomeType = SearchOutcome<Move>;

    /*
    {
      "責務": { "search": "根局面から Best-First 探索を行い、根視点の最善手を返す" },
      "処理": [
        "上限の値を検証する",
        "根の合法手ごとに子ノードを作り、優先キューに入れる",
        "停止条件まで葉を展開する",
        "根の子の最大値の手を最善手として返す"
      ],
      "引数": {
        "root": "探索する根の状態",
        "callbacks": "合法手・遷移・終局・評価の関数",
        "options": "探索の上限"
      },
      "戻り値": { "outcome": "最善手・値・消費量・停止理由" },
      "副作用": { "なし": "根の状態は変更しない" },
      "エラー": { "std::invalid_argument": "深さ上限が1未満、時間上限が負、または関数が未設定の時" }
    }
    */
    [[nodiscard]] static OutcomeType search(const State& root, const CallbacksType& callbacks, const Options& options) {
        validate(callbacks, options);
        Searcher searcher(root, callbacks, options);
        return searcher.run();
    }

  private:
    static constexpr std::size_t kNoNode = std::numeric_limits<std::size_t>::max();

    /*
    {
      "責務": { "validate": "探索に必要な関数と上限が有効かを確かめる" },
      "処理": ["関数が全て設定されているか確認する", "深さ上限と時間上限を確認する"],
      "引数": { "callbacks": "確認する関数", "options": "確認する上限" },
      "戻り値": { "なし": "問題があれば例外を投げる" },
      "エラー": { "std::invalid_argument": "不正な設定" }
    }
    */
    static void validate(const CallbacksType& callbacks, const Options& options) {
        if (!callbacks.legal_moves || !callbacks.apply || !callbacks.terminal || !callbacks.evaluate)
            throw std::invalid_argument("pure best first callbacks must all be set");
        if (options.max_depth < 1)
            throw std::invalid_argument("pure best first max_depth must be at least 1");
        if (options.time_limit.has_value() && options.time_limit->count() < 0)
            throw std::invalid_argument("pure best first time_limit must not be negative");
    }

    /*
    {
      "責務": { "Node": "探索木の1局面と、その展開状態・値を保持する" },
      "フィールド": {
        "state": "局面",
        "parent": "親ノードの添字（根の子は空）",
        "depth": "根からの手数。根の子は1",
        "terminal": "終局なら結果（手番側の視点）",
        "expanded": "子を展開済みか",
        "closed": "展開できない（終局または深さ上限）か",
        "version": "展開のたびに増える版。古い優先キュー要素の判定に使う",
        "value": "根視点の値（未展開なら静的評価、展開済みなら子の伝播値）",
        "children": "子ノードの添字（決定的な順序）"
      }
    }
    */
    struct Node {
        State state{};
        std::size_t parent = kNoNode;
        int depth = 0;
        std::optional<TerminalResult> terminal{};
        bool expanded = false;
        bool closed = false;
        std::uint64_t version = 0;
        double value = 0.0;
        std::vector<std::size_t> children{};
    };

    /*
    {
      "責務": { "Entry": "優先キューの1要素（葉の候補と、作成時の版）を保持する" },
      "フィールド": {
        "depth": "葉の深さ（浅いほど先に取る）",
        "seq": "作成順の番号（同じ深さの同点順）",
        "node": "葉の添字",
        "version": "作成時の葉の版"
      }
    }
    */
    struct Entry {
        int depth = 0;
        std::uint64_t seq = 0;
        std::size_t node = kNoNode;
        std::uint64_t version = 0;
    };

    /*
    {
      "責務": { "EntryLater": "優先キューで浅い深さ・若い番号を先頭にする比較を与える" },
      "処理": ["深さが違えば浅い方を先にする", "深さが同じなら作成順が早い方を先にする"]
    }
    */
    struct EntryLater {
        bool operator()(const Entry& lhs, const Entry& rhs) const {
            if (lhs.depth != rhs.depth)
                return lhs.depth > rhs.depth;
            return lhs.seq > rhs.seq;
        }
    };

    /*
    {
      "責務": { "Tree": "根の1手に対応する探索木の優先キューと状態を保持する" },
      "フィールド": {
        "root_child": "根の子ノードの添字",
        "queue": "展開候補の葉の優先キュー",
        "exhausted": "展開できる葉が無くなったか"
      }
    }
    */
    struct Tree {
        std::size_t root_child = kNoNode;
        std::priority_queue<Entry, std::vector<Entry>, EntryLater> queue{};
        bool exhausted = false;
    };

    /*
    {
      "責務": { "Searcher": "1回の探索の作業状態（木・キュー・消費量）を保持し、探索を進める" },
      "フィールド": {
        "root": "根の状態",
        "callbacks": "外部の関数",
        "options": "探索の上限",
        "nodes": "全ノード",
        "trees": "根の手ごとの木",
        "root_moves": "根の合法手（trees と同じ添字）",
        "seq": "次に付与する作成順の番号",
        "expansions": "展開回数",
        "open_counts": "深さごとの、未展開で展開可能なノードの数（完全探索深度の算出に使う）",
        "open_total": "未展開で展開可能なノードの総数",
        "evaluated": "静的評価を呼んだ回数",
        "generated_depth": "最大生成深度",
        "expanded_depth": "最大展開深度",
        "depth_limit_hit": "深さ上限で打ち切った非終局ノードがあるか",
        "start": "探索の開始時刻",
        "deadline": "時間上限の期限（空なら無し）"
      },
      "副作用": "探索中のみ内部状態を変更する。根の状態は変更しない"
    }
    */
    class Searcher {
      public:
        /*
        {
          "責務": { "Searcher": "根の状態と関数・上限を受け取り、探索の作業状態を作る" },
          "引数": {
            "root": "根の状態",
            "callbacks": "外部の関数",
            "options": "探索の上限"
          },
          "副作用": "開始時刻を記録し、期限を計算する（時間上限がある場合）"
        }
        */
        Searcher(const State& root, const CallbacksType& callbacks, const Options& options)
            : root_(root), callbacks_(callbacks), options_(options), start_(std::chrono::steady_clock::now()) {
            if (options_.time_limit.has_value())
                deadline_ = start_ + *options_.time_limit;
        }

        /*
        {
          "責務": { "run": "根の子を作り、停止条件まで葉を展開して最善手を返す" },
          "処理": [
            "根の合法手が無ければ空の結果を返す",
            "根の子を作り、各木の優先キューに入れる",
            "停止条件を確認しながら、値の最大の木の葉を展開する",
            "根の子の最大値の手を返す"
          ],
          "引数": {},
          "戻り値": { "outcome": "探索の結果" },
          "副作用": "内部の木を作り直す"
        }
        */
        [[nodiscard]] OutcomeType run() {
            root_moves_ = callbacks_.legal_moves(root_);
            OutcomeType outcome{};
            if (root_moves_.empty()) {
                outcome.stop = StopReason::Exhausted;
                outcome.elapsed = elapsed();
                return outcome;
            }
            build_root_children();

            StopReason stop = StopReason::Exhausted;
            while (true) {
                if (options_.cancel != nullptr && options_.cancel->load()) {
                    stop = StopReason::Cancelled;
                    break;
                }
                if (deadline_.has_value() && std::chrono::steady_clock::now() >= *deadline_) {
                    stop = StopReason::Deadline;
                    break;
                }
                // 展開できる葉が無ければ、予算を使い切っていても読み切りとして扱う
                if (open_total_ == 0) {
                    stop = drained_reason();
                    break;
                }
                if (expansions_ >= options_.expansion_budget) {
                    stop = StopReason::NodeBudget;
                    break;
                }
                const std::size_t tree_index = choose_tree();
                if (tree_index == kNoNode) {
                    stop = drained_reason();
                    break;
                }
                const std::size_t leaf = select_leaf(trees_[tree_index]);
                if (leaf == kNoNode) {
                    trees_[tree_index].exhausted = true;
                    continue;
                }
                expand(leaf, tree_index);
                ++expansions_;
            }

            std::size_t best = 0;
            for (std::size_t i = 1; i < trees_.size(); ++i) {
                if (nodes_[trees_[i].root_child].value > nodes_[trees_[best].root_child].value)
                    best = i;
            }
            outcome.best_move = root_moves_[best];
            outcome.value = nodes_[trees_[best].root_child].value;
            outcome.expansions = expansions_;
            outcome.nodes_created = nodes_.size();
            outcome.evaluated_nodes = evaluated_;
            outcome.generated_depth = generated_depth_;
            outcome.expanded_depth = expanded_depth_;
            outcome.completed_depth = completed_depth();
            outcome.elapsed = elapsed();
            outcome.stop = stop;
            return outcome;
        }

      private:
        /*
        {
          "責務": { "is_root_side_to_move": "ノードの手番が根側かを判定する" },
          "処理": ["深さが偶数なら根側、奇数なら相手側"],
          "引数": { "depth": "根からの手数" },
          "戻り値": { "root_side": "根側が手番なら true" }
        }
        */
        [[nodiscard]] static bool is_root_side(int depth) {
            return depth % 2 == 0;
        }

        /*
        {
          "責務": { "to_root_view": "手番側の視点の値を根視点へ変換する" },
          "処理": ["根側が手番ならそのまま、相手側なら符号を反転する"],
          "引数": {
            "depth": "値を持つノードの深さ",
            "mover_value": "手番側の視点の値"
          },
          "戻り値": { "root_value": "根視点の値" }
        }
        */
        [[nodiscard]] static double to_root_view(int depth, double mover_value) {
            return is_root_side(depth) ? mover_value : -mover_value;
        }

        /*
        {
          "責務": { "elapsed": "探索開始からの経過時間を返す" },
          "処理": ["現在時刻と開始時刻の差をマイクロ秒にする"],
          "引数": {},
          "戻り値": { "elapsed": "経過時間" }
        }
        */
        [[nodiscard]] std::chrono::microseconds elapsed() const {
            return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start_);
        }

        /*
        {
          "責務": { "drained_reason": "展開できる葉が無くなった時の停止理由を選ぶ" },
          "処理": ["深さ上限で打ち切った非終局ノードがあれば DepthLimit、無ければ Exhausted"],
          "引数": {},
          "戻り値": { "reason": "停止理由" }
        }
        */
        [[nodiscard]] StopReason drained_reason() const {
            return depth_limit_hit_ ? StopReason::DepthLimit : StopReason::Exhausted;
        }

        /*
        {
          "責務": { "completed_depth": "全ての手順を読み終えた深さ（完全探索深度）を返す" },
          "処理": [
            "展開可能な未展開ノードがある最も浅い深さを返す（そこまでの全ノードは生成済み）",
            "無ければ最大生成深度を返す"
          ],
          "引数": {},
          "戻り値": { "depth": "完全探索深度" }
        }
        */
        [[nodiscard]] int completed_depth() const {
            for (std::size_t depth = 0; depth < open_counts_.size(); ++depth) {
                if (open_counts_[depth] > 0)
                    return static_cast<int>(depth);
            }
            return generated_depth_;
        }

        /*
        {
          "責務": { "path_to": "根から指定ノードまでの局面列を作る" },
          "処理": ["根の状態を先頭に、親をたどって各ノードの状態を並べる"],
          "引数": { "index": "終点のノード添字" },
          "戻り値": { "path": "根から終点までの局面列（path[0] は根）" }
        }
        */
        [[nodiscard]] std::vector<State> path_to(std::size_t index) const {
            std::vector<State> reversed;
            for (std::size_t current = index; current != kNoNode; current = nodes_[current].parent)
                reversed.push_back(nodes_[current].state);
            std::vector<State> path;
            path.reserve(reversed.size() + 1);
            path.push_back(root_);
            path.insert(path.end(), reversed.rbegin(), reversed.rend());
            return path;
        }

        /*
        {
          "責務": { "make_node": "親の下に子ノードを作り、終局と静的評価を求める" },
          "処理": [
            "局面を遷移させ、経路で終局を判定する",
            "終局なら終局の値、深さ上限なら静的評価を値にして展開不可にする",
            "それ以外は静的評価を値にし、展開可能にする"
          ],
          "引数": {
            "parent": "親ノードの添字（根の子は空）",
            "state": "子の局面",
            "depth": "子の深さ",
            "path": "根から子までの局面列"
          },
          "戻り値": { "index": "作成したノードの添字" },
          "副作用": "ノード一覧に追加し、評価回数・生成深度・未展開数を更新する"
        }
        */
        std::size_t make_node(std::size_t parent, const State& state, int depth, const std::vector<State>& path) {
            Node node;
            node.state = state;
            node.parent = parent;
            node.depth = depth;
            node.terminal = callbacks_.terminal(path);
            if (node.terminal.has_value()) {
                node.closed = true;
                node.value = to_root_view(depth, terminal_mover_value(depth, *node.terminal));
            } else {
                node.closed = depth >= options_.max_depth;
                node.value = to_root_view(depth, callbacks_.evaluate(state));
                ++evaluated_;
                depth_limit_hit_ = depth_limit_hit_ || node.closed;
            }
            generated_depth_ = std::max(generated_depth_, depth);
            if (!node.closed) {
                if (open_counts_.size() <= static_cast<std::size_t>(depth))
                    open_counts_.resize(static_cast<std::size_t>(depth) + 1, 0);
                ++open_counts_[static_cast<std::size_t>(depth)];
                ++open_total_;
            }
            nodes_.push_back(std::move(node));
            return nodes_.size() - 1;
        }

        /*
        {
          "責務": { "terminal_mover_value": "終局の結果を、手番側の視点の値にする（早い勝ちを優先する）" },
          "処理": ["勝ちは基準点から深さを引いた値、負けはその符号反転、引き分けは0とする"],
          "引数": {
            "depth": "終局したノードの深さ",
            "result": "手番側の視点の終局結果"
          },
          "戻り値": { "value": "手番側の視点の値" }
        }
        */
        [[nodiscard]] static double terminal_mover_value(int depth, TerminalResult result) {
            const double magnitude = kTerminalScore - static_cast<double>(depth);
            switch (result) {
            case TerminalResult::Win:
                return magnitude;
            case TerminalResult::Loss:
                return -magnitude;
            case TerminalResult::Draw:
                return 0.0;
            }
            return 0.0;
        }

        /*
        {
          "責務": { "build_root_children": "根の合法手ごとに子ノードを作り、各木の優先キューに入れる" },
          "処理": [
            "根の合法手の順に子を作る（開始時の合法 fallback になる）",
            "終局していない子は優先キューに入れる"
          ],
          "引数": {},
          "戻り値": {},
          "副作用": "ノードと木を作る"
        }
        */
        void build_root_children() {
            trees_.reserve(root_moves_.size());
            for (const auto& move : root_moves_) {
                const State state = callbacks_.apply(root_, move);
                const std::vector<State> path{root_, state};
                const std::size_t index = make_node(kNoNode, state, 1, path);
                Tree tree;
                tree.root_child = index;
                trees_.push_back(std::move(tree));
                if (!nodes_[index].closed)
                    push_entry(trees_.size() - 1, index);
            }
        }

        /*
        {
          "責務": { "push_entry": "展開可能な葉を、その木の優先キューに入れる" },
          "処理": ["作成順の番号と現在の版を付けて、木の優先キューへ入れる"],
          "引数": {
            "tree_index": "木の添字",
            "node": "葉の添字"
          },
          "戻り値": {},
          "副作用": "優先キューの要素を増やす"
        }
        */
        void push_entry(std::size_t tree_index, std::size_t node) {
            Entry entry;
            entry.depth = nodes_[node].depth;
            entry.seq = seq_++;
            entry.node = node;
            entry.version = nodes_[node].version;
            trees_[tree_index].queue.push(entry);
        }

        /*
        {
          "責務": { "is_valid_entry": "優先キューの要素が、今も展開候補として有効かを判定する" },
          "処理": ["未展開・非終局・深さ上限未満で、版が一致するかを確かめる"],
          "引数": { "entry": "判定する要素" },
          "戻り値": { "valid": "有効なら true（古い版や展開済みは false）" }
        }
        */
        [[nodiscard]] bool is_valid_entry(const Entry& entry) const {
            const Node& node = nodes_[entry.node];
            return !node.expanded && !node.closed && node.version == entry.version;
        }

        /*
        {
          "責務": { "choose_tree": "根の子の値が最大の、まだ展開できる木を選ぶ" },
          "処理": ["展開できない木を除き、根視点の値が最大の木を選ぶ（同点は先の手）"],
          "引数": {},
          "戻り値": { "index": "選んだ木の添字。無ければ空" },
          "副作用": "なし"
        }
        */
        [[nodiscard]] std::size_t choose_tree() const {
            std::size_t best = kNoNode;
            for (std::size_t i = 0; i < trees_.size(); ++i) {
                if (trees_[i].exhausted)
                    continue;
                if (best == kNoNode || nodes_[trees_[i].root_child].value > nodes_[trees_[best].root_child].value)
                    best = i;
            }
            return best;
        }

        /*
        {
          "責務": { "select_leaf": "木の best path 上の展開可能な葉を求め、無ければ優先キューから取る" },
          "処理": [
            "根の子から、手番側が選ぶ子（根側は最大、相手側は最小、同点は先の子）をたどる",
            "未展開で展開可能な葉に着いたらそれを返す",
            "着かない時は優先キューから有効な要素を取り出す"
          ],
          "引数": { "tree": "探索する木" },
          "戻り値": { "leaf": "展開する葉の添字。無ければ空" },
          "副作用": "古い優先キューの要素を捨てる"
        }
        */
        [[nodiscard]] std::size_t select_leaf(Tree& tree) {
            std::size_t current = tree.root_child;
            while (nodes_[current].expanded) {
                const bool maximize = is_root_side(nodes_[current].depth);
                const auto& children = nodes_[current].children;
                std::size_t chosen = children.front();
                for (std::size_t child : children) {
                    const double child_value = nodes_[child].value;
                    const double chosen_value = nodes_[chosen].value;
                    if (maximize ? child_value > chosen_value : child_value < chosen_value)
                        chosen = child;
                }
                current = chosen;
            }
            if (!nodes_[current].closed)
                return current;

            while (!tree.queue.empty()) {
                const Entry entry = tree.queue.top();
                tree.queue.pop();
                if (is_valid_entry(entry))
                    return entry.node;
            }
            return kNoNode;
        }

        /*
        {
          "責務": { "expand": "葉の子を全て作り、値を祖先へ伝播する" },
          "処理": [
            "合法手が無ければ葉を展開不可にして終える",
            "各合法手の子を作り、展開可能な子を優先キューに入れる",
            "葉の値を子の min または max にし、祖先へ同じ規則で伝播する"
          ],
          "引数": {
            "leaf": "展開する葉の添字",
            "tree_index": "葉の属する木の添字"
          },
          "戻り値": {},
          "副作用": "ノードと優先キューを増やし、祖先の値と未展開数・展開深度を更新する"
        }
        */
        void expand(std::size_t leaf, std::size_t tree_index) {
            const State state = nodes_[leaf].state;
            const int depth = nodes_[leaf].depth;
            const std::vector<Move> moves = callbacks_.legal_moves(state);
            // 展開できてもできなくても、この葉は未展開の候補ではなくなる
            --open_counts_[static_cast<std::size_t>(depth)];
            --open_total_;
            if (moves.empty()) {
                nodes_[leaf].closed = true;
                return;
            }
            nodes_[leaf].expanded = true;
            expanded_depth_ = std::max(expanded_depth_, depth);
            ++nodes_[leaf].version;

            std::vector<std::size_t> children;
            children.reserve(moves.size());
            for (const auto& move : moves) {
                const State child_state = callbacks_.apply(state, move);
                const std::vector<State> path = [&] {
                    std::vector<State> built = path_to(leaf);
                    built.push_back(child_state);
                    return built;
                }();
                const std::size_t child = make_node(leaf, child_state, depth + 1, path);
                children.push_back(child);
                if (!nodes_[child].closed)
                    push_entry(tree_index, child);
            }
            nodes_[leaf].children = std::move(children);

            for (std::size_t current = leaf; current != kNoNode; current = nodes_[current].parent) {
                if (nodes_[current].expanded)
                    nodes_[current].value = backup(current);
            }
        }

        /*
        {
          "責務": { "backup": "展開済みノードの値を子の min または max から求める" },
          "処理": ["根側が手番なら子の最大値、相手側なら最小値を返す"],
          "引数": { "index": "値を求めるノードの添字" },
          "戻り値": { "value": "根視点の値" }
        }
        */
        [[nodiscard]] double backup(std::size_t index) const {
            const auto& children = nodes_[index].children;
            const bool maximize = is_root_side(nodes_[index].depth);
            double value = nodes_[children.front()].value;
            for (std::size_t child : children) {
                const double candidate = nodes_[child].value;
                if (maximize ? candidate > value : candidate < value)
                    value = candidate;
            }
            return value;
        }

        const State& root_;
        const CallbacksType& callbacks_;
        const Options& options_;
        std::vector<Node> nodes_{};
        std::vector<Tree> trees_{};
        std::vector<Move> root_moves_{};
        std::uint64_t seq_ = 0;
        std::uint64_t expansions_ = 0;
        std::vector<std::uint64_t> open_counts_{};
        std::uint64_t open_total_ = 0;
        std::uint64_t evaluated_ = 0;
        int generated_depth_ = 0;
        int expanded_depth_ = 0;
        bool depth_limit_hit_ = false;
        std::chrono::steady_clock::time_point start_{};
        std::optional<std::chrono::steady_clock::time_point> deadline_{};
    };
};

} // namespace kadoka::pure_best_first
