#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <atomic>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::Evaluator;
using kadoka::alpha_beta::kMateScore;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::alpha_beta::SearchResult;
using kadoka::alpha_beta::SearchStop;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

// {
//   責務: [require: 条件が偽なら失敗理由つきで例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [std::runtime_error: 条件が偽]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [same: 2つの指し手が同じかを判定する],
//   引数: [a: 手] [b: 手],
//   戻り値: [same: 全ての欄が同じならtrue]
// }
bool same(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [usi: 合法な USI の指し手を手にする],
//   引数: [position: 局面] [text: USI の指し手],
//   戻り値: [move: 合法手],
//   エラー: [std::runtime_error: 合法手でない]
// }
Move usi(const Position& position, const std::string& text) {
    const auto move = kadoka::shogi::move_from_usi(position, text);
    require(move.has_value(), "move must be legal: " + text);
    return *move;
}

// {
//   責務: [sample_positions: 開始局面・取り合いの局面・王手できる局面を返す],
//   引数: [],
//   戻り値: [positions: 比較に使う局面]
// }
std::vector<Position> sample_positions() {
    return {Position::startpos(), Position::from_sfen("4k4/9/4g4/4p4/9/9/9/4R4/K8 b - 1"),
            Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b P 1")};
}

// {
//   責務: [test_multi_pv: MultiPV が降順で全候補の上位と一致し、読み筋が合法な列になることを確かめる],
//   処理: [1: 全候補と上位3件を探索して比べる] [2: 読み筋を順に指して合法性と長さを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [std::runtime_error: 条件が崩れた]
// }
void test_multi_pv() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch searcher(evaluator);
    for (const auto& root : sample_positions()) {
        SearchOptions options;
        options.max_depth = 3;
        options.multi_pv = 1000;
        const SearchResult all = searcher.search(root, options);
        options.multi_pv = 3;
        const SearchResult top = searcher.search(root, options);
        require(all.lines.size() == kadoka::shogi::generate_legal_moves(root).size(), "all moves must be listed");
        require(top.lines.size() == 3, "three lines");
        require(same(*top.best_move, top.lines.front().move) && top.score == top.lines.front().score,
                "best must be the first line");
        for (std::size_t i = 0; i < top.lines.size(); ++i) {
            const auto& line = top.lines[i];
            require(same(line.move, all.lines[i].move) && line.score == all.lines[i].score, "top lines must be exact");
            require(line.depth == 3 && !line.pv.empty() && line.pv.size() <= 3, "pv depth and length");
            require(same(line.pv.front(), line.move), "pv starts with the move");
            Position position = root;
            for (const auto& move : line.pv) {
                bool legal = false;
                for (const auto& candidate : kadoka::shogi::generate_legal_moves(position))
                    legal = legal || same(candidate, move);
                require(legal, "pv must be legal");
                position = position.after_move(move);
            }
        }
    }
}

// {
//   責務: [test_pvs_matches: PVS を有効にしても最善手・評価値・上位の候補が変わらないことを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [std::runtime_error: 結果が違う、または再探索が一度も起きない]
// }
void test_pvs_matches() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch searcher(evaluator);
    std::uint64_t researches = 0;
    for (const auto& root : sample_positions()) {
        for (const int multi_pv : {1, 3}) {
            SearchOptions options;
            options.max_depth = 3;
            options.multi_pv = multi_pv;
            const SearchResult plain = searcher.search(root, options);
            options.pvs = true;
            const SearchResult pvs = searcher.search(root, options);
            require(plain.lines.size() == pvs.lines.size(), "line count");
            for (std::size_t i = 0; i < plain.lines.size(); ++i)
                require(same(plain.lines[i].move, pvs.lines[i].move) && plain.lines[i].score == pvs.lines[i].score,
                        "pvs must not change the result");
            require(plain.pvs_researches == 0, "no research without pvs");
            researches += pvs.pvs_researches;
        }
    }
    require(researches > 0, "the samples must exercise the research path");
}

