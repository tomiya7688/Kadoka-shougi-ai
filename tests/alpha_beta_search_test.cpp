#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::KingSafetyEvaluator;
using kadoka::alpha_beta::kMateScore;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::alpha_beta::SearchResult;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   処理: [1: 移動元・移動先・打つ駒・成りを比べる],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 同じ手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [is_legal_move: 指し手が局面の合法手の一つかを判定する],
//   処理: [1: 合法手を生成する] [2: 同じ手があるか探す],
//   引数: [position: 局面] [move: 判定する手],
//   戻り値: [legal: 合法手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_legal_move(const Position& position, const Move& move) {
    for (const auto& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (same_move(legal, move))
            return true;
    }
    return false;
}

// {
//   責務: [test_startpos_returns_legal_move: 初期局面で合法手の一つを最善手として返すことを確かめる],
//   処理: [1: 初期局面を探索する] [2: 最善手が合法手の一つか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_startpos_returns_legal_move() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();
    const SearchResult result = search.search(position, SearchOptions{});
    require(result.best_move.has_value(), "startpos must have a best move");
    require(is_legal_move(position, *result.best_move), "best move must be a legal move");
    require(result.depth_reached == 3, "startpos must complete the default depth");
}

// {
//   責務: [test_mate_has_no_best_move: 合法手が無い局面で最善手が空、スコアが負の詰み点になることを確かめる],
//   処理: [1: 後手玉が詰んでいる局面を探索する] [2: 最善手が空か確かめる] [3: スコアが詰み点か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_mate_has_no_best_move() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    // 後手玉1一、先手金2二（王手）を先手の利きで守る。後手には合法手が無い。
    const Position position = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    require(kadoka::shogi::generate_legal_moves(position).empty(), "test position must be mate");
    const SearchResult result = search.search(position, SearchOptions{});
    require(!result.best_move.has_value(), "mated position must have no best move");
    require(result.score < 0, "mate score must be negative");
    require(result.score == -kMateScore, "mate score must be -kMateScore at the root");
}

// {
//   責務: [test_prefers_capture: 駒を取れる局面で、取る手を選ぶことを確かめる],
//   処理: [1: 飛車の利きで無防備の角を取れる局面を探索する] [2: 5五から5八への手（角を取る）が選ばれるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_prefers_capture() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    // 先手飛車5五、後手角5八（取られない守りが無い）。先手番。
    const Position position = Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1");
    const SearchResult result = search.search(position, SearchOptions{});
    require(result.best_move.has_value(), "capture position must have a best move");
    const Move& move = *result.best_move;
    require(move.from.has_value() && move.from->file == 5 && move.from->rank == 5,
            "best move must start from the rook square 5five");
    require(move.to.file == 5 && move.to.rank == 8, "best move must capture the bishop on 5eight");
}

// {
//   責務: [test_search_is_deterministic: 同じ局面と設定で2回探索すると結果が一致することを確かめる],
//   処理: [1: 同じ局面と設定で2回探索する] [2: 最善手・評価値・深さ・ノード数を比べる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_search_is_deterministic() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();
    const SearchResult first = search.search(position, SearchOptions{});
    const SearchResult second = search.search(position, SearchOptions{});
    require(first.best_move.has_value() == second.best_move.has_value(), "best move presence must match");
    require(!first.best_move.has_value() || same_move(*first.best_move, *second.best_move),
            "best move must match across runs");
    require(first.score == second.score, "score must match across runs");
    require(first.depth_reached == second.depth_reached, "depth must match across runs");
    require(first.nodes == second.nodes, "node count must match across runs");
}

// {
//   責務: [test_node_limit_returns_completed_depth: ノード上限で打ち切ると完了した深さの結果を返すことを確かめる],
//   処理: [1: 上限を小さくして探索する] [2: 完了した深さがmax_depthより小さいか確かめる] [3: 最善手が空でないか確かめる]
//   [4: 深さ1も完了しない上限では合法手の先頭を返すか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_node_limit_returns_completed_depth() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions limited;
    limited.node_limit = 40;
    const SearchResult partial = search.search(position, limited);
    require(partial.depth_reached < limited.max_depth, "limited search must stop before max_depth");
    require(partial.depth_reached >= 1, "limited search must keep the completed depth 1");
    require(partial.best_move.has_value(), "limited search must return a best move");
    require(is_legal_move(position, *partial.best_move), "limited best move must be legal");

    SearchOptions tiny;
    tiny.node_limit = 5;
    const SearchResult shallow = search.search(position, tiny);
    require(shallow.depth_reached == 0, "depth 0 means depth 1 was not completed");
    require(shallow.best_move.has_value(), "unfinished search must return the first legal move");
    require(is_legal_move(position, *shallow.best_move), "fallback best move must be legal");
}

