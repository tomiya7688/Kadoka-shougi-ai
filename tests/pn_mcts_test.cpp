#include "kadoka/proof_number/pn_mcts.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::proof_number;

/* {"責務": "require: Releaseでも条件を評価する", "処理": ["1: 偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "偽ならruntime_error"} */
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "TreeGame: 明示的な木の審判。節点番号が局面と着手を兼ねる", "フィールド": {"nodes": "節点", "Node.children": "子", "Node.outcome": "葉の結果", "Node.depth": "深さ"}} */
struct TreeGame {
    using State = int;
    using Move = int;

    struct Node {
        std::vector<int> children;
        std::optional<Outcome> outcome;
        int depth = 0;
    };

    std::vector<Node> nodes;

    /* {"責務": "legal_moves: 子を返す", "処理": ["1: 子の一覧"], "引数": {"s": "局面"}, "戻り値": {"moves": "合法手"}, "副作用": "なし", "エラー": "なし"} */
    std::vector<int> legal_moves(int s) const {
        return nodes[s].children;
    }

    /* {"責務": "apply: 子へ進む", "処理": ["1: 着手が次の局面"], "引数": {"s": "局面", "m": "着手"}, "戻り値": {"state": "次の局面"}, "副作用": "なし", "エラー": "なし"} */
    int apply(int /*s*/, int m) const {
        return m;
    }

    /* {"責務": "terminal: 葉の結果を返す", "処理": ["1: 節点の結果"], "引数": {"s": "局面"}, "戻り値": {"outcome": "結果"}, "副作用": "なし", "エラー": "なし"} */
    std::optional<Outcome> terminal(int s) const {
        return nodes[s].outcome;
    }

    /* {"責務": "root_to_move: 偶数深さを根側とする", "処理": ["1: 偶奇を見る"], "引数": {"s": "局面"}, "戻り値": {"root": "根側なら true"}, "副作用": "なし", "エラー": "なし"} */
    bool root_to_move(int s) const {
        return nodes[s].depth % 2 == 0;
    }
};

/* {"責務": "build: 乱数で小さい木を作る", "処理": ["1: 深さ上限か乱数で葉にする", "2: それ以外は1から3の子を作る"], "引数": {"game": "木", "depth": "深さ", "rng": "乱数"}, "戻り値": {"id": "節点番号"}, "副作用": "木と乱数を変更", "エラー": "なし"} */
int build(TreeGame& game, int depth, std::mt19937& rng) {
    const int id = static_cast<int>(game.nodes.size());
    game.nodes.push_back({{}, std::nullopt, depth});
    if (depth == 6 || (depth > 0 && rng() % 6 == 0)) {
        game.nodes[id].outcome = static_cast<Outcome>(rng() % 3);
        return id;
    }
    const int branches = 1 + static_cast<int>(rng() % 3);
    for (int i = 0; i < branches; ++i) {
        const int child = build(game, depth + 1, rng);
        game.nodes[id].children.push_back(child);
    }
    return id;
}

/* {"責務": "value: 全探索の正解（根側視点で勝ち2、引分1、負け0）", "処理": ["1: 葉は結果、他は手番側が最大か最小を取る"], "引数": {"game": "木", "s": "局面"}, "戻り値": {"value": "正解値"}, "副作用": "なし", "エラー": "なし"} */
int value(const TreeGame& game, int s) {
    if (const auto outcome = game.terminal(s))
        return *outcome == Outcome::RootWin ? 2 : (*outcome == Outcome::Draw ? 1 : 0);
    const bool max_node = game.root_to_move(s);
    int best = max_node ? 0 : 2;
    for (const int c : game.legal_moves(s)) {
        const int v = value(game, c);
        best = max_node ? std::max(best, v) : std::min(best, v);
    }
    return best;
}

