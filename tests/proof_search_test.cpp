#include "kadoka/proof_number/proof_checker.hpp"
#include "kadoka/proof_number/proof_search.hpp"
#include "kadoka/proof_number/proposition.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::proof_number::can_resume;
using kadoka::proof_number::CertificateNode;
using kadoka::proof_number::check_certificate;
using kadoka::proof_number::kInfinity;
using kadoka::proof_number::NodeKey;
using kadoka::proof_number::Outcome;
using kadoka::proof_number::ProofCache;
using kadoka::proof_number::ProofNumbers;
using kadoka::proof_number::ProofSearch;
using kadoka::proof_number::ProofStatus;
using kadoka::proof_number::ProofWorkRecord;
using kadoka::proof_number::proposition_key;
using kadoka::proof_number::PropositionSpec;
using kadoka::proof_number::Quantifier;
using kadoka::proof_number::Side;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "TreeGame: 明示的な木の審判。節点番号を局面とし、子の節点番号を着手とする。手番は深さの偶奇で決まる", "フィールド": {"nodes": "節点の列", "Node.children": "子の節点番号", "Node.outcome": "終局の結果（根側視点）。葉だけが持つ", "Node.depth": "根からの深さ"}} */
struct TreeGame {
    using State = int;
    using Move = int;

    struct Node {
        std::vector<int> children;
        std::optional<Outcome> outcome;
        int depth = 0;
    };

    std::vector<Node> nodes;

    /* {"責務": "legal_moves: 局面の合法手（子の節点）を返す", "処理": ["1: 子の一覧を返す"], "引数": {"state": "局面"}, "戻り値": {"moves": "合法手"}, "副作用": "なし", "エラー": "なし"} */
    std::vector<Move> legal_moves(const State& state) const {
        return nodes[static_cast<std::size_t>(state)].children;
    }

    /* {"責務": "apply: 着手を適用する。着手は子の節点番号そのもの", "処理": ["1: 着手を新しい局面として返す"], "引数": {"state": "局面", "move": "着手"}, "戻り値": {"state": "次の局面"}, "副作用": "なし", "エラー": "なし"} */
    State apply(const State& /*state*/, const Move& move) const {
        return move;
    }

    /* {"責務": "terminal: 葉の終局結果を返す", "処理": ["1: 節点の終局を返す"], "引数": {"state": "局面"}, "戻り値": {"outcome": "終局の結果。非終局なら空"}, "副作用": "なし", "エラー": "なし"} */
    std::optional<Outcome> terminal(const State& state) const {
        return nodes[static_cast<std::size_t>(state)].outcome;
    }

    /* {"責務": "root_to_move: 根側の手番かを深さの偶奇で判定する", "処理": ["1: 深さが偶数なら根側とする"], "引数": {"state": "局面"}, "戻り値": {"root": "根側の手番なら true"}, "副作用": "なし", "エラー": "なし"} */
    bool root_to_move(const State& state) const {
        return nodes[static_cast<std::size_t>(state)].depth % 2 == 0;
    }
};

/* {"責務": "add_node: 木に節点を追加し、その番号を返す", "処理": ["1: 深さと終局を持つ節点を末尾に追加する"], "引数": {"game": "木", "depth": "深さ", "outcome": "葉の終局結果。葉でなければ空"}, "戻り値": {"id": "追加した節点番号"}, "副作用": "木を変更する", "エラー": "なし"} */
int add_node(TreeGame& game, int depth, std::optional<Outcome> outcome) {
    game.nodes.push_back(TreeGame::Node{{}, outcome, depth});
    return static_cast<int>(game.nodes.size() - 1);
}

/* {"責務": "link: 親に子を追加する", "処理": ["1: 親の子の一覧へ追加する"], "引数": {"game": "木", "parent": "親", "child": "子"}, "戻り値": {}, "副作用": "木を変更する", "エラー": "なし"} */
void link(TreeGame& game, int parent, int child) {
    game.nodes[static_cast<std::size_t>(parent)].children.push_back(child);
}