// {
//   責務: [test_invalid_options_throw: 不正な設定（max_depthまたはnode_limitが0以下）で例外を投げることを確かめる],
//   処理: [1: max_depthが0の設定で探索し、invalid_argumentを確かめる] [2: node_limitが0の設定も同様に確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が投げられなければruntime_error]
// }
void test_invalid_options_throw() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions zero_depth;
    zero_depth.max_depth = 0;
    bool thrown = false;
    try {
        (void)search.search(position, zero_depth);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "max_depth 0 must throw invalid_argument");

    SearchOptions zero_nodes;
    zero_nodes.node_limit = 0;
    thrown = false;
    try {
        (void)search.search(position, zero_nodes);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "node_limit 0 must throw invalid_argument");
}

// {
//   責務: [test_king_guard_raises_score: 玉の隣に味方の金がある局面が、無い局面より評価が高いことを確かめる],
//   処理: [1: 金が玉の隣にある局面と遠い局面を用意する] [2: 駒の価値の合計が同じことを確かめる] [3: 評価値の差が玉安全点の30点だけか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_king_guard_raises_score() {
    const KingSafetyEvaluator king_safety;
    const MaterialEvaluator material;
    // 先手玉5九、先手金9九（玉の隣ではない）。後手玉5一。
    const Position far_gold = Position::from_sfen("4k4/9/9/9/9/9/9/9/G3K4 b - 1");
    // 先手玉5九、先手金4九（玉の隣）。後手玉5一。
    const Position near_gold = Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 b - 1");
    require(material.evaluate(far_gold) == material.evaluate(near_gold),
            "material must be equal when only the gold position differs");
    const int far_score = king_safety.evaluate(far_gold);
    const int near_score = king_safety.evaluate(near_gold);
    require(near_score > far_score, "gold next to the king must raise the score");
    require(near_score - far_score == 30, "guard difference must be 30 points per adjacent piece");
}

// {
//   責務: [test_king_safety_is_antisymmetric: 手番を入れ替えると評価値の符号が反転することを確かめる],
//   処理: [1: 同じ盤面で先手番と後手番の局面を用意する] [2: 両方を評価する] [3: 符号が反転しているか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_king_safety_is_antisymmetric() {
    const KingSafetyEvaluator king_safety;
    const Position black_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 b - 1");
    const Position white_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 w - 1");
    require(king_safety.evaluate(black_to_move) == -king_safety.evaluate(white_to_move),
            "swapping the side to move must negate the score");
}

// {
//   責務: [test_king_safety_without_king_matches_material: 玉が盤上に無い局面で例外にならず、駒の価値と同じ値を返すことを確かめる],
//   処理: [1: 先手玉の無い局面を用意する] [2: 玉安全点が0の評価値を確かめる] [3: MaterialEvaluatorと同じ値か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_king_safety_without_king_matches_material() {
    const KingSafetyEvaluator king_safety;
    const MaterialEvaluator material;
    // 先手玉が無く、先手の金が5九にある。後手玉は5一。
    const Position no_black_king = Position::from_sfen("4k4/9/9/9/9/9/9/9/4G4 b - 1");
    require(king_safety.evaluate(no_black_king) == material.evaluate(no_black_king),
            "without a king the score must equal the material score");
    require(king_safety.evaluate(no_black_king) == 600, "the lone gold must be worth 600 points");
}

// {
//   責務: [test_time_limit_stops_early: 時間上限で探索が早く止まり、完了済みの手を返すことを確かめる],
//   処理: [1: 深さを大きく・ノード上限も大きくして時間上限50msで探索する] [2: 経過時間が大きく超えないことを確かめる]
//   [3: 手が合法手であることを確かめる] [4: 0以下の時間上限は例外になることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void test_time_limit_stops_early() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions options;
    options.max_depth = 20;
    options.node_limit = 1000000000;
    options.time_limit_ms = 50;

    const auto start = std::chrono::steady_clock::now();
    const SearchResult result = search.search(position, options);
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    require(elapsed_ms < 1000, "the search must stop soon after the time limit");
    require(result.depth_reached < 20, "the search must be cut before the max depth");
    require(result.best_move.has_value() && is_legal_move(position, *result.best_move),
            "the time-limited search must return a legal move");

    options.time_limit_ms = 0;
    bool threw = false;
    try {
        (void)search.search(position, options);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "time_limit_ms of 0 must throw");
}

