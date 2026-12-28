#pragma once

/* {"責務": "PN 探索の参照実装（ProofSearch）を提供する。木構造で pn/dn を更新し、手数上限と探索回数の予算を守り、途中で中断しても同じ探索を再開できる。結果は確定ではなく、独立 checker（confirm）が通るまで勝敗確定扱いしない", "依存": ["kadoka/proof_number/proof_number.hpp", "kadoka/proof_number/proposition.hpp", "kadoka/proof_number/proof_checker.hpp"], "契約": {"Game": "proof_checker.hpp の契約と同じ。加えて、合法手が無い相手番は終局として terminal() が返す"}, "補足": ["初期版は木構造で、局面の共有（transposition DAG）は行わない", "NN 推定や深さ打切りの値で節点を証明済みにしない"]} */

#include "kadoka/proof_number/proof_checker.hpp"
#include "kadoka/proof_number/proof_number.hpp"
#include "kadoka/proof_number/proposition.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::proof_number {

/* {"責務": "SearchResult: 探索の途中または完了時点の結果を表す。status が Proven でも、それは検証前の候補である", "フィールド": {"status": "根の確定状態", "numbers": "根の pn/dn", "expansions": "これまでの探索回数（節点展開の回数）"}} */
struct SearchResult {
    ProofStatus status = ProofStatus::Unknown;
    ProofNumbers numbers;
    std::uint64_t expansions = 0;
};

