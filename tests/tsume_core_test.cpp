#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/tsume/core_tsume.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::tsume::CoreGraphSource;
using kadoka::tsume::CoreProof;
using kadoka::tsume::Cut;
using kadoka::tsume::SearchOptions;
using kadoka::tsume::SearchResult;
using kadoka::tsume::Verdict;

int g_failures = 0;

/* 条件が偽なら失敗として数え、行を表示する。 */
#define TSUME_CHECK(cond)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::cerr << __FILE__ << ":" << __LINE__ << ": " #cond "\n";                                               \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (false)

/* 予算に余裕がある深さ上限と節点数。 */
constexpr std::size_t kBudget = 20000;

/* 1手詰: 一段目の玉の頭に、歩の利きがある金を打つ。 */
constexpr const char* kMate1 = "8k/9/8P/9/9/9/9/9/9 b G 1";
/* 3手詰: 2四の龍と持駒の角。 */
constexpr const char* kMate3 = "8k/9/9/7+R1/9/9/9/9/9 b B 1";
/* 5手詰: 1三側の玉を金・歩と持駒の飛で詰める。 */
constexpr const char* kMate5 = "8k/9/6G2/9/4P4/9/9/9/9 b R 1";
/* 馬1枚の王手だけで詰まない局面（王手が反復する）。 */
constexpr const char* kCycle = "9/8k/9/7+B1/9/9/9/9/9 b - 1";

/*
{
  "責務": { "forced_mate": "探索を使わず Core の合法手だけで、plies 手以内の王手連続の詰みがあるかを全探索する（最短手数の独立確認用）" },
  "引数": { "position": "攻め側の手番の局面", "plies": "残りの手数（奇数）" },
  "戻り値": { "mate": "詰みがあれば true" }
}
*/
bool forced_mate(const Position& position, std::size_t plies) {
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        const Position next = position.after_move(move);
        if (!kadoka::shogi::is_in_check(next, next.side_to_move())) {
            continue;
        }
        const auto replies = kadoka::shogi::generate_legal_moves(next);
        if (replies.empty()) {
            return true;
        }
        if (plies < 3) {
            continue;
        }
        if (std::all_of(replies.begin(), replies.end(),
                        [&](const Move& reply) { return forced_mate(next.after_move(reply), plies - 2); })) {
            return true;
        }
    }
    return false;
}

/* USI 文字列で指した後の局面を返す。合法手でなければ例外。 */
Position play(const Position& position, const char* usi) {
    const auto move = kadoka::shogi::move_from_usi(position, usi);
    if (!move) {
        throw std::logic_error(std::string("合法手ではありません: ") + usi);
    }
    return position.after_move(*move);
}

/* 供給元の節点から、指定した USI の手の辺の先を返す。辺がなければ 0。 */
std::size_t child_of(CoreGraphSource& source, std::size_t index, const std::string& usi) {
    for (const auto& edge : source.node(index).edges) {
        if (kadoka::shogi::move_to_usi(source.move_to(edge.to)) == usi) {
            return edge.to;
        }
    }
    return 0;
}

/*
{
  "責務": { "check_mate": "局面が plies 手詰であることを、両方式の判定・再検証・最短性で確かめ、比較の行を表示する" },
  "引数": { "name": "表示名", "sfen": "局面", "plies": "期待する詰み手数（奇数）" }
}
*/
void check_mate(const char* name, const char* sfen, std::size_t plies) {
    const Position position = Position::from_sfen(sfen);
    TSUME_CHECK(forced_mate(position, plies));
    if (plies > 1) {
        TSUME_CHECK(!forced_mate(position, plies - 2));
    }
    std::printf("%-12s", name);
    for (const bool depth_first : {false, true}) {
        CoreGraphSource source({position});
        const auto start = std::chrono::steady_clock::now();
        const SearchOptions options{plies, kBudget};
        const SearchResult result = depth_first ? kadoka::tsume::df_pn_search(source, options)
                                                : kadoka::tsume::proof_number_search(source, options);
        const auto us =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
        TSUME_CHECK(result.verdict == Verdict::kProven);
        if (result.proof) {
            std::string error;
            const auto verified =
                kadoka::tsume::verify_core_proof({position}, source.core_proof(*result.proof), &error);
            TSUME_CHECK(verified == std::optional<std::size_t>{plies});
        }
        std::printf(" %s: expansions=%-6zu us=%-8lld", depth_first ? "df-pn" : "pns", result.expansions,
                    static_cast<long long>(us));
    }
    std::printf("\n");
}