// {
//   責務: [test_root_extension: 根の延長の仕様（空で不変・特定手の延長でノード増・負値は0扱い）を確かめる],
//   処理: [1: 延長なしと恒常0の延長で結果が一致するか確かめる] [2: 7筋への手だけ延長するとノード数が増えるか確かめる]
//   [3: 負値の延長が延長なしと同じ結果になるか確かめる] [4: 延長関数が例外を投げずに探索が終わるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_root_extension() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions base;
    base.max_depth = 2;
    const SearchResult plain = search.search(position, base);

    // (a) 延長なし（空・恒常0）で結果が変わらない。
    SearchOptions zero = base;
    zero.root_extension = [](const Move&) { return 0; };
    const SearchResult with_zero = search.search(position, zero);
    require(with_zero.nodes == plain.nodes && with_zero.score == plain.score &&
                with_zero.depth_reached == plain.depth_reached && same_move(*with_zero.best_move, *plain.best_move),
            "zero extension must not change the result");

    // (b) 特定の根手（7筋への手）だけ延長するとノード数が増える。
    SearchOptions extended = base;
    extended.root_extension = [](const Move& move) { return move.to.file == 7 ? 1 : 0; };
    const SearchResult with_extension = search.search(position, extended);
    require(with_extension.best_move.has_value() && is_legal_move(position, *with_extension.best_move),
            "extended search must return a legal move");
    require(with_extension.nodes > plain.nodes, "extending a root move must increase nodes");

    // 負値は0として扱う。
    SearchOptions negative = base;
    negative.root_extension = [](const Move&) { return -5; };
    const SearchResult with_negative = search.search(position, negative);
    require(with_negative.nodes == plain.nodes && with_negative.score == plain.score,
            "negative extension must be treated as zero");

    // (c) 延長関数が例外を投げない（探索が例外なしで完了する）。
    bool threw = false;
    try {
        (void)search.search(position, extended);
    } catch (const std::exception&) {
        threw = true;
    }
    require(!threw, "root extension search must not throw");
}

// {
//   責務: [TargetEvaluator: 指定した局面に指定の値を、それ以外に別の値を返し、指定局面を評価した回数を数える試験用の評価関数],
//   フィールド: [target: 対象の局面] [at_target: 対象の局面の値] [otherwise: それ以外の値] [target_calls: 対象の局面を評価した回数]
// }
class TargetEvaluator final : public kadoka::alpha_beta::Evaluator {
  public:
    // {
    //   責務: [TargetEvaluator: 対象の局面と返す値を設定する],
    //   引数: [target_position: 対象の局面] [target_value: 対象の値] [other_value: それ以外の値],
    //   戻り値: [evaluator: 作った評価関数]
    // }
    TargetEvaluator(const Position& target_position, const int target_value, const int other_value)
        : target(target_position), at_target(target_value), otherwise(other_value) {}

    // {
    //   責務: [evaluate: 対象の局面かどうかで値を返す],
    //   引数: [position: 評価する局面],
    //   戻り値: [score: 手番側の視点の値],
    //   副作用: [対象の局面なら target_calls を1増やす]
    // }
    [[nodiscard]] int evaluate(const Position& position) const override {
        if (kadoka::shogi::detail::same_position(position, target)) {
            ++target_calls;
            return at_target;
        }
        return otherwise;
    }

    Position target;
    int at_target;
    int otherwise;
    mutable int target_calls = 0;
};

// {
//   責務: [cycle_history: 4手の循環を繰り返し、指定した手数の局面履歴を作る],
//   引数: [sfen: 開始局面] [cycle: 1周分のUSI指し手] [plies: 指す手数],
//   戻り値: [history: 開始局面を含む plies + 1 個の局面列]
// }
std::vector<Position> cycle_history(const std::string& sfen, const std::vector<std::string>& cycle,
                                    const std::size_t plies) {
    std::vector<std::string> moves;
    for (std::size_t ply = 0; ply < plies; ++ply)
        moves.push_back(cycle[ply % cycle.size()]);
    return kadoka::shogi::replay_usi_history(Position::from_sfen(sfen), moves);
}

// {
//   責務: [search_with: 指定の履歴と深さで末尾の局面を探索する],
//   引数: [evaluator: 評価関数] [history: 局面履歴] [depth: 深さ] [pass_history: 履歴を渡すか],
//   戻り値: [result: 探索結果]
// }
SearchResult search_with(const kadoka::alpha_beta::Evaluator& evaluator, const std::vector<Position>& history,
                         const int depth, const bool pass_history) {
    SearchOptions options;
    options.max_depth = depth;
    if (pass_history)
        options.history = kadoka::shogi::SearchHistoryView{history};
    return AlphaBetaSearch(evaluator).search(history.back(), options);
}