// {
//   責務: [CheckWatcher: 王手中の局面を評価した回数を数える評価関数（駒の価値を返す）],
//   フィールド: [in_check: 王手中の局面を評価した回数]
// }
class CheckWatcher final : public Evaluator {
  public:
    // {
    //   責務: [evaluate: 王手中なら数えて、駒の価値を返す],
    //   引数: [position: 局面],
    //   戻り値: [score: 駒の価値の差],
    //   副作用: [in_check が増える]
    // }
    [[nodiscard]] int evaluate(const Position& position) const override {
        if (kadoka::shogi::is_in_check(position, position.side_to_move()))
            ++in_check;
        return MaterialEvaluator{}.evaluate(position);
    }

    mutable int in_check = 0;
};

// {
//   責務: [test_quiescence: 静止探索が取り返しを読んで水平線の誤りを避け、王手中に stand pat を使わないことを確かめる],
//   処理: [1: 守られた歩を飛車で取る局面で、無効なら取り、有効なら取らないことを確かめる] [2: 王手中の評価が起きないことを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [std::runtime_error: 条件が崩れた]
// }
void test_quiescence() {
    const Position root = Position::from_sfen("4k4/9/4g4/4p4/9/9/9/4R4/K8 b - 1");
    const Move capture = usi(root, "5h5d");
    const MaterialEvaluator evaluator;
    SearchOptions options;
    options.max_depth = 1;
    const SearchResult shallow = AlphaBetaSearch(evaluator).search(root, options);
    require(same(*shallow.best_move, capture) || shallow.best_move->promote, "precondition: greedy move");
    options.quiescence = true;
    const SearchResult quiet = AlphaBetaSearch(evaluator).search(root, options);
    require(!same(*quiet.best_move, capture), "quiescence must see the recapture");
    require(quiet.score < shallow.score && quiet.nodes > shallow.nodes, "quiescence searches more");

    const Position checking = Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1");
    const CheckWatcher watcher;
    options.quiescence = false;
    (void)AlphaBetaSearch(watcher).search(checking, options);
    require(watcher.in_check > 0, "precondition: a plain search evaluates checked positions");
    watcher.in_check = 0;
    options.quiescence = true;
    options.quiescence_depth = 16;
    (void)AlphaBetaSearch(watcher).search(checking, options);
    require(watcher.in_check == 0, "quiescence must not stand pat in check");
}

// {
//   責務: [test_stop: 中断旗とノード上限で、完了した反復だけが返り理由が残ることを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [std::runtime_error: 条件が崩れた]
// }
void test_stop() {
    const Position root = Position::startpos();
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch searcher(evaluator);
    SearchOptions options;
    options.max_depth = 4;
    options.multi_pv = 2;
    options.node_limit = 200;
    const SearchResult limited = searcher.search(root, options);
    require(limited.stop == SearchStop::NodeLimit, "node limit reason");
    require(limited.depth_reached >= 1 && limited.depth_reached < 4, "partial depth");
    for (const auto& line : limited.lines)
        require(line.depth == limited.depth_reached, "lines share the completed depth");

    const std::atomic<bool> cancel{true};
    options.cancel = &cancel;
    const SearchResult cancelled = searcher.search(root, options);
    require(cancelled.stop == SearchStop::Cancelled && cancelled.depth_reached == 0, "cancel reason");
    require(cancelled.lines.empty() && cancelled.pv.empty() && cancelled.best_move.has_value(), "fallback only");

    options = SearchOptions{};
    options.multi_pv = 0;
    bool rejected = false;
    try {
        (void)searcher.search(root, options);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "multi_pv 0 must be rejected");
}

