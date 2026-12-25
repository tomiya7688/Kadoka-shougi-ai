#include "kadoka/movegen.hpp"
#include "kadoka/pure_bstar/core_engine.hpp"
#include "kadoka/pure_bstar/interval_search.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pure_bstar::BStarIntervalSearch;
using kadoka::pure_bstar::calibrate_half_width;
using kadoka::pure_bstar::Callbacks;
using kadoka::pure_bstar::kTerminalScore;
using kadoka::pure_bstar::Options;
using kadoka::pure_bstar::SearchOutcome;
using kadoka::pure_bstar::StopReason;
using kadoka::pure_bstar::TerminalResult;

using Search = BStarIntervalSearch<std::uint64_t, int>;
using Outcome = SearchOutcome<int>;

/*
{
  "責務": { "require": "Release でも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": { "なし": "条件が真なら何もしない" },
  "エラー": { "std::runtime_error": "期待条件が偽の時" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "mix": "局面番号と種から決定的な64bit値を作る" },
  "処理": ["splitmix64 の混合を使う"],
  "引数": { "value": "局面番号", "seed": "合成木の種" },
  "戻り値": { "hash": "決定的な値" },
  "副作用": "なし"
}
*/
std::uint64_t mix(std::uint64_t value, std::uint64_t seed) {
    std::uint64_t z = value + seed * 0x9E3779B97F4A7C15ULL + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

/*
{
  "責務": { "Tree": "合成の完全木。葉の深さで Win・Loss・Draw の終局を置き、途中の局面は静的評価だけを持つ" },
  "フィールド": {
    "branching": "各局面の合法手の数（0 なら根に合法手が無い）",
    "leaf_depth": "この深さの局面を終局にする",
    "seed": "合成木の種"
  },
  "補足": ["子の番号は 番号 * branching + 手 + 1 で決まる"]
}
*/
struct Tree {
    int branching = 2;
    int leaf_depth = 2;
    std::uint64_t seed = 1;

    /*
    {
      "責務": { "child": "局面の手による子の番号を返す" },
      "引数": { "id": "親の番号", "move": "手の番号" },
      "戻り値": { "child": "子の番号" }
    }
    */
    [[nodiscard]] std::uint64_t child(std::uint64_t id, int move) const {
        return id * static_cast<std::uint64_t>(branching) + static_cast<std::uint64_t>(move) + 1U;
    }

    /*
    {
      "責務": { "leaf_result": "葉の局面の終局結果（手番側の視点）を番号から決める" },
      "引数": { "id": "局面の番号" },
      "戻り値": { "result": "Win・Loss・Draw のいずれか" }
    }
    */
    [[nodiscard]] TerminalResult leaf_result(std::uint64_t id) const {
        return static_cast<TerminalResult>(mix(id, seed) % 3U);
    }

    /*
    {
      "責務": { "callbacks": "この合成木を探索に渡す関数の組を作る" },
      "処理": [
        "合法手は 0 から branching - 1 の番号",
        "終局は path の長さが leaf_depth + 1 の時だけ置く",
        "静的評価は番号から決まる整数値"
      ],
      "戻り値": { "callbacks": "探索に渡す関数の組" }
    }
    */
    [[nodiscard]] Callbacks<std::uint64_t, int> callbacks() const {
        Callbacks<std::uint64_t, int> result;
        const Tree copy = *this;
        result.legal_moves = [copy](const std::uint64_t&) {
            std::vector<int> moves;
            for (int move = 0; move < copy.branching; ++move)
                moves.push_back(move);
            return moves;
        };
        result.apply = [copy](const std::uint64_t& id, const int& move) { return copy.child(id, move); };
        result.terminal = [copy](const std::vector<std::uint64_t>& path) -> std::optional<TerminalResult> {
            if (static_cast<int>(path.size()) - 1 == copy.leaf_depth)
                return copy.leaf_result(path.back());
            return std::nullopt;
        };
        result.evaluate = [copy](const std::uint64_t& id) {
            return static_cast<double>(mix(id, copy.seed + 7U) % 201U) - 100.0;
        };
        return result;
    }
};

/*
{
  "責務": { "terminal_value": "終局の結果を、深さに応じた手番側の視点の値にする" },
  "処理": ["勝ちは kTerminalScore - 深さ、負けはその符号反転、引き分けは 0"],
  "引数": { "result": "終局結果", "depth": "根からの深さ" },
  "戻り値": { "value": "手番側の視点の値" },
  "副作用": "なし"
}
*/
double terminal_value(TerminalResult result, int depth) {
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
  "責務": { "reference_value": "合成木の完全な minimax の値を、手番側の視点で求める（基準）" },
  "処理": ["葉の深さなら終局の値、そうでなければ子の値の符号反転の最大"],
  "引数": { "tree": "合成木", "id": "局面の番号", "depth": "根からの深さ" },
  "戻り値": { "value": "手番側の視点の値" },
  "副作用": "なし"
}
*/
double reference_value(const Tree& tree, std::uint64_t id, int depth) {
    if (depth == tree.leaf_depth)
        return terminal_value(tree.leaf_result(id), depth);
    double best = -std::numeric_limits<double>::infinity();
    for (int move = 0; move < tree.branching; ++move)
        best = std::max(best, -reference_value(tree, tree.child(id, move), depth + 1));
    return best;
}

/*
{
  "責務": { "reference_best": "合成木の根の完全な minimax で最善手を選ぶ（同点は番号の小さい方）" },
  "引数": { "tree": "合成木" },
  "戻り値": { "move": "最善手の番号（合法手が無ければ -1）" },
  "副作用": "なし"
}
*/
int reference_best(const Tree& tree) {
    int best_move = -1;
    double best = -std::numeric_limits<double>::infinity();
    for (int move = 0; move < tree.branching; ++move) {
        const double value = -reference_value(tree, tree.child(1, move), 1);
        if (value > best) {
            best = value;
            best_move = move;
        }
    }
    return best_move;
}

/*
{
  "責務": { "run_tree": "合成木の根で区間探索を1回実行する" },
  "引数": { "tree": "合成木", "options": "探索の上限" },
  "戻り値": { "outcome": "探索の結果" },
  "副作用": "なし"
}
*/
Outcome run_tree(const Tree& tree, const Options& options) {
    return Search::search(1U, tree.callbacks(), options);
}

/*
{
  "責務": { "is_legal_move": "手番号が合成木の根の合法手（0 以上 branching 未満）かを確かめる" },
  "引数": { "tree": "合成木", "move": "手番号" },
  "戻り値": { "legal": "合法手なら true" },
  "副作用": "なし"
}
*/
bool is_legal_move(const Tree& tree, const Outcome& outcome) {
    return outcome.best_move.has_value() && *outcome.best_move >= 0 && *outcome.best_move < tree.branching;
}

/*
{
  "責務": { "test_exact_agreement": "完全に展開された合成木で、証明と宣言された結果が minimax と一致することを確かめる" },
  "処理": [
    "深さ1の木は必ず証明されることを確かめる",
    "深さ2・3を含む多数の木で、証明と宣言された結果だけが minimax と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "不一致や証明の欠落があった時" }
}
*/
void test_exact_agreement() {
    Options options;
    options.expansion_budget = 100000;
    options.empirical_half_width = 0.0;
    int proven_count = 0;
    for (std::uint64_t seed = 1; seed <= 40; ++seed) {
        for (int branching = 1; branching <= 3; ++branching) {
            for (int leaf_depth = 1; leaf_depth <= 3; ++leaf_depth) {
                Tree tree;
                tree.branching = branching;
                tree.leaf_depth = leaf_depth;
                tree.seed = seed;
                options.max_depth = leaf_depth;
                const Outcome outcome = run_tree(tree, options);
                if (leaf_depth == 1) {
                    require(outcome.proven, "depth 1 tree must be proven");
                }
                if (outcome.proven) {
                    proven_count += 1;
                    require(outcome.best_move.has_value() && *outcome.best_move == reference_best(tree),
                            "proven best move must match minimax");
                    const double expected = -reference_value(tree, tree.child(1, *outcome.best_move), 1);
                    require(std::fabs(outcome.value - expected) < 1e-9, "proven value must match minimax");
                }
            }
        }
    }
    require(proven_count > 0, "some trees must be proven");
}

/*
{
  "責務": { "test_terminal_priority": "悪い終局を避け、良い終局を選ぶ（符号の向きと終局の優先）を確かめる" },
  "処理": [
    "根の手0は子を手番側の勝ちにする（根には負け）",
    "根の手1は子を手番側の負けにする（根には勝ち）",
    "手1を選び、根視点の値が kTerminalScore - 1 で、証明されることを確かめる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "符号または終局の扱いが誤っている時" }
}
*/
void test_terminal_priority() {
    Callbacks<int, int> callbacks;
    callbacks.legal_moves = [](const int&) { return std::vector<int>{0, 1}; };
    callbacks.apply = [](const int& state, const int& move) { return state * 10 + move; };
    callbacks.terminal = [](const std::vector<int>& path) -> std::optional<TerminalResult> {
        if (path.size() != 2)
            return std::nullopt;
        return path.back() == 10 ? TerminalResult::Win : TerminalResult::Loss;
    };
    callbacks.evaluate = [](const int&) { return 0.0; };
    Options options;
    options.max_depth = 1;
    options.expansion_budget = 100;
    const SearchOutcome<int> outcome = BStarIntervalSearch<int, int>::search(1, callbacks, options);
    require(outcome.best_move.has_value() && *outcome.best_move == 1, "must choose the move that wins for the root");
    require(outcome.proven, "terminal-only root must be proven");
    require(std::fabs(outcome.value - (kTerminalScore - 1.0)) < 1e-9, "root value must be the win score");
}

/*
{
  "責務": { "test_empirical_is_not_proof": "経験的区間だけで分離しても、証明を宣言しないことを確かめる" },
  "処理": [
    "幅 0 の経験的区間で、子の評価が根の手1を有利にする",
    "分離で止まるが、proven は false のままにする"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "経験的区間で証明を宣言した時" }
}
*/
void test_empirical_is_not_proof() {
    Callbacks<int, int> callbacks;
    callbacks.legal_moves = [](const int&) { return std::vector<int>{0, 1}; };
    callbacks.apply = [](const int& state, const int& move) { return state * 10 + move; };
    callbacks.terminal = [](const std::vector<int>&) -> std::optional<TerminalResult> { return std::nullopt; };
    callbacks.evaluate = [](const int& state) { return state % 10 == 0 ? 10.0 : -5.0; };
    Options options;
    options.max_depth = 2;
    options.expansion_budget = 100;
    options.empirical_half_width = 0.0;
    const SearchOutcome<int> outcome = BStarIntervalSearch<int, int>::search(1, callbacks, options);
    require(outcome.best_move.has_value() && *outcome.best_move == 1, "empirical separation must choose move 1");
    require(outcome.stop == StopReason::Separated, "empirical separation must stop as separated");
    require(!outcome.proven, "empirical interval must not be declared as proof");
}

/*
{
  "責務": { "test_budget_and_fallback": "展開回数の上限と停止時の合法 fallback を確かめる" },
  "処理": [
    "予算 0 でも根の展開で合法手を確保し、その手を返す",
    "予算 2 では展開回数が予算を超えず、返す手は合法手"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "上限の扱いや合法 fallback が誤っている時" }
}
*/
void test_budget_and_fallback() {
    Tree tree;
    tree.branching = 3;
    tree.leaf_depth = 3;
    tree.seed = 5;
    Options options;
    options.max_depth = 3;
    options.expansion_budget = 0;
    const Outcome zero = run_tree(tree, options);
    require(zero.expansions == 1, "budget 0 must keep only the root expansion");
    require(is_legal_move(tree, zero), "budget 0 must return a legal move");
    require(zero.stop == StopReason::NodeBudget || zero.stop == StopReason::Separated, "budget 0 stop reason");

    options.expansion_budget = 2;
    const Outcome two = run_tree(tree, options);
    require(two.expansions <= 2, "expansions must not exceed the budget");
    require(is_legal_move(tree, two), "budget 2 must return a legal move");
    if (two.stop == StopReason::NodeBudget)
        require(two.expansions == 2, "node budget stop must use the whole budget");
}

/*
{
  "責務": { "test_heap_measurement": "木の消費量（ヒープの増分）が測定でき、展開を増やすと増えることを確かめる（Issue #553）" },
  "処理": [
    "同じ合成木で展開上限を小さい値と大きい値にして探索し、測定の有無を比べる",
    "測定できる環境では、大きい上限の増分が正で小さい上限の増分以上であることを確かめる",
    "測定できない環境では、増分が 0 で測定済みフラグが false であることを確かめる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "測定の値が期待と一致しない時" }
}
*/
void test_heap_measurement() {
    Tree tree;
    tree.branching = 3;
    tree.leaf_depth = 3;
    tree.seed = 7;
    Options small;
    small.max_depth = 3;
    small.expansion_budget = 2;
    Options large = small;
    large.expansion_budget = 20;
    const Outcome few = run_tree(tree, small);
    const Outcome many = run_tree(tree, large);
    if (!many.heap_measured) {
        require(many.tree_heap_bytes == 0 && few.tree_heap_bytes == 0, "unmeasured heap must report 0 bytes");
        return;
    }
    require(many.tree_heap_bytes > 0, "a larger tree must use heap bytes");
    require(many.tree_heap_bytes >= few.tree_heap_bytes, "more expansions must not use less heap");
}

/*
{
  "責務": { "test_cancel": "取り消し要求で止まり、合法手を返すことを確かめる" },
  "処理": ["取り消しフラグを立てて探索し、停止理由と合法手を確かめる"],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "取り消しが効かない時" }
}
*/
void test_cancel() {
    Tree tree;
    tree.branching = 3;
    tree.leaf_depth = 3;
    tree.seed = 9;
    std::atomic<bool> cancelled{true};
    Options options;
    options.max_depth = 3;
    options.expansion_budget = 100000;
    options.cancel = &cancelled;
    const Outcome outcome = run_tree(tree, options);
    require(outcome.stop == StopReason::Cancelled, "cancel flag must stop the search");
    require(outcome.expansions == 1, "cancel before the first step must keep only the root expansion");
    require(is_legal_move(tree, outcome), "cancelled search must return a legal move");
}

/*
{
  "責務": { "test_determinism_and_no_moves": "同じ入力で同じ結果になり、合法手が無い局面では最善手を返さないことを確かめる" },
  "処理": [
    "同じ合成木と予算を2回探索し、手・展開回数・値・停止理由が一致することを確かめる",
    "合法手の無い根では最善手が空で、停止理由が Exhausted になることを確かめる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "結果が一致しない、または合法手の無い扱いが誤っている時" }
}
*/
void test_determinism_and_no_moves() {
    Tree tree;
    tree.branching = 3;
    tree.leaf_depth = 3;
    tree.seed = 11;
    Options options;
    options.max_depth = 3;
    options.expansion_budget = 300;
    const Outcome first = run_tree(tree, options);
    const Outcome second = run_tree(tree, options);
    require(first.best_move == second.best_move && first.expansions == second.expansions &&
                first.value == second.value && first.stop == second.stop && first.proven == second.proven,
            "same input must give the same result");

    Tree empty = tree;
    empty.branching = 0;
    const Outcome none = run_tree(empty, options);
    require(!none.best_move.has_value(), "no legal move must give no best move");
    require(none.stop == StopReason::Exhausted, "no legal move must stop as exhausted");
    require(none.expansions == 1, "no legal move must keep only the root expansion");
}

/*
{
  "責務": { "test_options_validation": "範囲外の上限を例外で拒否することを確かめる" },
  "処理": ["深さ 0、負の経験的幅、非有限の経験的幅が例外になることを確かめる"],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "範囲外の値が受け入れられた時" }
}
*/
void test_options_validation() {
    Tree tree;
    Options bad_depth;
    bad_depth.max_depth = 0;
    bool rejected = false;
    try {
        (void)run_tree(tree, bad_depth);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "max_depth 0 must be rejected");

    for (const double width : {-1.0, std::numeric_limits<double>::quiet_NaN()}) {
        Options bad_width;
        bad_width.empirical_half_width = width;
        rejected = false;
        try {
            (void)run_tree(tree, bad_width);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid empirical half width must be rejected");
    }
}

/*
{
  "責務": { "test_calibration": "経験的区間の幅の校正（分位点・空・範囲外）を確かめる" },
  "処理": [
    "誤差が空なら fallback を返す",
    "1..5 の 0.8 分位点は 4、0.5 分位点は 3、1.0 分位点は 5",
    "分位点 0 は例外になる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "校正の結果が誤っている時" }
}
*/
void test_calibration() {
    require(calibrate_half_width({}, 0.8, 300.0) == 300.0, "empty errors must give the fallback");
    const std::vector<double> errors{5.0, 1.0, 4.0, 2.0, 3.0};
    require(calibrate_half_width(errors, 0.8, 0.0) == 4.0, "0.8 quantile must be 4");
    require(calibrate_half_width(errors, 0.5, 0.0) == 3.0, "0.5 quantile must be 3");
    require(calibrate_half_width(errors, 1.0, 0.0) == 5.0, "1.0 quantile must be 5");
    bool rejected = false;
    try {
        (void)calibrate_half_width(errors, 0.0, 0.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "quantile 0 must be rejected");
}

/*
{
  "責務": { "test_core_engine": "Core の初期局面で、合法手を返し、Registry 参加者が作れることを確かめる" },
  "処理": [
    "名前と履歴つきの扱いを確かめる",
    "初期局面を展開回数 200 で探索し、返した手が合法手の USI 文字列に含まれることを確かめる",
    "同じ探索を2回行い、手と情報が一致することを確かめる",
    "既定設定の参加者情報の ID が空でなく、深さ 0 が例外になることを確かめる"
  ],
  "引数": {},
  "戻り値": { "なし": "失敗時は例外を投げる" },
  "エラー": { "std::runtime_error": "Core 接続の結果が誤っている時" }
}
*/
void test_core_engine() {
    using kadoka::pure_bstar::make_registry_participant;
    using kadoka::pure_bstar::PureBStarConfig;
    using kadoka::pure_bstar::PureBStarIntervalEngine;

    PureBStarIntervalEngine engine;
    require(engine.name() == "pure_bstar_interval_search", "engine name must match the registry family");
    require(engine.history_aware(), "engine must be history aware");

    const kadoka::shogi::Position start = kadoka::shogi::Position::startpos();
    std::vector<std::string> legal_usi;
    for (const kadoka::shogi::Move& move : kadoka::shogi::generate_legal_moves(start))
        legal_usi.push_back(kadoka::shogi::move_to_usi(move));
    kadoka::shogi::SearchLimits limits;
    limits.node_limit = 200;
    const kadoka::shogi::SearchResult first = engine.search(start, limits);
    const std::string usi = kadoka::shogi::move_to_usi(first.best_move);
    require(std::find(legal_usi.begin(), legal_usi.end(), usi) != legal_usi.end(),
            "searched move must be legal in the start position");
    require(first.info.find("proven=") != std::string::npos, "info must report the proof flag");
    const kadoka::shogi::SearchResult second = engine.search(start, limits);
    // 木の消費量（ヒープの増分）は実行の環境で揺れるため、比べる情報から外す（Issue #553）
    const auto without_heap = [](const std::string& info) {
        const std::size_t begin = info.find(" tree_heap_bytes=");
        const std::size_t end = info.find(" lower=");
        if (begin == std::string::npos || end == std::string::npos || end < begin)
            return info;
        return info.substr(0, begin) + info.substr(end);
    };
    require(kadoka::shogi::move_to_usi(second.best_move) == usi &&
                without_heap(second.info) == without_heap(first.info),
            "same search must give the same move and info");
    require(first.info.find("heap_measured=") != std::string::npos, "info must report the heap measurement flag");

    const auto participant = make_registry_participant(PureBStarConfig{});
    require(!participant.id.value.empty(), "participant id must not be empty");
    require(participant.family == "pure_bstar_interval_search", "participant family must match");
    PureBStarConfig bad;
    bad.max_depth = 0;
    bool rejected = false;
    try {
        (void)make_registry_participant(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "max_depth 0 must be rejected by the registry participant");
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, void (*)()>> tests{
        {"exact_agreement", test_exact_agreement},
        {"terminal_priority", test_terminal_priority},
        {"empirical_is_not_proof", test_empirical_is_not_proof},
        {"budget_and_fallback", test_budget_and_fallback},
        {"heap_measurement", test_heap_measurement},
        {"cancel", test_cancel},
        {"determinism_and_no_moves", test_determinism_and_no_moves},
        {"options_validation", test_options_validation},
        {"calibration", test_calibration},
        {"core_engine", test_core_engine},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            failures += 1;
            std::cout << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
