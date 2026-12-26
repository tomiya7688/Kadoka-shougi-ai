#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/stardust/specimen_archive.hpp"
#include "kadoka/stardust/specimen_archive_json.hpp"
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
  "責務": "test_unseen_opponent: 未見の相手では全体の品質で標本を選ぶことを検証する",
  "処理": [
    "1: 2つの標本の全体の成績を同じにし、相手 A・B の記録を偏らせる",
    "2: 未見の相手 C では相手別の記録が無いため、全体の品質が同点になり区画番号の小さい標本が選ばれることを確かめる",
    "3: 空の相手の識別子でも、同じ標本が選ばれることを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_unseen_opponent() {
    SpecimenArchive archive;
    const Descriptor cell_x = describe(StrategyParams{100, 0}, 0);
    const Descriptor cell_y = describe(StrategyParams{100, 8}, 0);
    expect(archive.offer(make_specimen("X", 100, 0), cell_x), "empty cell must accept X");
    expect(archive.offer(make_specimen("Y", 100, 8), cell_y), "empty cell must accept Y");
    for (int i = 0; i < 10; ++i) {
        archive.record_result(cell_x, "A", Outcome::Win);
        archive.record_result(cell_x, "B", Outcome::Loss);
        archive.record_result(cell_y, "A", Outcome::Loss);
        archive.record_result(cell_y, "B", Outcome::Win);
    }
    // 全体の成績は X・Y とも 10 勝 10 敗（品質 0.5）で同点。区画番号の小さい X が選ばれる
    const auto unseen = archive.select(0, "C");
    expect(unseen && unseen->id == "X", "an unseen opponent must use the global quality and the smaller cell index");
    const auto blank = archive.select(0, "");
    expect(blank && blank->id == "X", "an empty opponent id must give the same choice as an unseen opponent");
}

/*
{
  "責務": "test_side_swap: 手番を入れ替えた同じ盤面で、評価値と選ぶ方策が同じになることを検証する",
  "処理": [
    "1: 平手の盤面を先手番と後手番で探索し、評価値が同じになることを確かめる",
    "2: 両方で同じ標本が選ばれ、合法手が返ることを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_side_swap() {
    // 平手の盤面は 180 度回転と駒の色の入れ替えで不変なので、手番だけが違う同じ盤面になる
    const Position black_to_move = Position::startpos();
    const Position white_to_move =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    const auto legal_white = kadoka::shogi::generate_legal_moves(white_to_move);
    expect(!legal_white.empty(), "the white-to-move start board must have legal moves");

    SpecimenArchive archive;
    const Specimen elite = make_specimen("elite", 150, 30);
    expect(archive.offer(elite, describe(elite.params, difficulty_bin(30))), "the elite must be stored");
    StardustSpecimenEngine engine{archive};

    const SearchResult black_result = engine.search(black_to_move, SearchLimits{});
    const SearchResult white_result = engine.search(white_to_move, SearchLimits{});
    expect(black_result.score_cp == white_result.score_cp,
           "the same board with the sides swapped must give the same score from the mover's view");
    expect(is_legal_move(legal_white, white_result.best_move), "the white-to-move search must return a legal move");
    expect(engine.choose(black_to_move).specimen && engine.choose(white_to_move).specimen &&
               engine.choose(black_to_move).specimen->id == engine.choose(white_to_move).specimen->id,
           "the same board must choose the same specimen for either side to move");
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
  "責務": "test_archive_json_round_trip: 標本箱の JSON 保存と復元が digest を保ち、不正な入力を拒否することを検証する",
  "処理": [
    "1: 対局記録のある標本を2区画に入れ、JSON に保存して復元する",
    "2: 復元後の digest_source と保存文字列が保存前と一致することを確かめる",
    "3: 形式の誤り（版、区画数、範囲外の値、未知のキー、空の id）が拒否されることを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "検証が失敗した時" }
}
*/
void test_archive_json_round_trip() {
    SpecimenArchive archive;
    Specimen elite = make_specimen("elite \"A\"", 120, 10);
    elite.total = Record{3, 1, 2};
    elite.by_opponent["opp\\1"] = Record{2, 0, 1};
    expect(archive.offer(elite, describe(StrategyParams{120, 10}, 1)), "elite must be stored before saving");
    expect(archive.offer(make_specimen("base", 100, 0), describe(StrategyParams{100, 0}, 0)),
           "base must be stored before saving");

    const std::string text = archive_to_json(archive);
    expect(text == archive_to_json(archive_from_json(text)), "a restored archive must save to the same text");
    const SpecimenArchive restored = archive_from_json(text);
    expect(restored.digest_source() == archive.digest_source(), "a restored archive must keep the digest source");
    expect(restored.filled_count() == 2, "a restored archive must keep the filled cells");
    const auto cell = restored.cell(describe(StrategyParams{120, 10}, 1));
    expect(cell.has_value() && cell->id == "elite \"A\"" && cell->total.wins == 3 &&
               cell->by_opponent.at("opp\\1").losses == 1,
           "a restored specimen must keep its id, record and opponent records");

    expect(throws([] { (void)archive_from_json("{"); }), "broken JSON must be rejected");
    expect(throws([] { (void)archive_from_json("{\"format\":\"other\",\"version\":1,\"cells\":[]}"); }),
           "a wrong format name must be rejected");
    expect(throws([&text] {
               std::string wrong = text;
               wrong.replace(wrong.find("\"version\":1"), std::string("\"version\":1").size(), "\"version\":2");
               (void)archive_from_json(wrong);
           }),
           "an unsupported version must be rejected");
    expect(throws([&text] {
               std::string wrong = text;
               wrong.replace(wrong.find("\"material_percent\":120"), std::string("\"material_percent\":120").size(),
                             "\"material_percent\":151");
               (void)archive_from_json(wrong);
           }),
           "an out-of-range material_percent must be rejected");
    expect(throws([&text] {
               std::string wrong = text;
               wrong.insert(wrong.find("\"wins\":3") + std::string("\"wins\":3").size(), ",\"x\":0");
               (void)archive_from_json(wrong);
           }),
           "an unknown key must be rejected");
    expect(throws([&text] {
               std::string wrong = text;
               wrong.replace(wrong.find("\"wins\":3"), std::string("\"wins\":3").size(), "\"wins\":3.5");
               (void)archive_from_json(wrong);
           }),
           "a fractional count must be rejected");
    expect(throws([] {
               (void)archive_from_json("{\"format\":\"stardust_specimen_archive\",\"version\":1,\"cells\":[null]}");
           }),
           "a cells array with the wrong length must be rejected");
}

} // namespace

int main() {
    try {
        test_difficulty_and_describe();
        test_cell_index();
        test_quality_and_selection_by_opponent();
        test_archive_replacement_and_fallback();
        test_engine_adapter();
        test_unseen_opponent();
        test_side_swap();
        test_invalid_limits_and_time_budget();
        test_options_and_registry();
        test_archive_json_round_trip();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