// {
//   責務: [perpetual_history: 先手の飛車が王手を繰り返す4手の周期を3回足した13局面の履歴を返す],
//   引数: [],
//   戻り値: [history: 先頭と末尾（12手後）が同一局面の列]
// }
std::vector<Position> perpetual_history() {
    std::vector<Position> history{Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1")};
    for (int round = 0; round < 3; ++round) {
        for (const std::string text : {"4b5b", "5a4a", "5b4b", "4a5a"})
            history.push_back(history.back().after_move(usi(history.back(), text)));
    }
    return history;
}

// {
//   責務: [line_of: 指定の手の候補を探す],
//   引数: [result: 探索結果] [move: 根の手],
//   戻り値: [line: 候補],
//   エラー: [std::runtime_error: 候補が無い]
// }
const kadoka::alpha_beta::RootLine& line_of(const SearchResult& result, const Move& move) {
    for (const auto& line : result.lines)
        if (same(line.move, move))
            return line;
    throw std::runtime_error("the move must be listed");
}

// {
//   責務: [test_perpetual_loss: 連続王手をする側の反則負けを、根の手と探索木の内部の両方で確かめる],
//   処理: [1: 王手をする側が根で4回目を作る手は負けの固定値になり選ばれない] [2: 王手された側が4回目を作る手は勝ちになる]
//   [3: 王手をする側の2手先で4回目が成立する手は、深さ2の探索で負け（手数2）になる] [4: PVS と静止探索でも同じ値になる],
//   引数: [],
//   戻り値: [],
//   エラー: [std::runtime_error: 条件が崩れた]
// }
void test_perpetual_loss() {
    const auto history = perpetual_history();
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch searcher(evaluator);
    for (const bool enhanced : {false, true}) {
        SearchOptions options;
        options.multi_pv = 1000;
        options.pvs = enhanced;
        options.quiescence = enhanced;

        // 根の手番は先手（王手をする側）。5b へ王手すると同じ局面が4回目になる。
        const Position& checker = history.back();
        const Move check = usi(checker, "4b5b");
        std::vector<Position> after = history;
        after.push_back(checker.after_move(check));
        require(kadoka::shogi::adjudicate_repetition(after).status ==
                    kadoka::shogi::RepetitionStatus::BlackLosesPerpetualCheck,
                "premise: perpetual check by black");
        options.max_depth = 1;
        const SearchResult root_loss = searcher.search({checker, {}, {history}}, options);
        require(line_of(root_loss, check).score == -kMateScore + 1, "the checking side loses");
        require(!same(*root_loss.best_move, check), "the losing move must not be chosen");

        // 根の手番は後手（王手された側）。玉を戻すと開始局面が4回目になり、相手の反則負けになる。
        const std::vector<Position> defender_history(history.begin(), history.end() - 1);
        const Position& defender = defender_history.back();
        const SearchResult win = searcher.search({defender, {}, {defender_history}}, options);
        require(win.score == kMateScore - 1, "the checked side wins");
        require(same(*win.best_move, usi(defender, "4a5a")), "the winning move");

        // 2手前の根。王手（5b4b）の後に玉が戻ると4回目が成立する。内部ノードで裁定する。
        const std::vector<Position> deep_history(history.begin(), history.end() - 2);
        const Position& deep = deep_history.back();
        const Move inner_check = usi(deep, "5b4b");
        options.max_depth = 2;
        const SearchResult inner = searcher.search({deep, {}, {deep_history}}, options);
        const auto& line = line_of(inner, inner_check);
        require(line.score == -kMateScore + 2, "the perpetual check inside the tree is a loss");
        require(line.pv.size() == 2, "the pv reaches the repetition");
        require(!same(*inner.best_move, inner_check), "the losing line must not be chosen");
        const SearchResult without = searcher.search(deep, options);
        require(line_of(without, inner_check).score > -kMateScore + 2, "without history there is no loss");
    }
}

} // namespace

// {
//   責務: [main: αβ探索 v2の試験を順に実行して成否を返す],
//   引数: [],
//   戻り値: [code: 全て成功なら0、失敗があれば1]
// }
int main() {
    try {
        test_multi_pv();
        test_pvs_matches();
        test_quiescence();
        test_stop();
        test_perpetual_loss();
    } catch (const std::exception& error) {
        std::cerr << "alpha_beta_search_v2_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "alpha_beta_search_v2_test passed\n";
    return 0;
}