// {
//   責務: [test_fourth_occurrence_is_draw: 4回目の同一局面を千日手（0点）と認識し、履歴の有無で結果が変わることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と異なればruntime_error]
// }
void test_fourth_occurrence_is_draw() {
    const auto history = cycle_history("8k/9/9/9/9/9/9/9/K8 b - 1", {"9i8i", "1a2a", "8i9i", "2a1a"}, 11);
    const Position& root = history.back();
    const auto repeating = kadoka::shogi::move_from_usi(root, "2a1a");
    require(repeating.has_value(), "repeating move must be legal");

    // 子の手番側に +500 を返すので、根（後手）はどの手も -500。千日手の 0 点が最善になる。
    const TargetEvaluator evaluator(Position::startpos(), 500, 500);
    const SearchResult with = search_with(evaluator, history, 1, true);
    require(with.score == 0, "fourth occurrence must be scored as a draw");
    require(with.best_move && same_move(*with.best_move, *repeating), "draw move must be chosen");
    const SearchResult without = search_with(evaluator, history, 1, false);
    require(without.score == -500, "without history the repetition is not seen");
}

// {
//   責務: [test_perpetual_check_loses: 連続王手の反則側が負け、相手側が勝ちになることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と異なればruntime_error]
// }
void test_perpetual_check_loses() {
    const std::string sfen = "9/4k4/9/9/4R4/9/9/9/K8 w - 1";
    const std::vector<std::string> cycle{"5b4b", "5e4e", "4b5b", "4e5e"};

    // 先手の王手（4e5e）が4回目を作る。評価はその局面を強く好むが、反則負けなので指さない。
    const auto checking = cycle_history(sfen, cycle, 11);
    const auto losing = kadoka::shogi::move_from_usi(checking.back(), "4e5e");
    require(losing.has_value(), "checking move must be legal");
    const TargetEvaluator attractive(Position::from_sfen(sfen), -5000, 0);
    const SearchResult tempted = search_with(attractive, checking, 1, false);
    require(tempted.best_move && same_move(*tempted.best_move, *losing), "without history the move is chosen");
    const SearchResult avoided = search_with(attractive, checking, 1, true);
    require(avoided.best_move && !same_move(*avoided.best_move, *losing), "perpetual check must be avoided");

    // 王手されている後手が4回目を作る側では、反則は先手なので後手の勝ちになる。
    const auto defending = cycle_history(sfen, cycle, 12);
    const SearchResult win = search_with(attractive, defending, 1, true);
    require(win.score == kMateScore - 1, "defender must win by the opponent's perpetual check");
}

// {
//   責務: [test_prefix_and_path_make_fourth: 履歴3回と探索2手先の局面を合わせて初めて4回目になることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待と異なればruntime_error]
// }
void test_prefix_and_path_make_fourth() {
    const std::string sfen = "8k/9/9/9/9/9/9/9/K8 b - 1";
    const auto history = cycle_history(sfen, {"9i8i", "1a2a", "8i9i", "2a1a"}, 10);
    const TargetEvaluator evaluator(Position::from_sfen(sfen), 0, 0);
    (void)search_with(evaluator, history, 2, false);
    require(evaluator.target_calls > 0, "without history the repeated position is a normal leaf");
    evaluator.target_calls = 0;
    (void)search_with(evaluator, history, 2, true);
    require(evaluator.target_calls == 0, "the fourth occurrence in the path must be terminal");
}

// {
//   責務: [test_history_mismatch_throws: 末尾が探索局面と一致しない履歴を拒否することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [拒否されなければruntime_error]
// }
void test_history_mismatch_throws() {
    const MaterialEvaluator evaluator;
    const auto history = cycle_history("8k/9/9/9/9/9/9/9/K8 b - 1", {"9i8i"}, 1);
    SearchOptions options;
    options.history = kadoka::shogi::SearchHistoryView{history};
    bool rejected = false;
    try {
        (void)AlphaBetaSearch(evaluator).search(history.front(), options);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "history not ending at the position must be rejected");
}

} // namespace

int main() {
    try {
        test_fourth_occurrence_is_draw();
        test_perpetual_check_loses();
        test_prefix_and_path_make_fourth();
        test_history_mismatch_throws();
        test_root_extension();
        test_startpos_returns_legal_move();
        test_mate_has_no_best_move();
        test_prefers_capture();
        test_search_is_deterministic();
        test_node_limit_returns_completed_depth();
        test_invalid_options_throw();
        test_time_limit_stops_early();
        test_king_guard_raises_score();
        test_king_safety_is_antisymmetric();
        test_king_safety_without_king_matches_material();
    } catch (const std::exception& error) {
        std::cerr << "alpha_beta_search_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