/* {"責務": "ProofSearch: 1つの命題について、根の局面から木構造の PN 探索を行う。探索は pn/dn の更新を統計的な値と分離し、証明証跡は独立 checker で検証する", "フィールド": {"game_": "審判（参照）", "root_": "証明の根の局面", "spec_": "証明対象の命題", "nodes_": "探索木の節点列。0 が根", "total_expansions_": "これまでの探索回数"}, "補足": ["run を繰り返し呼ぶと、中断した位置から続けて探索する"]} */
template <typename Game> class ProofSearch {
  public:
    using State = typename Game::State;
    using Move = typename Game::Move;
    using Certificate = CertificateNode<Move>;

    /* {"責務": "ProofSearch: 命題を固定して探索を準備する。根の節点を作る", "処理": ["1: 量化が強制勝利で、対象側が根側であることを確認する", "2: 根の節点を作る"], "引数": {"game": "審判（寿命は呼び出し側が保証する）", "root": "根の局面", "spec": "命題（手数上限を含む）"}, "戻り値": {}, "副作用": "根の節点を作る", "エラー": {"std::invalid_argument": "未対応の量化、または対象側が根側でない場合（後続の量化は未対応）"}} */
    ProofSearch(const Game& game, State root, PropositionSpec spec)
        : game_(game), root_(std::move(root)), spec_(std::move(spec)) {
        if (spec_.quantifier != Quantifier::ForcedWin)
            throw std::invalid_argument("未対応の量化です。現時点では強制勝利のみ対応します");
        if (spec_.target_side != Side::Root)
            throw std::invalid_argument("強制勝利の対象側は根側である必要があります");
        nodes_.push_back(make_node(root_, 0, std::nullopt));
    }

    /* {"責務": "run: 探索回数の予算まで探索を進める。根が確定すれば止める", "処理": ["1: 根が未確定で予算が残る間、1回ずつ節点を展開する", "2: 結果を返す"], "引数": {"expansion_budget": "今回の呼び出しで行う探索回数の上限"}, "戻り値": {"result": "探索結果"}, "副作用": "探索木を更新する", "エラー": {"std::logic_error": "未確定の節点に選べる候補が無い場合（内部の不変条件の破れ）"}} */
    SearchResult run(std::uint64_t expansion_budget) {
        std::uint64_t used = 0;
        while (status_of(nodes_[0].numbers) == ProofStatus::Unknown && used < expansion_budget) {
            expand_once();
            ++used;
        }
        total_expansions_ += used;
        return result();
    }

    /* {"責務": "result: 現在の根の結果を返す", "処理": ["1: 根の pn/dn から状態を求める"], "引数": {}, "戻り値": {"result": "探索結果"}, "副作用": "なし", "エラー": "なし"} */
    SearchResult result() const {
        SearchResult out;
        out.numbers = nodes_[0].numbers;
        out.status = status_of(out.numbers);
        out.expansions = total_expansions_;
        return out;
    }

    /* {"責務": "build_certificate: 証明済みの根から証明証跡を作る。根側は証明済みの子を1つ選び、相手側は全合法手の応答が証明済みの時だけ作る", "処理": ["1: 根が証明済みか調べる", "2: 木を根から再帰的に辿り、証跡を組み立てる"], "引数": {}, "戻り値": {"certificate": "証明証跡。証明済みでない、または証跡が組めない場合は空"}, "副作用": "なし", "エラー": "なし"} */
    std::optional<Certificate> build_certificate() const {
        if (status_of(nodes_[0].numbers) != ProofStatus::Proven)
            return std::nullopt;
        return build(0);
    }

    /* {"責務": "confirm: 証明証跡を作り、独立 checker で再検証する。通った時だけ証明を確定とみなす", "処理": ["1: 証明証跡を作る。作れなければ失敗とする", "2: 根の局面から check_certificate で再検証する"], "引数": {}, "戻り値": {"result": "判定結果。ok の時だけ勝敗確定として扱ってよい"}, "副作用": "なし", "エラー": "検査失敗は CheckResult.ok=false で返す"} */
    CheckResult confirm() const {
        const auto certificate = build_certificate();
        if (!certificate.has_value())
            return CheckResult{false, "証明済みでないため証明証跡を作れません"};
        return check_certificate(game_, root_, *certificate, spec_.horizon_plies);
    }

  private:
    /* {"責務": "Node: 探索木の1節点。局面、手数、手番、終局、未展開手、子、pn/dn を持つ", "フィールド": {"fixed": "終局または手数切れで値が固定され、更新しない節点かどうか", "unexpanded": "まだ展開していない合法手"}} */
    struct Node {
        State state;
        std::uint32_t depth = 0;
        bool root_to_move = true;
        std::optional<Outcome> terminal;
        bool fixed = false;
        std::optional<Move> move;
        std::vector<Move> unexpanded;
        std::vector<std::size_t> children;
        ProofNumbers numbers;
    };

    /* {"責務": "Choice: 次に展開する候補。既存の子へ降りるか、未展開の手を新しく展開するかを表す", "フィールド": {"is_new": "未展開の手を展開する場合 true", "index": "children または unexpanded の添字"}} */
    struct Choice {
        bool is_new = false;
        std::size_t index = 0;
    };

    /* {"責務": "terminal_numbers: 終局の結果から根の視点の pn/dn を求める。根側勝利だけを証明とし、引分と敗北は強制勝利の反証とする", "処理": ["1: 根側勝利なら pn=0, dn=kInfinity とする", "2: それ以外は pn=kInfinity, dn=0 とする"], "引数": {"outcome": "終局の結果"}, "戻り値": {"numbers": "証明数と反証数"}, "副作用": "なし", "エラー": "なし"} */
    static ProofNumbers terminal_numbers(Outcome outcome) {
        if (outcome == Outcome::RootWin)
            return ProofNumbers{0, kInfinity};
        return ProofNumbers{kInfinity, 0};
    }

    /* {"責務": "node_type: 節点の手番を更新則の型に変換する", "処理": ["1: 根側の手番なら OR、相手側なら AND とする"], "引数": {"node": "節点"}, "戻り値": {"type": "節点の型"}, "副作用": "なし", "エラー": "なし"} */
    static NodeType node_type(const Node& node) {
        return node.root_to_move ? NodeType::Or : NodeType::And;
    }

    /* {"責務": "make_node: 局面から節点を作る。終局と手数切れは値を固定し、それ以外は未展開手を持つ", "処理": ["1: 手番と終局を判定する", "2: 終局なら結果から pn/dn を固定する", "3: 手数上限に達していれば、勝ちが証明されなかったものとして dn=0 に固定する", "4: それ以外は合法手を未展開として pn/dn を更新則で求める"], "引数": {"state": "局面", "depth": "根からの手数", "move": "親から見た着手（根は空）"}, "戻り値": {"node": "作った節点"}, "副作用": "なし", "エラー": "なし"} */
    Node make_node(const State& state, std::uint32_t depth, std::optional<Move> move) const {
        Node node;
        node.state = state;
        node.depth = depth;
        node.move = std::move(move);
        node.root_to_move = game_.root_to_move(state);
        node.terminal = game_.terminal(state);
        if (node.terminal.has_value()) {
            node.fixed = true;
            node.numbers = terminal_numbers(*node.terminal);
        } else if (spec_.horizon_plies.has_value() && depth >= *spec_.horizon_plies) {
            // 期限付き命題では、期限内に勝ちを示せなかったことだけを反証とする
            node.fixed = true;
            node.numbers = ProofNumbers{kInfinity, 0};
        } else {
            node.unexpanded = game_.legal_moves(state);
            const std::vector<ProofNumbers> none;
            node.numbers = update(node_type(node), none, node.unexpanded.size());
        }
        return node;
    }

    /* {"責務": "select: 節点で次に進む候補を選ぶ。未確定の候補の中から、OR は pn の最小、AND は dn の最小を選ぶ", "処理": ["1: 未確定の既存の子の中から、手番に応じた値の最小を選ぶ", "2: 未展開手は pn=1, dn=1 として扱い、既存の子の値が 1 以下なら既存の子を優先する", "3: 既存の子が選べず未展開手があれば、その先頭を展開する"], "引数": {"index": "節点の添字"}, "戻り値": {"choice": "選んだ候補"}, "副作用": "なし", "エラー": {"std::logic_error": "未確定の節点に候補が無い場合"}} */
    Choice select(std::size_t index) const {
        const Node& node = nodes_[index];
        const bool or_node = node.root_to_move;
        std::optional<std::size_t> best;
        std::uint32_t best_value = kInfinity;
        for (std::size_t i = 0; i < node.children.size(); ++i) {
            const ProofNumbers& child = nodes_[node.children[i]].numbers;
            if (status_of(child) != ProofStatus::Unknown)
                continue;
            const std::uint32_t value = or_node ? child.pn : child.dn;
            if (!best.has_value() || value < best_value) {
                best = i;
                best_value = value;
            }
        }
        // 未展開手の既定値は 1 なので、既存の子の値が 1 以下なら既存の子へ降りる
        if (best.has_value() && (node.unexpanded.empty() || best_value <= 1))
            return Choice{false, *best};
        if (!node.unexpanded.empty())
            return Choice{true, 0};
        throw std::logic_error("未確定の節点に選べる候補がありません");
    }

    /* {"責務": "expand_once: 根から候補を辿り、1つの未展開手を展開して pn/dn を根へ向けて更新する", "処理": ["1: 根から select で候補を辿り、未展開手に達するまで降りる", "2: 未展開手を1つ取り出して子の節点を作る", "3: 辿った経路を末端から順に update で更新する（固定節点は除く）"], "引数": {}, "戻り値": {}, "副作用": "探索木を変更する", "エラー": {"std::logic_error": "select の不変条件が破れた場合"}} */
    void expand_once() {
        std::vector<std::size_t> path;
        std::size_t current = 0;
        while (true) {
            path.push_back(current);
            const Choice choice = select(current);
            if (!choice.is_new) {
                current = nodes_[current].children[choice.index];
                continue;
            }
            Node& parent = nodes_[current];
            const Move move = parent.unexpanded[choice.index];
            parent.unexpanded.erase(parent.unexpanded.begin() + static_cast<std::ptrdiff_t>(choice.index));
            const State child_state = game_.apply(parent.state, move);
            const std::uint32_t child_depth = parent.depth + 1;
            nodes_.push_back(make_node(child_state, child_depth, move));
            const std::size_t child = nodes_.size() - 1;
            // 参照は push_back で無効になるため、添字で親を更新する
            nodes_[current].children.push_back(child);
            path.push_back(child);
            break;
        }

        // 末端から根へ向けて、固定されていない節点だけ更新則で再計算する
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            Node& node = nodes_[*it];
            if (node.fixed)
                continue;
            std::vector<ProofNumbers> child_numbers;
            child_numbers.reserve(node.children.size());
            for (const std::size_t c : node.children)
                child_numbers.push_back(nodes_[c].numbers);
            node.numbers = update(node_type(node), child_numbers, node.unexpanded.size());
        }
    }

    /* {"責務": "build: 節点の証明証跡を再帰的に組み立てる。根側は証明済みの子を1つ、相手側は全合法手の応答を必要とする", "処理": ["1: 終局の節点は葉として返す", "2: 根側の手番なら証明済みの子を1つ選んで再帰する", "3: 相手側の手番なら未展開手が無く、全ての子が証明済みである時だけ再帰する"], "引数": {"index": "節点の添字"}, "戻り値": {"certificate": "証跡。組めなければ空"}, "副作用": "なし", "エラー": "なし"} */
    std::optional<Certificate> build(std::size_t index) const {
        const Node& node = nodes_[index];
        Certificate out;
        out.move = node.move;
        if (node.terminal.has_value())
            return out;
        if (node.root_to_move) {
            for (const std::size_t c : node.children) {
                if (status_of(nodes_[c].numbers) != ProofStatus::Proven)
                    continue;
                auto sub = build(c);
                if (!sub.has_value())
                    return std::nullopt;
                out.children.push_back(*sub);
                return out;
            }
            return std::nullopt;
        }
        // 未展開の応答が残る相手側は、全応答を確認していないため証明にできない
        if (!node.unexpanded.empty())
            return std::nullopt;
        for (const std::size_t c : node.children) {
            if (status_of(nodes_[c].numbers) != ProofStatus::Proven)
                return std::nullopt;
            auto sub = build(c);
            if (!sub.has_value())
                return std::nullopt;
            out.children.push_back(*sub);
        }
        return out;
    }

    const Game& game_;
    State root_;
    PropositionSpec spec_;
    std::vector<Node> nodes_;
    std::uint64_t total_expansions_ = 0;
};

} // namespace kadoka::proof_number