/* {"責務": "next_random: 決定的な擬似乱数を返す（線形合同法）", "処理": ["1: 状態を更新し上位ビットを返す"], "引数": {"rng": "乱数の状態"}, "戻り値": {"value": "乱数"}, "副作用": "rng を更新する", "エラー": "なし"} */
std::uint32_t next_random(std::uint32_t& rng) {
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

/* {"責務": "build_random: 決定的な乱数で、深さ上限までの木を作る", "処理": ["1: 上限か乱数で葉にし、結果を割り当てる", "2: 葉でなければ1から3の子を作る"], "引数": {"game": "木", "depth": "深さ", "max_depth": "深さ上限", "rng": "乱数の状態"}, "戻り値": {"id": "作った節点番号"}, "副作用": "木と乱数を変更する", "エラー": "なし"} */
int build_random(TreeGame& game, int depth, int max_depth, std::uint32_t& rng) {
    const int id = add_node(game, depth, std::nullopt);
    if (depth == max_depth || next_random(rng) % 4 == 0) {
        game.nodes[static_cast<std::size_t>(id)].outcome = static_cast<Outcome>(next_random(rng) % 3);
        return id;
    }
    const int branches = 1 + static_cast<int>(next_random(rng) % 3);
    for (int i = 0; i < branches; ++i) {
        const int child = build_random(game, depth + 1, max_depth, rng);
        link(game, id, child);
    }
    return id;
}

/* {"責務": "brute_win: 木を全探索し、根側が強制勝利するかを求める（照合用の正解）", "処理": ["1: 終局なら根側勝利かを返す", "2: 根側の手番なら子の1つでも勝つか、相手側なら全ての子が勝つかを調べる"], "引数": {"game": "木", "state": "局面"}, "戻り値": {"win": "根側が強制勝利すれば true"}, "副作用": "なし", "エラー": "なし"} */
bool brute_win(const TreeGame& game, int state) {
    const auto outcome = game.terminal(state);
    if (outcome.has_value())
        return *outcome == Outcome::RootWin;
    const auto moves = game.legal_moves(state);
    if (game.root_to_move(state)) {
        return std::any_of(moves.begin(), moves.end(), [&](int m) { return brute_win(game, m); });
    }
    return std::all_of(moves.begin(), moves.end(), [&](int m) { return brute_win(game, m); });
}

/* {"責務": "forced_win_spec: 強制勝利の命題を作る", "処理": ["1: 根側を対象とする強制勝利の命題を返す"], "引数": {"horizon": "手数上限。無ければ空"}, "戻り値": {"spec": "命題"}, "副作用": "なし", "エラー": "なし"} */
PropositionSpec forced_win_spec(std::optional<std::uint32_t> horizon) {
    PropositionSpec spec;
    spec.predicate_id = "forced_win";
    spec.target_side = Side::Root;
    spec.quantifier = Quantifier::ForcedWin;
    spec.horizon_plies = horizon;
    spec.ruleset_id = "test-rules-1";
    spec.history_context = "repetition-draw";
    spec.terminal_semantics = "root-view";
    return spec;
}

/* {"責務": "RepetitionGame: 千日手を引き分けとする審判。同じ局面が履歴に現れた時点で Draw とし、局面 3 を根側勝利とする。局面は履歴も含む", "フィールド": {"edges": "局面ごとの次の局面の一覧"}} */
struct RepetitionGame {
    struct State {
        int position = 0;
        std::vector<int> history;
    };
    using Move = int;

    std::vector<std::vector<int>> edges;

    /* {"責務": "legal_moves: 局面の次の局面を合法手として返す", "処理": ["1: 局面の辺を返す"], "引数": {"state": "局面"}, "戻り値": {"moves": "合法手"}, "副作用": "なし", "エラー": "なし"} */
    std::vector<Move> legal_moves(const State& state) const {
        return edges[static_cast<std::size_t>(state.position)];
    }

    /* {"責務": "apply: 次の局面へ進め、履歴に現在の局面を加える", "処理": ["1: 履歴に現在の局面を追加する", "2: 次の局面を返す"], "引数": {"state": "局面", "move": "次の局面"}, "戻り値": {"state": "次の局面"}, "副作用": "なし", "エラー": "なし"} */
    State apply(const State& state, const Move& move) const {
        State next{move, state.history};
        next.history.push_back(state.position);
        return next;
    }

    /* {"責務": "terminal: 千日手は引き分け、局面 3 は根側勝利とする", "処理": ["1: 履歴に同じ局面があれば Draw とする", "2: 局面 3 なら RootWin とする"], "引数": {"state": "局面"}, "戻り値": {"outcome": "終局の結果。非終局なら空"}, "副作用": "なし", "エラー": "なし"} */
    std::optional<Outcome> terminal(const State& state) const {
        if (std::find(state.history.begin(), state.history.end(), state.position) != state.history.end())
            return Outcome::Draw;
        if (state.position == 3)
            return Outcome::RootWin;
        return std::nullopt;
    }

    /* {"責務": "root_to_move: 履歴の長さの偶奇で根側の手番を判定する", "処理": ["1: 履歴が偶数なら根側とする"], "引数": {"state": "局面"}, "戻り値": {"root": "根側の手番なら true"}, "副作用": "なし", "エラー": "なし"} */
    bool root_to_move(const State& state) const {
        return state.history.size() % 2 == 0;
    }
};

/* {"責務": "test_or_one_win: 根側の選択肢の1つが勝ちなら証明され、証跡は独立 checker で通ることを確認する", "処理": ["1: 勝ちの葉と負けの葉を持つ木を作る", "2: 探索して証明済みになることを確認する", "3: 証跡が検証を通ることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_or_one_win() {
    TreeGame game;
    const int root = add_node(game, 0, std::nullopt);
    const int lose = add_node(game, 1, Outcome::RootLoss);
    const int win = add_node(game, 1, Outcome::RootWin);
    link(game, root, lose);
    link(game, root, win);
    ProofSearch<TreeGame> search(game, root, forced_win_spec(std::nullopt));
    const auto result = search.run(100);
    require(result.status == ProofStatus::Proven, "OR節点で勝ちが1つあれば証明されるべきです");
    require(search.confirm().ok, "独立 checker が証跡を通すべきです");
}

/* {"責務": "test_and_all_win: 相手側の全応答が勝ちなら証明され、応答が欠けた証跡は検査で拒否されることを確認する", "処理": ["1: 根側→相手側の2応答の木を作る", "2: 探索して証明済みになることを確認する", "3: 応答を1つ欠いた証跡を checker が拒否することを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_and_all_win() {
    TreeGame game;
    const int root = add_node(game, 0, std::nullopt);
    const int opp = add_node(game, 1, std::nullopt);
    const int w1 = add_node(game, 2, Outcome::RootWin);
    const int w2 = add_node(game, 2, Outcome::RootWin);
    link(game, root, opp);
    link(game, opp, w1);
    link(game, opp, w2);
    ProofSearch<TreeGame> search(game, root, forced_win_spec(std::nullopt));
    require(search.run(100).status == ProofStatus::Proven, "AND節点で全応答が勝ちなら証明されるべきです");
    require(search.confirm().ok, "全応答を含む証跡は通るべきです");

    // 相手側の応答を1つ欠いた証跡は、全応答の確認がないため拒否されるべきです
    CertificateNode<int> partial;
    partial.children.push_back(CertificateNode<int>{opp, {CertificateNode<int>{w1, {}}}});
    const auto check = check_certificate(game, root, partial, std::nullopt);
    require(!check.ok, "相手側の応答が欠けた証跡は拒否されるべきです");
}

/* {"責務": "test_unexpanded_blocks_and: 未展開の応答が残る間は証明済みにならず、証跡も作れないことを確認する", "処理": ["1: 予算1回で探索を止める", "2: 未確定であり証跡が無いことを確認する", "3: 続きを実行すると証明されることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_unexpanded_blocks_and() {
    TreeGame game;
    const int root = add_node(game, 0, std::nullopt);
    const int opp = add_node(game, 1, std::nullopt);
    link(game, root, opp);
    for (int i = 0; i < 2; ++i)
        link(game, opp, add_node(game, 2, Outcome::RootWin));
    ProofSearch<TreeGame> search(game, root, forced_win_spec(std::nullopt));
    const auto partial = search.run(1);
    require(partial.status == ProofStatus::Unknown, "未展開の応答が残る間は確定してはいけません");
    require(!search.build_certificate().has_value(), "未確定の探索から証跡を作ってはいけません");
    require(!search.confirm().ok, "未確定の探索は checker を通ってはいけません");
    require(search.run(100).status == ProofStatus::Proven, "続きの探索で証明されるべきです");
}

/* {"責務": "test_repetition: 千日手は引き分けとして扱い、千日手を経由する勝ちを証明に使わせないことを確認する", "処理": ["1: 千日手の線と勝ちの線がある審判で証明されることを確認する", "2: 千日手だけの審判では証明されないことを確認する", "3: 千日手の局面を勝ちと偽る証跡が拒否されることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_repetition() {
    RepetitionGame with_win{{{1, 2}, {0}, {3}, {}}};
    ProofSearch<RepetitionGame> search(with_win, RepetitionGame::State{}, forced_win_spec(std::nullopt));
    require(search.run(100).status == ProofStatus::Proven, "千日手でない勝ちの線があれば証明されるべきです");
    require(search.confirm().ok, "千日手の線を含まない証跡は通るべきです");

    RepetitionGame only_repeat{{{1}, {0}, {}, {}}};
    ProofSearch<RepetitionGame> repeat_search(only_repeat, RepetitionGame::State{}, forced_win_spec(std::nullopt));
    require(repeat_search.run(100).status == ProofStatus::Disproven, "千日手だけなら強制勝利は反証されるべきです");
    require(!repeat_search.build_certificate().has_value(), "反証された命題に証跡を作ってはいけません");

    // 0 → 1 → 0 は千日手であり、0 を根側勝利の葉として主張する証跡は拒否されるべきです
    CertificateNode<int> fake;
    fake.children.push_back(CertificateNode<int>{1, {CertificateNode<int>{0, {}}}});
    const auto check = check_certificate(with_win, RepetitionGame::State{}, fake, std::nullopt);
    require(!check.ok, "千日手を勝ちとして主張する証跡は拒否されるべきです");
}

/* {"責務": "test_horizon: 手数上限内の勝ちだけを証明とし、上限切れは期限付き命題の反証とすることを確認する", "処理": ["1: 深さ2で勝つ木を作る", "2: 上限2では証明、上限1では反証されることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_horizon() {
    TreeGame game;
    const int root = add_node(game, 0, std::nullopt);
    const int mid = add_node(game, 1, std::nullopt);
    const int win = add_node(game, 2, Outcome::RootWin);
    link(game, root, mid);
    link(game, mid, win);
    ProofSearch<TreeGame> enough(game, root, forced_win_spec(2u));
    require(enough.run(100).status == ProofStatus::Proven, "上限内の勝ちは証明されるべきです");
    require(enough.confirm().ok, "上限内の証跡は checker を通るべきです");

    ProofSearch<TreeGame> short_horizon(game, root, forced_win_spec(1u));
    require(short_horizon.run(100).status == ProofStatus::Disproven, "上限切れは期限付き命題の反証であるべきです");
}

/* {"責務": "test_resume: 探索を途中で止めて続けても、一度に行った探索と同じ結果になることを確認する", "処理": ["1: 3段の木を用意する", "2: 予算を分けて実行する", "3: 一度に実行した結果と pn/dn が一致することを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_resume() {
    TreeGame game;
    const int root = add_node(game, 0, std::nullopt);
    for (int i = 0; i < 2; ++i) {
        const int opp = add_node(game, 1, std::nullopt);
        link(game, root, opp);
        for (int j = 0; j < 2; ++j) {
            const int mine = add_node(game, 2, std::nullopt);
            link(game, opp, mine);
            link(game, mine, add_node(game, 3, i == 0 && j == 0 ? Outcome::RootLoss : Outcome::RootWin));
        }
    }
    ProofSearch<TreeGame> pieces(game, root, forced_win_spec(std::nullopt));
    pieces.run(1);
    pieces.run(1);
    pieces.run(3);
    const auto resumed = pieces.run(1000);

    ProofSearch<TreeGame> once(game, root, forced_win_spec(std::nullopt));
    const auto direct = once.run(1000);
    require(resumed.numbers.pn == direct.numbers.pn && resumed.numbers.dn == direct.numbers.dn,
            "分割して再開した探索は一度の探索と同じ pn/dn になるべきです");
    require(resumed.status == direct.status, "再開した探索は一度の探索と同じ状態になるべきです");
    require(pieces.confirm().ok, "再開後の証跡は checker を通るべきです");
}

/* {"責務": "test_hash_collision: ハッシュが同じでも完全キーが違えばキャッシュの結果を再利用しないことを確認する", "処理": ["1: 同じハッシュで別の完全キーを保存する", "2: 完全キーが一致する時だけ見つかることを確認する", "3: 未確定の結果は保存できないことを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_hash_collision() {
    ProofCache cache;
    const NodeKey state_a{7, "board-a|history-1"};
    const NodeKey state_b{7, "board-b|history-2"};
    cache.store(state_a, "prop", ProofNumbers{0, kInfinity});
    require(cache.find(state_a, "prop").has_value(), "完全キーが一致すれば見つかるべきです");
    require(!cache.find(state_b, "prop").has_value(), "ハッシュが同じでも別局面の結果を返してはいけません");
    require(!cache.find(state_a, "other-prop").has_value(), "命題が違えば結果を返してはいけません");

    bool rejected = false;
    try {
        cache.store(state_b, "prop", ProofNumbers{1, 1});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "未確定の結果は保存できてはいけません");
}

/* {"責務": "test_proposition: 命題キーは手数上限の有無と残り手数で区別され、必須項目の欠落を拒否することを確認する", "処理": ["1: 手数上限なしは残り手数を無視することを確認する", "2: 手数上限ありは残り手数で別の命題になることを確認する", "3: 述語が空なら拒否することを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_proposition() {
    const auto unlimited = forced_win_spec(std::nullopt);
    require(proposition_key(unlimited, 5u) == proposition_key(unlimited, 9u),
            "手数上限が無い命題は残り手数で区別されないべきです");

    const auto limited = forced_win_spec(10u);
    require(proposition_key(limited, 5u) != proposition_key(limited, 9u),
            "手数上限がある命題は残り手数で区別されるべきです");
    require(proposition_key(limited, 5u) != proposition_key(unlimited, std::nullopt),
            "手数上限の有無で命題は区別されるべきです");

    PropositionSpec empty_predicate = unlimited;
    empty_predicate.predicate_id.clear();
    bool rejected = false;
    try {
        (void)proposition_key(empty_predicate, std::nullopt);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "述語が空の命題は拒否されるべきです");
}

/* {"責務": "test_resume_record: 作業記録は同じ命題・同じ審判版・同じ checker 版でだけ再開できることを確認する", "処理": ["1: 同じ条件では再開できることを確認する", "2: 審判版・checker 版・命題のいずれかが違えば再開を拒否することを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_resume_record() {
    const std::string key = proposition_key(forced_win_spec(std::nullopt), std::nullopt);
    const ProofWorkRecord record{key, "rules-1", "checker-1", 42};
    require(can_resume(record, key, "rules-1", "checker-1"), "同じ条件では再開できるべきです");
    require(!can_resume(record, key, "rules-2", "checker-1"), "審判版が違えば再開してはいけません");
    require(!can_resume(record, key, "rules-1", "checker-2"), "checker 版が違えば再開してはいけません");
    require(!can_resume(record, key + "x", "rules-1", "checker-1"), "命題が違えば再開してはいけません");
}

/* {"責務": "test_unsupported: 未対応の量化と対象側を探索前に拒否することを確認する", "処理": ["1: 非敗北の命題を拒否することを確認する", "2: 対象側が相手側の強制勝利を拒否することを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_unsupported() {
    TreeGame game;
    const int root = add_node(game, 0, Outcome::RootWin);
    PropositionSpec non_loss = forced_win_spec(std::nullopt);
    non_loss.quantifier = Quantifier::NonLoss;
    bool rejected = false;
    try {
        ProofSearch<TreeGame> search(game, root, non_loss);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "未対応の量化は拒否されるべきです");
}

/* {"責務": "test_brute_force: 小さな木の全探索結果と照合し、途中の確定が正解と一致し、完了時の判定が全探索と一致することを確認する", "処理": ["1: 決定的な乱数で300個の木を作る", "2: 途中まで探索した時点の確定結果が正解と矛盾しないことを確認する", "3: 完了まで探索し、全探索と一致し、証明なら checker が通ることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_brute_force() {
    std::uint32_t rng = 12345u;
    for (int trial = 0; trial < 300; ++trial) {
        TreeGame game;
        const int root = build_random(game, 0, 4, rng);
        const bool expected = brute_win(game, root);

        ProofSearch<TreeGame> partial(game, root, forced_win_spec(std::nullopt));
        const auto early = partial.run(3);
        if (early.status == ProofStatus::Proven)
            require(expected, "途中で証明されたが全探索では勝てない木がありました");
        if (early.status == ProofStatus::Disproven)
            require(!expected, "途中で反証されたが全探索では勝てる木がありました");

        ProofSearch<TreeGame> search(game, root, forced_win_spec(std::nullopt));
        const auto done = search.run(1000000);
        require(done.status == (expected ? ProofStatus::Proven : ProofStatus::Disproven),
                "完了時の判定が全探索と一致しません");
        if (expected)
            require(search.confirm().ok, "証明された木は独立 checker を通るべきです");
        else
            require(!search.build_certificate().has_value(), "反証された木に証跡があってはいけません");
    }
}

/* {"責務": "test_no_candidates: 根側の合法手が無い非終局の局面は強制勝利が成立しないため反証とし、証跡を作らないことを確認する", "処理": ["1: 子の無い根を作る", "2: 探索して反証済みになり、展開が0回であることを確認する", "3: 反証された根に証跡が無いことを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_no_candidates() {
    TreeGame game;
    const int root = add_node(game, 0, std::nullopt);
    ProofSearch<TreeGame> search(game, root, forced_win_spec(std::nullopt));
    const auto result = search.run(10);
    require(result.status == ProofStatus::Disproven, "根側の合法手が無い局面は強制勝利を反証すべきです");
    require(result.expansions == 0, "候補が無い局面では展開を行わないべきです");
    require(!search.build_certificate().has_value(), "反証された根に証跡があってはいけません");
}

/* {"責務": "test_cancel: 予算0や途中で止めた探索は未確定のままで、確定扱いにせず、新しい探索は一度の探索と同じになることを確認する", "処理": ["1: 1回も展開しない探索が未確定で、checker を通らないことを確認する", "2: 1回だけ展開した探索が未確定のままであることを確認する", "3: 途中で捨てた探索の影響を受けない新しい探索が一度の探索と同じになることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_cancel() {
    TreeGame game;
    const int root = add_node(game, 0, std::nullopt);
    for (int i = 0; i < 2; ++i) {
        const int opp = add_node(game, 1, std::nullopt);
        link(game, root, opp);
        for (int j = 0; j < 2; ++j) {
            const int mine = add_node(game, 2, std::nullopt);
            link(game, opp, mine);
            link(game, mine, add_node(game, 3, i == 0 && j == 0 ? Outcome::RootLoss : Outcome::RootWin));
        }
    }
    {
        ProofSearch<TreeGame> idle(game, root, forced_win_spec(std::nullopt));
        const auto none = idle.run(0);
        require(none.status == ProofStatus::Unknown && none.expansions == 0,
                "予算0の探索は何も展開せず未確定のままであるべきです");
        require(!idle.confirm().ok, "未確定の探索は checker を通してはいけません");
    }
    {
        ProofSearch<TreeGame> stopped(game, root, forced_win_spec(std::nullopt));
        const auto one = stopped.run(1);
        require(one.status == ProofStatus::Unknown, "1回の展開では根は確定しないべきです");
    }
    ProofSearch<TreeGame> fresh(game, root, forced_win_spec(std::nullopt));
    const auto fresh_result = fresh.run(1000);
    ProofSearch<TreeGame> once(game, root, forced_win_spec(std::nullopt));
    const auto direct = once.run(1000);
    require(fresh_result.numbers.pn == direct.numbers.pn && fresh_result.numbers.dn == direct.numbers.dn,
            "途中で捨てた探索の後の新しい探索は一度の探索と同じであるべきです");
    require(fresh.confirm().ok, "完了した新しい探索の証跡は checker を通るべきです");
}

/* {"責務": "test_tie: 同じ値の候補が並ぶ木でも、同じ手順の探索は同じ pn/dn を返し、勝ちを証明することを確認する", "処理": ["1: 同形の2つの相手応答を持つ木を作る", "2: 2つの探索を1回ずつ交互に進め、各段階の pn/dn が一致することを確認する", "3: 完了まで進めて勝ちが証明され、checker が通ることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_tie() {
    TreeGame game;
    const int root = add_node(game, 0, std::nullopt);
    for (int i = 0; i < 2; ++i) {
        const int opp = add_node(game, 1, std::nullopt);
        link(game, root, opp);
        const int mine = add_node(game, 2, std::nullopt);
        link(game, opp, mine);
        link(game, mine, add_node(game, 3, Outcome::RootWin));
    }
    ProofSearch<TreeGame> first(game, root, forced_win_spec(std::nullopt));
    ProofSearch<TreeGame> second(game, root, forced_win_spec(std::nullopt));
    for (int step = 0; step < 4; ++step) {
        const auto a = first.run(1);
        const auto b = second.run(1);
        require(a.status == b.status && a.numbers.pn == b.numbers.pn && a.numbers.dn == b.numbers.dn,
                "同点の候補選択は決定的であるべきです");
    }
    require(first.run(100).status == ProofStatus::Proven, "同形の木でも根側の勝ちは証明されるべきです");
    require(first.confirm().ok, "同点の木の証跡は checker を通るべきです");
}

/* {"責務": "test_side_flip: 対象側が相手側の強制勝利は、このPN探索部品では受け付けないことを確認する", "処理": ["1: 対象側を相手側にした命題を作る", "2: 探索の生成が invalid_argument で拒否されることを確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なる場合 runtime_error"} */
void test_side_flip() {
    TreeGame game;
    const int root = add_node(game, 0, Outcome::RootWin);
    PropositionSpec opponent = forced_win_spec(std::nullopt);
    opponent.target_side = Side::Opponent;
    bool rejected = false;
    try {
        ProofSearch<TreeGame> search(game, root, opponent);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "対象側が相手側の強制勝利は拒否されるべきです");
}

} // namespace

/* {"責務": "main: 証明探索部品の試験を順に実行し、失敗を終了コードで返す", "処理": ["1: 各試験を実行する", "2: 失敗した場合は理由を表示して終了コード1を返す"], "引数": {}, "戻り値": {"exit_code": "成功なら0、失敗なら1"}, "副作用": "標準出力へ結果を書く", "エラー": "試験の失敗は例外として捕捉する"} */
int main() {
    try {
        test_or_one_win();
        test_and_all_win();
        test_unexpanded_blocks_and();
        test_repetition();
        test_horizon();
        test_resume();
        test_hash_collision();
        test_proposition();
        test_resume_record();
        test_unsupported();
        test_brute_force();
        test_no_candidates();
        test_cancel();
        test_tie();
        test_side_flip();
    } catch (const std::exception& error) {
        std::cerr << "proof_search_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "proof_search_test passed\n";
    return 0;
}