/* {"責務": "test_classify_and_compare: 300木で4命題の分類を全探索と照合し、3方式を同じ反復数で比較する", "処理": ["1: 分類が正解と一致することを確認する", "2: 各方式の確認済み勝ちに誤りが無いことを確認する", "3: 勝ちの証明数と最善手数を出力する"], "引数": {}, "戻り値": {}, "副作用": "標準出力へ比較値を出す", "エラー": "不一致ならruntime_error"} */
void test_classify_and_compare() {
    struct Row {
        const char* name;
        SelectionMode mode;
        std::uint32_t proof_every;
    };
    const std::array<Row, 4> rows{{{"uct", SelectionMode::Uct, 0},
                                   {"solver", SelectionMode::Solver, 0},
                                   {"pn_uct", SelectionMode::PnUct, 0},
                                   {"pn_uct_proof4", SelectionMode::PnUct, 4}}};
    std::array<int, 4> proofs{};
    std::array<int, 4> optimal{};
    int wins = 0;
    int cases = 0;
    std::mt19937 rng(436);
    for (int n = 0; n < 300; ++n) {
        TreeGame game;
        build(game, 0, rng);
        const int truth = value(game, 0);
        const Verdict expected = truth == 2 ? Verdict::Win : (truth == 1 ? Verdict::Draw : Verdict::Loss);
        require(classify_outcome(game, 0, 100000, std::nullopt) == expected, "分類が全探索と一致しない");
        ++cases;
        wins += truth == 2;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            PnMctsConfig config;
            config.mode = rows[i].mode;
            config.proof_every = rows[i].proof_every;
            PnMcts<TreeGame> search(game, 0, config);
            const auto result = search.run(40);
            require(!result.proven_win || truth == 2, "誤証明");
            proofs[i] += result.proven_win;
            require(result.move.has_value(), "着手が無い");
            optimal[i] += value(game, *result.move) == truth;
        }
    }
    for (std::size_t i = 0; i < rows.size(); ++i)
        std::cout << rows[i].name << " proven=" << proofs[i] << "/" << wins << " optimal=" << optimal[i] << "/" << cases
                  << '\n';
    require(proofs[0] == 0, "UCT は証明を主張しない");
}

/* {"責務": "test_loss_avoid_and_stop: 強制敗北の手の回避、取消、終局の根、視点反転を確認する", "処理": ["1: 敗北の手を避ける", "2: 取消は反復せず合法手を返す", "3: 終局の根は着手なし", "4: 期限0の非敗北は証明しない"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_loss_avoid_and_stop() {
    TreeGame game;
    game.nodes = {{{1, 2}, std::nullopt, 0}, {{}, Outcome::RootLoss, 1}, {{}, Outcome::Draw, 1}};
    PnMctsConfig config;
    config.loss_check_budget = 10;
    PnMcts<TreeGame> avoid(game, 0, config);
    require(avoid.run(2).move == 2, "敗北の手を避けていない");
    PnMcts<TreeGame> cancelled(game, 0, config);
    const auto stopped = cancelled.run(100, [] { return true; });
    require(stopped.stop == StopReason::Cancelled && stopped.iterations == 0 && stopped.move == 2, "取消");
    PnMcts<TreeGame> ended(game, 1, config);
    const auto none = ended.run(10);
    require(none.stop == StopReason::NoMoves && !none.move.has_value(), "終局の根");
    require(prove_claim(game, 0, Claim::OpponentNonLoss, 100, std::nullopt), "相手の非敗北");
    require(!prove_claim(game, 0, Claim::RootNonLoss, 100, 0U), "手数切れを非敗北の証明にしない");
    require(classify_outcome(game, 0, 100, std::nullopt) == Verdict::Draw, "引分の分類");
    require(classify_outcome(game, 0, 0, std::nullopt) == Verdict::Unknown, "予算0は未確定");
}

} // namespace

/* {"責務": "main: 全試験を実行する", "処理": ["1: 試験を順に実行し失敗を報告する"], "引数": {}, "戻り値": {"code": "成功0、失敗1"}, "副作用": "出力", "エラー": "例外は戻り値にする"} */
int main() {
    try {
        test_classify_and_compare();
        test_loss_avoid_and_stop();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
