#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/stardust/match_plan.hpp"
#include "kadoka/stardust/specimen_archive.hpp"
#include "kadoka/stardust/stardust_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchResult;
using namespace kadoka::stardust;

/*
{
  "責務": "expect: 失敗した契約検証を、理由と共にテスト失敗へ変換する",
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "処理": ["1: 条件が偽なら例外を送出する"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "条件が偽の時" }
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "throws: 関数が std::invalid_argument を投げるかを調べる",
  "引数": { "action": "調べる処理" },
  "戻り値": { "thrown": "std::invalid_argument を投げたか" },
  "処理": ["1: 処理を実行し、invalid_argument なら true にする"],
  "副作用": "action の副作用に従う",
  "エラー": "なし（他の例外は呼び出し側へ伝わる）"
}
*/
template <typename Action> bool throws(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": "make_specimen: 試験用の標本を作る",
  "引数": { "id": "標本の識別子", "material_percent": "駒の重み%", "mobility_weight": "手数の重み" },
  "戻り値": { "specimen": "方策だけを入れた標本（対局記録は空）" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
Specimen make_specimen(const std::string& id, int material_percent, int mobility_weight) {
    Specimen specimen;
    specimen.id = id;
    specimen.params = StrategyParams{material_percent, mobility_weight};
    return specimen;
}

/*
{
  "責務": "is_legal_move: 指し手が合法手の一覧に含まれるかを調べる",
  "引数": { "legal": "合法手の一覧", "move": "調べる指し手" },
  "戻り値": { "found": "含まれるか" },
  "処理": ["1: 一覧を順に比べる"],
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_legal_move(const std::vector<Move>& legal, const Move& move) {
    return std::any_of(legal.begin(), legal.end(), [&move](const Move& candidate) {
        return candidate.from == move.from && candidate.to == move.to && candidate.drop_piece == move.drop_piece &&
               candidate.promote == move.promote;
    });
}

/*
{
  "責務": "test_difficulty_and_describe: 難度の区分・記述子の区分・範囲外の拒否を検証する",
  "処理": ["1: 難度の境界値を確かめる", "2: 戦型・攻守の区分の境界を確かめる", "3: 範囲外の入力が拒否されることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_difficulty_and_describe() {
    expect(difficulty_bin(0) == 0 && difficulty_bin(20) == 0, "legal count 20 or less must be bin 0");
    expect(difficulty_bin(21) == 1 && difficulty_bin(50) == 1, "legal counts 21 to 50 must be bin 1");
    expect(difficulty_bin(51) == 2, "legal count 51 or more must be bin 2");
    expect(throws([] { (void)difficulty_bin(-1); }), "negative legal count must be rejected");

    const Descriptor base = describe(StrategyParams{100, 0}, 1);
    expect(base.style == 0 && base.attack == 1 && base.difficulty == 1, "default params must map to the middle attack");
    expect(describe(StrategyParams{100, 8}, 0).style == 1, "mobility 8 must start style bin 1");
    expect(describe(StrategyParams{100, 30}, 0).style == 3, "mobility 30 must be style bin 3");
    expect(describe(StrategyParams{89, 0}, 0).attack == 0, "material 89 must be the attack bin");
    expect(describe(StrategyParams{90, 0}, 0).attack == 1, "material 90 must be the middle bin");
    expect(describe(StrategyParams{110, 0}, 0).attack == 1, "material 110 must be the middle bin");
    expect(describe(StrategyParams{111, 0}, 0).attack == 2, "material 111 must be the defense bin");

    expect(throws([] { (void)describe(StrategyParams{49, 0}, 0); }), "material below 50 must be rejected");
    expect(throws([] { (void)describe(StrategyParams{151, 0}, 0); }), "material above 150 must be rejected");
    expect(throws([] { (void)describe(StrategyParams{100, 31}, 0); }), "mobility above 30 must be rejected");
    expect(throws([] { (void)describe(StrategyParams{100, 0}, 3); }), "difficulty out of range must be rejected");
}

/*
{
  "責務": "test_cell_index: 36区画の番号が全て異なり、範囲内にあることを検証する",
  "処理": ["1: 全ての軸の組み合わせの番号を集める", "2: 番号の数が区画数と一致し、最大が区画数未満であることを確かめる", "3: 範囲外の軸が拒否されることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_cell_index() {
    std::set<std::size_t> indices;
    for (int difficulty = 0; difficulty < kDifficultyBins; ++difficulty) {
        for (int style = 0; style < kStyleBins; ++style) {
            for (int attack = 0; attack < kAttackBins; ++attack) {
                indices.insert(cell_index(Descriptor{style, attack, difficulty}));
            }
        }
    }
    expect(indices.size() == kCellCount, "all descriptor combinations must map to distinct cells");
    expect(*indices.rbegin() == kCellCount - 1, "cell indices must cover 0 to kCellCount - 1");
    expect(throws([] { (void)cell_index(Descriptor{kStyleBins, 0, 0}); }), "style out of range must be rejected");
}

/*
{
  "責務": "test_quality_and_selection_by_opponent: 品質の縮みと、相手ごとの選択を検証する",
  "処理": [
    "1: 対局が無い時の品質が0.5になることを確かめる",
    "2: 勝ちが多いほど品質が上がることを確かめる",
    "3: 相手ごとの品質が、相手に応じて別の標本を選ぶことを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_quality_and_selection_by_opponent() {
    expect(quality(Record{}) == 0.5, "an empty record must have quality 0.5");
    expect(quality(Record{10, 0, 0}) == 0.75, "10 wins with K=10 must give 0.75");
    expect(quality(Record{0, 0, 10}) == 0.25, "10 losses with K=10 must give 0.25");
    expect(throws([] { (void)quality(Record{}, 0.0); }), "non-positive K must be rejected");

    SpecimenArchive archive;
    const Descriptor cell_x = describe(StrategyParams{100, 0}, 0);
    const Descriptor cell_y = describe(StrategyParams{100, 8}, 0);
    expect(archive.offer(make_specimen("X", 100, 0), cell_x), "empty cell must accept a specimen");
    expect(archive.offer(make_specimen("Y", 100, 8), cell_y), "empty cell must accept a specimen");
    for (int i = 0; i < 10; ++i) {
        archive.record_result(cell_x, "A", Outcome::Win);
        archive.record_result(cell_x, "B", Outcome::Loss);
        archive.record_result(cell_y, "A", Outcome::Loss);
        archive.record_result(cell_y, "B", Outcome::Win);
    }
    const auto for_a = archive.select(0, "A");
    const auto for_b = archive.select(0, "B");
    expect(for_a && for_a->id == "X", "against A the specimen with the wins against A must be selected");
    expect(for_b && for_b->id == "Y", "against B the specimen with the wins against B must be selected");
    expect(archive.select(0, "")->id == "X" || archive.select(0, "")->id == "Y",
           "without an opponent a specimen must still be selected");
}

/*
{
  "責務": "test_archive_replacement_and_fallback: 区画の置き換え、同点の扱い、区画が空の時の fallback を検証する",
  "処理": [
    "1: 空の区画に入ること、同点は残すこと、厳密に高い候補だけが置き換えることを確かめる",
    "2: 記録が無い区画への記録は無視されることを確かめる",
    "3: 同じ難度に標本が無い時、他の難度の標本が使われることを確かめる",
    "4: 標本箱が空なら何も選ばれないことを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_archive_replacement_and_fallback() {
    SpecimenArchive archive;
    const Descriptor cell = describe(StrategyParams{100, 0}, 2);
    expect(!archive.record_result(cell, "A", Outcome::Win), "recording on an empty cell must be ignored");
    expect(archive.select(2, "") == std::nullopt, "an empty archive must select nothing");

    Specimen first = make_specimen("first", 100, 0);
    first.total = Record{5, 0, 5};
    expect(archive.offer(first, cell), "empty cell must accept the first specimen");

    Specimen tie = make_specimen("tie", 100, 0);
    tie.total = Record{5, 0, 5};
    expect(!archive.offer(tie, cell) && archive.cell(cell)->id == "first", "an equal candidate must not replace");

    Specimen better = make_specimen("better", 100, 0);
    better.total = Record{9, 0, 1};
    expect(archive.offer(better, cell) && archive.cell(cell)->id == "better",
           "a strictly better candidate must replace the incumbent");

    Specimen worse = make_specimen("worse", 100, 0);
    worse.total = Record{1, 0, 9};
    expect(!archive.offer(worse, cell), "a worse candidate must not replace");

    Specimen nameless = make_specimen("", 100, 0);
    expect(throws([&archive, &nameless, &cell] { (void)archive.offer(nameless, cell); }),
           "an empty specimen id must be rejected");

    expect(archive.record_result(cell, "A", Outcome::Draw), "recording on a filled cell must succeed");
    expect(archive.cell(cell)->total.draws == 1 && archive.cell(cell)->by_opponent.at("A").draws == 1,
           "a result must update both the total and the opponent record");

    const auto other_difficulty = archive.select(0, "");
    expect(other_difficulty && other_difficulty->id == "better",
           "with no specimen in the same difficulty the fallback must select from other difficulties");
    expect(archive.filled_count() == 1, "one filled cell must be counted");
}

/*
{
  "責務": "test_engine_adapter: 標本箱が空の時の fallback、詰みの局面、予算切れ、標本の利用、決定性を検証する",
  "処理": [
    "1: 空の標本箱で既定の方策を使い、合法手を返すことを確かめる",
    "2: 合法手が無い局面で no_legal_moves を返すことを確かめる",
    "3: 予算が極小の時に合法fallbackを返すことを確かめる",
    "4: 同じ入力で同じ結果になることを確かめる",
    "5: 難度に合う標本があれば、その方策を使うことを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_engine_adapter() {
    const Position start = Position::startpos();
    const auto legal = kadoka::shogi::generate_legal_moves(start);

    StardustSpecimenEngine empty_engine{SpecimenArchive{}};
    const SearchResult first = empty_engine.search(start, SearchLimits{});
    expect(is_legal_move(legal, first.best_move), "the default strategy must return a legal move");
    expect(first.info.find("specimen=default") != std::string::npos, "an empty archive must use the default strategy");
    expect(first.nodes > 0, "a normal search must count nodes");

    const SearchResult again = empty_engine.search(start, SearchLimits{});
    expect(again.best_move.from == first.best_move.from && again.best_move.to == first.best_move.to &&
               again.score_cp == first.score_cp,
           "the same position and limits must give the same result");

    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    const SearchResult none = empty_engine.search(mated, SearchLimits{});
    expect(none.info == "stardust_specimen no_legal_moves", "a position without legal moves must say so");
    expect(none.score_cp == -kadoka::alpha_beta::kMateScore, "a position without legal moves must be a mate score");

    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult fallback = empty_engine.search(start, tiny);
    expect(is_legal_move(legal, fallback.best_move), "the fallback move must be legal");
    expect(fallback.info.find("stop=fallback") != std::string::npos, "a tiny budget must use the fallback");

    SpecimenArchive archive;
    // 開始局面の合法手数は30（難度1）。駒の重みを高くし、手数の重みを最大にした標本を入れる
    const Specimen elite = make_specimen("elite", 150, 30);
    expect(archive.offer(elite, describe(elite.params, difficulty_bin(static_cast<int>(legal.size())))),
           "the elite must be stored in the difficulty cell of the start position");
    StardustSpecimenEngine engine{archive};
    const StrategyChoice choice = engine.choose(start);
    expect(choice.specimen && choice.specimen->id == "elite",
           "the engine must choose the elite of the same difficulty");
    expect(choice.params.material_percent == 150 && choice.params.mobility_weight == 30,
           "the chosen params must be those of the elite");
    const SearchResult with_elite = engine.search(start, SearchLimits{});
    expect(is_legal_move(legal, with_elite.best_move), "the elite strategy must return a legal move");
    expect(with_elite.info.find("specimen=elite") != std::string::npos, "the info must name the chosen specimen");
}

/*
{
  "責務": "test_invalid_limits_and_time_budget: 0 の制限は既定値に置き換えられ、時間 0 は最初のノードで打ち切ることを検証する",
  "処理": [
    "1: depth_limit = 0 と node_limit = 0 で、既定値に置き換えて完了することを確かめる",
    "2: 時間上限 0 で、ノード数が1以下の fallback になることを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_invalid_limits_and_time_budget() {
    const Position start = Position::startpos();
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    StardustSpecimenEngine engine{SpecimenArchive{}};

    SearchLimits zero_limits;
    zero_limits.depth_limit = 0;
    zero_limits.node_limit = 0;
    const SearchResult replaced = engine.search(start, zero_limits);
    expect(is_legal_move(legal, replaced.best_move), "replaced limits must still return a legal move");
    expect(replaced.info.find("stop=completed") != std::string::npos,
           "depth_limit 0 and node_limit 0 must be replaced by the defaults and complete the search");
    expect(replaced.depth == 2u, "depth_limit 0 must be replaced by minimax_depth");

    SearchLimits no_time;
    no_time.time_limit = std::chrono::milliseconds(0);
    const SearchResult timed = engine.search(start, no_time);
    expect(is_legal_move(legal, timed.best_move), "a zero time budget must still return a legal move");
    expect(timed.info.find("stop=fallback") != std::string::npos, "a zero time budget must stop at once");
    expect(timed.nodes <= 1, "a zero time budget must not search beyond the first node");
}

/*
{
  "責務": "test_cancel: 中断要求で探索が合法手を返して止まり、取消後は同じ結果に戻ることを検証する",
  "処理": [
    "1: 中断を要求した状態で探索し、ノードを使わず stop=cancel で合法手を返すことを確かめる",
    "2: 中断を取り消して探索し、停止理由が completed になることを確かめる",
    "3: 取消後の結果が中断前の通常探索と同じになることを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_cancel() {
    const Position start = Position::startpos();
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    StardustSpecimenEngine engine{SpecimenArchive{}};

    const SearchResult normal = engine.search(start, SearchLimits{});

    engine.request_cancel();
    const SearchResult cancelled = engine.search(start, SearchLimits{});
    expect(is_legal_move(legal, cancelled.best_move), "a cancelled search must still return a legal move");
    expect(cancelled.info.find("stop=cancel") != std::string::npos, "a cancelled search must report stop=cancel");
    expect(cancelled.nodes == 0, "a search cancelled before the start must not count any node");

    engine.clear_cancel();
    const SearchResult resumed = engine.search(start, SearchLimits{});
    expect(resumed.info.find("stop=completed") != std::string::npos, "a search after clear_cancel must complete");
    expect(resumed.best_move.from == normal.best_move.from && resumed.best_move.to == normal.best_move.to &&
               resumed.score_cp == normal.score_cp,
           "a search after clear_cancel must match the normal result");
}

/*
{
  "責務": "test_options_and_registry: 設定の拒否と、Registry 個体の作成・登録・重複拒否・digest による ID の変化を検証する",
  "処理": [
    "1: 不正な設定（深さ0、ノード上限0）が拒否されることを確かめる",
    "2: 個体が検証を通り、sha256 の ID を持つことを確かめる",
    "3: 登録できて、重複が拒否されることを確かめる",
    "4: 標本箱の内容が変わると個体の ID も変わることを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_options_and_registry() {
    StardustOptions shallow;
    shallow.minimax_depth = 0;
    expect(throws([&shallow] { StardustSpecimenEngine rejected{SpecimenArchive{}, shallow}; }),
           "minimax_depth below 1 must be rejected");
    StardustOptions no_budget;
    no_budget.default_node_limit = 0;
    expect(throws([&no_budget] { StardustSpecimenEngine rejected{SpecimenArchive{}, no_budget}; }),
           "default_node_limit below 1 must be rejected");

    SpecimenArchive archive;
    const auto participant = make_stardust_participant(archive);
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
    expect(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    expect(found != nullptr && found->family == kStardustSpecimenId,
           "registry must find the stardust_specimen participant");
    expect(throws([&registry, &participant] { registry.register_participant(participant); }),
           "registry must reject a duplicate participant");

    SpecimenArchive filled;
    expect(filled.offer(make_specimen("elite", 100, 0), describe(StrategyParams{100, 0}, 0)),
           "a filled archive must accept a specimen");
    const auto changed = make_stardust_participant(filled);
    expect(changed.id.value != participant.id.value, "changing the archive must change the participant id");
}

/*
{
  "責務": "test_match_plan: 先後交換の対局計画と未見相手の切り分けを検証する（#556）",
  "処理": [
    "1: 件数が標本数×相手数×回数×2 で、各組で先手と後手が同数になることを確かめる",
    "2: 空の入力と回数 0 が invalid_argument になることを確かめる",
    "3: 未見相手の切り分けで、順序の保持・重複の除去・既知の相手の除外を確かめる"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証が偽なら expect が std::runtime_error を投げる"
}
*/
void test_match_plan() {
    const std::vector<std::string> specimens{"s1", "s2"};
    const std::vector<std::string> opponents{"a", "b", "c"};
    const auto plan = make_color_swapped_plan(specimens, opponents, 2);
    expect(plan.size() == 2 * 3 * 2 * 2, "plan size must be specimens*opponents*rounds*2");

    int black_count = 0;
    for (const auto& game : plan) {
        black_count += game.specimen_is_black ? 1 : 0;
    }
    expect(black_count * 2 == static_cast<int>(plan.size()), "each game pair must have one black and one white game");

    // 同じ組の先後が対になって並ぶことを確かめる
    expect(plan[0].specimen_id == "s1" && plan[0].opponent_id == "a" && plan[0].specimen_is_black,
           "the first game must be specimen black against the first opponent");
    expect(plan[1].specimen_id == "s1" && plan[1].opponent_id == "a" && !plan[1].specimen_is_black,
           "the second game must be specimen white against the same opponent");

    // 同じ入力からは同じ計画が得られる（決定性）
    const auto again = make_color_swapped_plan(specimens, opponents, 2);
    expect(again.size() == plan.size() && std::equal(plan.begin(), plan.end(), again.begin(),
                                                     [](const MatchGame& x, const MatchGame& y) {
                                                         return x.specimen_id == y.specimen_id &&
                                                                x.opponent_id == y.opponent_id &&
                                                                x.specimen_is_black == y.specimen_is_black;
                                                     }),
           "the same input must give the same plan");

    expect(throws([] { (void)make_color_swapped_plan({}, {"a"}, 1); }), "empty specimens must be rejected");
    expect(throws([] { (void)make_color_swapped_plan({"s"}, {}, 1); }), "empty opponents must be rejected");
    expect(throws([] { (void)make_color_swapped_plan({"s"}, {"a"}, 0); }), "rounds_per_pair 0 must be rejected");

    const auto split = split_unseen_opponents({"a", "b", "a", "c", "d"}, {"c", "a", "x"});
    expect((split.seen == std::vector<std::string>{"a", "c"}), "seen must keep order, drop duplicates and unknown ids");
    expect((split.unseen == std::vector<std::string>{"b", "d"}), "unseen must keep order and drop duplicates");

    const auto none_seen = split_unseen_opponents({"a"}, {});
    expect(none_seen.seen.empty() && none_seen.unseen == std::vector<std::string>{"a"},
           "with no seen opponents every opponent must be unseen");

    // 先後の視点から標本側の結果への変換
    expect(specimen_outcome(GameResult::BlackWin, true) == Outcome::Win, "black win must be a win for a black specimen");
    expect(specimen_outcome(GameResult::BlackWin, false) == Outcome::Loss, "black win must be a loss for a white specimen");
    expect(specimen_outcome(GameResult::WhiteWin, true) == Outcome::Loss, "white win must be a loss for a black specimen");
    expect(specimen_outcome(GameResult::WhiteWin, false) == Outcome::Win, "white win must be a win for a white specimen");
    expect(specimen_outcome(GameResult::Draw, true) == Outcome::Draw && specimen_outcome(GameResult::Draw, false) == Outcome::Draw,
           "a draw must be a draw for either color");
    expect(throws([] { (void)specimen_outcome(static_cast<GameResult>(99), true); }),
           "an unknown GameResult must be rejected");
}

} // namespace

int main() {
    try {
        test_difficulty_and_describe();
        test_cell_index();
        test_quality_and_selection_by_opponent();
        test_archive_replacement_and_fallback();
        test_engine_adapter();
        test_invalid_limits_and_time_budget();
        test_cancel();
        test_options_and_registry();
        test_match_plan();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