/*
{
  "責務": { "solve": "局面を df-pn で探索する" },
  "引数": { "history": "対局履歴（末尾が根）", "max_plies": "深さ上限", "budget": "節点数の予算" },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult solve(const std::vector<Position>& history, std::size_t max_plies, std::size_t budget = kBudget) {
    CoreGraphSource source(history);
    return kadoka::tsume::df_pn_search(source, {max_plies, budget});
}

/*
{
  "責務": { "find_cut_node": "供給元を深さ優先で辿り、指定の打ち切りを持つ節点があるかを調べる" },
  "引数": { "source": "供給元", "index": "辿り始める節点", "cut": "探す打ち切り", "depth": "残りの深さ" },
  "戻り値": { "found": "あれば true" }
}
*/
bool find_cut_node(CoreGraphSource& source, std::size_t index, Cut cut, std::size_t depth) {
    const auto& node = source.node(index);
    if (node.cut == cut) {
        return true;
    }
    if (depth == 0) {
        return false;
    }
    return std::any_of(node.edges.begin(), node.edges.end(),
                       [&](const auto& edge) { return find_cut_node(source, edge.to, cut, depth - 1); });
}

/* 1/3/5手詰、予算切れ、王手のない不詰、逃げ切る不詰を確かめる。 */
void test_verdicts() {
    check_mate("mate_1", kMate1, 1);
    check_mate("mate_3", kMate3, 3);
    check_mate("mate_5", kMate5, 5);

    TSUME_CHECK(solve({Position::from_sfen(kMate5)}, 5, 1).verdict == Verdict::kUnknownBudget);
    const SearchResult shallow = solve({Position::from_sfen(kMate5)}, 3);
    TSUME_CHECK(shallow.verdict == Verdict::kDisproven);
    TSUME_CHECK(!shallow.limit_free);

    const SearchResult no_check = solve({Position::from_sfen("8k/9/9/9/9/9/9/9/9 b - 1")}, 5);
    TSUME_CHECK(no_check.verdict == Verdict::kDisproven);
    TSUME_CHECK(no_check.limit_free);

    const Position escape = Position::from_sfen("4k4/9/9/9/9/9/9/9/9 b G 1");
    TSUME_CHECK(!forced_mate(escape, 3));
    TSUME_CHECK(solve({escape}, 3).verdict == Verdict::kDisproven);
}

/* 打ち歩詰めと、自玉を王手に晒す王手が辺にならず、証明にも使えないことを確かめる。 */
void test_illegal_moves() {
    const Position uchifu = Position::from_sfen("7lk/9/7G1/9/9/9/9/9/9 b P 1");
    const Move pawn_drop{std::nullopt, {1, 2}, kadoka::shogi::PieceType::Pawn, false};
    const Position after = uchifu.after_move(pawn_drop);
    TSUME_CHECK(kadoka::shogi::is_in_check(after, Color::White));
    TSUME_CHECK(kadoka::shogi::generate_legal_moves(after).empty());
    CoreGraphSource source({uchifu});
    TSUME_CHECK(child_of(source, 0, "P*1b") == 0);
    CoreProof fake;
    fake.children.push_back(CoreProof{pawn_drop, {}});
    std::string error;
    TSUME_CHECK(!kadoka::tsume::verify_core_proof({uchifu}, fake, &error).has_value());
    TSUME_CHECK(!error.empty());

    const Position pinned = Position::from_sfen("4r4/9/9/9/9/9/9/4G1k2/4K4 b - 1");
    const auto pseudo = kadoka::shogi::generate_pseudo_legal_moves(pinned);
    TSUME_CHECK(std::any_of(pseudo.begin(), pseudo.end(),
                            [](const Move& m) { return kadoka::shogi::move_to_usi(m) == "5h4h"; }));
    CoreGraphSource pinned_source({pinned});
    TSUME_CHECK(child_of(pinned_source, 0, "5h4h") == 0);
}

/* 合駒が受け側の辺になり、持駒がある時だけ1手詰が崩れることを確かめる。 */
void test_interposition() {
    const Position bare = Position::from_sfen("7lk/7p1/9/9/9/9/9/9/9 b R 1");
    const Position with_gold = Position::from_sfen("7lk/7p1/9/9/9/9/9/9/9 b Rg 1");
    TSUME_CHECK(forced_mate(bare, 1));
    TSUME_CHECK(!forced_mate(with_gold, 1));
    TSUME_CHECK(solve({bare}, 1).verdict == Verdict::kProven);
    TSUME_CHECK(solve({with_gold}, 1).verdict == Verdict::kDisproven);
    CoreGraphSource source({with_gold});
    const std::size_t check = child_of(source, 0, "R*1e");
    TSUME_CHECK(check != 0);
    TSUME_CHECK(child_of(source, check, "G*1c") != 0);
}

/* 逆王手を受けた攻め側は、王手を解消しつつ王手する手だけを持つことを確かめる。 */
void test_counter_check() {
    const Position root = Position::from_sfen("8k/9/9/9/K8/9/9/9/9 b Lr 1");
    CoreGraphSource source({root});
    const std::size_t first = child_of(source, 0, "L*1f");
    TSUME_CHECK(first != 0);
    const std::size_t reply = child_of(source, first, "R*1e");
    TSUME_CHECK(reply != 0);
    TSUME_CHECK(kadoka::shogi::is_in_check(play(play(root, "L*1f"), "R*1e"), Color::Black));
    TSUME_CHECK(child_of(source, reply, "1f1e") != 0);
    const Position checked = play(play(root, "L*1f"), "R*1e");
    for (const auto& edge : source.node(reply).edges) {
        const Position next = checked.after_move(source.move_to(edge.to));
        TSUME_CHECK(!kadoka::shogi::is_in_check(next, Color::Black));
        TSUME_CHECK(kadoka::shogi::is_in_check(next, Color::White));
    }
}

/* 経路の反復と、対局履歴を含む千日手の打ち切りを確かめる。 */
void test_repetition() {
    const Position root = Position::from_sfen(kCycle);
    const SearchResult cycle = solve({root}, 63);
    TSUME_CHECK(cycle.verdict == Verdict::kDisproven);
    TSUME_CHECK(!cycle.limit_free);
    CoreGraphSource walk({root});
    TSUME_CHECK(find_cut_node(walk, 0, Cut::kRepetition, 6));

    CoreGraphSource plain({root});
    const auto& first_edge = plain.node(0).edges.front();
    const Position child = root.after_move(plain.move_to(first_edge.to));
    CoreGraphSource once({child, root});
    TSUME_CHECK(once.node(once.node(0).edges.front().to).cut == Cut::kNone);
    CoreGraphSource thrice({child, child, child, root});
    TSUME_CHECK(thrice.node(thrice.node(0).edges.front().to).cut == Cut::kRuleEnd);

    const Position mate = Position::from_sfen(kMate1);
    const SearchResult ended = solve({mate, mate, mate, mate}, 1);
    TSUME_CHECK(ended.verdict == Verdict::kDisproven);
    TSUME_CHECK(ended.limit_free);
}

/* 全応手の再検証が改ざんを拒否し、不正な入力が例外になることを確かめる。 */
void test_verification_and_inputs() {
    const Position root = Position::from_sfen(kMate3);
    CoreGraphSource source({root});
    const SearchResult result = kadoka::tsume::proof_number_search(source, {3, kBudget});
    TSUME_CHECK(result.proof.has_value());
    if (!result.proof) {
        return;
    }
    const CoreProof proof = source.core_proof(*result.proof);
    std::string error;
    TSUME_CHECK(kadoka::tsume::verify_core_proof({root}, proof, &error).has_value());
    CoreProof missing = proof;
    TSUME_CHECK(!missing.children.at(0).children.empty());
    missing.children[0].children.pop_back();
    TSUME_CHECK(!kadoka::tsume::verify_core_proof({root}, missing, &error).has_value());
    CoreProof cut_short = proof;
    cut_short.children.at(0).children.clear();
    TSUME_CHECK(!kadoka::tsume::verify_core_proof({root}, cut_short, &error).has_value());

    for (const std::vector<Position>& history :
         {std::vector<Position>{}, std::vector<Position>{Position::from_sfen("8k/9/8R/9/9/9/9/9/9 b - 1")}}) {
        bool threw = false;
        try {
            CoreGraphSource bad(history);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        TSUME_CHECK(threw);
    }
}

} // namespace

int main() {
    test_verdicts();
    test_illegal_moves();
    test_interposition();
    test_counter_check();
    test_repetition();
    test_verification_and_inputs();

    if (g_failures != 0) {
        std::cerr << "tsume_core_test: " << g_failures << " failure(s)\n";
        return 1;
    }
    std::cout << "tsume_core_test: all checks passed\n";
    return 0;
}
