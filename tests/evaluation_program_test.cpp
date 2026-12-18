#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/evaluation_program/archive.hpp"
#include "kadoka/evaluation_program/dsl.hpp"
#include "kadoka/evaluation_program/feature_library.hpp"
#include "kadoka/evaluation_program/match_fitness.hpp"
#include "kadoka/evaluation_program/mutation.hpp"
#include "kadoka/evaluation_program/official_manifest.hpp"
#include "kadoka/evaluation_program/optimizer.hpp"
#include "kadoka/evaluation_program/program_evaluator.hpp"
#include "kadoka/evaluation_program/reference_fit.hpp"
#include "kadoka/evaluation_program/symbolic_expert.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::evaluation_program;
using kadoka::shogi::Position;

/*
{
  "責務": {"same_move": "2つの任意の手が同じ手かを返す（Move は == を持たないため項目ごとに比べる）"},
  "引数": {"a": "手", "b": "手"},
  "戻り値": {"same": "同じ手ならtrue"},
  "副作用": {},
  "エラー": {}
}
*/
bool same_move(const std::optional<kadoka::shogi::Move>& a, const std::optional<kadoka::shogi::Move>& b) {
    if (a.has_value() != b.has_value())
        return false;
    if (!a.has_value())
        return true;
    const auto& x = *a;
    const auto& y = *b;
    return x.from == y.from && x.to == y.to && x.drop_piece == y.drop_piece && x.promote == y.promote;
}

/*
{
  "責務": {"require": "条件が偽なら失敗理由つきで例外を送出する"},
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": ["期待条件が偽なら runtime_error"]
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {"expect_invalid": "式のテキストが invalid_argument で拒否されることを確かめる"},
  "処理": ["parse_program を試す", "invalid_argument なら成功", "拒否されなければ失敗"],
  "引数": {"text": "式のテキスト", "limits": "上限", "message": "失敗理由"},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": ["拒否されなければ runtime_error"]
}
*/
void expect_invalid(const std::string& text, const ProgramLimits& limits, const std::string& message) {
    try {
        (void)parse_program(text, FeatureLibrary::v1(), limits);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": {"eval_text": "式のテキストを既定の上限で読んで、特徴量なしの定数式として評価する"},
  "引数": {"text": "式のテキスト"},
  "戻り値": {"value": "根の値"},
  "副作用": {},
  "エラー": {},
  "補足": ["読めなければ invalid_argument"]
}
*/
std::int64_t eval_text(const std::string& text) {
    const Node root = parse_program(text, FeatureLibrary::v1(), ProgramLimits{});
    const std::vector<std::int64_t> features(FeatureLibrary::v1().size(), 0);
    const EvalOutcome outcome = evaluate_program(root, features, ProgramLimits{}.max_ops, nullptr);
    require(outcome.ok, "予算内で評価できません: " + text);
    return outcome.value;
}

/*
{
  "責務": {"test_feature_library": "特徴量の数・名前の一意性・startpos の値を検査する"},
  "引数": {},
  "補足": ["", "不一致なら runtime_error"]
}
*/
void test_feature_library() {
    const FeatureLibrary& library = FeatureLibrary::v1();
    require(library.size() == 33, "特徴量の数が33ではありません");
    for (std::size_t i = 0; i < library.size(); ++i) {
        const auto index = library.index_of(library.name(i));
        require(index.has_value() && *index == i, "名前から番号へ戻せません");
    }
    require(!library.index_of("no_such_feature").has_value(), "未知の名前が見つかりました");

    const Position start = Position::startpos();
    const auto values = library.compute(start);
    require(values.size() == library.size(), "特徴量の列の長さが不一致です");
    require(values[*library.index_of("own_board_pieces")] == 19, "手番側の盤上の玉以外の駒数が19ではありません");
    require(values[*library.index_of("opp_board_pieces")] == 19, "相手側の盤上の玉以外の駒数が19ではありません");
    require(values[*library.index_of("own_legal_moves")] == 30, "初期局面の手番側の合法手数が30ではありません");
    require(values[*library.index_of("opp_legal_moves")] == 30, "相手側の合法手数を反転局面で数えられていません");
    require(values[*library.index_of("own_in_check")] == 0, "初期局面で王手になっています");
    require(values[*library.index_of("non_king_pieces")] == 38, "非玉の駒の合計が38ではありません");
    require(values[*library.index_of("phase_endgame")] == 0, "初期局面が終盤になっています");
    require(kadoka::evaluation_program::kFeatureLibraryVersion == "feature_library_v2", "特徴量表の版が違います");

    // 乱数で進めた対局の全局面で計算できる（王手の局面も含む。以前は相手側の合法手生成が玉を取る手で失敗した）
    SplitMix64 walk(5);
    Position position = start;
    std::size_t checks = 0;
    for (int ply = 0; ply < 200; ++ply) {
        const auto legal = kadoka::shogi::generate_legal_moves(position);
        if (legal.empty())
            break;
        if (kadoka::shogi::is_in_check(position, position.side_to_move()))
            ++checks;
        require(library.compute(position).size() == library.size(), "対局中の特徴量の長さが不一致です");
        position = position.after_move(legal[static_cast<std::size_t>(walk.below(legal.size()))]);
    }
    require(checks > 0, "王手の局面を含む対局になっていません");
    std::cout << "ok: feature_library (checks=" << checks << ")\n";
}

/*
{
  "責務": {"test_dsl_semantics": "整数・比較・条件・0除算・飽和・clamp の規則を検査する"},
  "引数": {},
  "補足": ["", "不一致なら runtime_error"]
}
*/
void test_dsl_semantics() {
    require(eval_text("(add 2 3)") == 5, "加算が不正です");
    require(eval_text("(sub 2 3)") == -1, "減算が不正です");
    require(eval_text("(div -7 2)") == -3, "除算は0方向へ切り捨てではありません");
    require(eval_text("(div 5 0)") == 0, "0除算が0になりません");
    require(eval_text("(abs -4)") == 4, "絶対値が不正です");
    require(eval_text("(clamp 15 0 10)") == 10, "clamp の上限が不正です");
    require(eval_text("(clamp -5 0 10)") == 0, "clamp の下限が不正です");
    require(eval_text("(if (lt 1 2) 7 8)") == 7, "if の真の枝が不正です");
    require(eval_text("(if (and (eq 1 1) (not (eq 1 2))) 9 0)") == 9, "論理演算が不正です");
    require(eval_text("(mul (mul 1000000 1000000) 1000000)") == kValueLimit, "積の飽和が不正です");
    require(eval_text("(mul -1000000 (mul 1000000 1000000))") == -kValueLimit, "負の積の飽和が不正です");
    require(eval_text("(min 3 -2)") == -2 && eval_text("(max 3 -2)") == 3, "min / max が不正です");
    require(eval_text("(log2 1000)") == 9 && eval_text("(log2 0)") == 0, "log2 が不正です");
    require(eval_text("(sqrt 50)") == 7 && eval_text("(sqrt -3)") == 0, "sqrt が不正です");
    require(eval_text("(ratio 1 3)") == 250 && eval_text("(ratio 0 0)") == 0, "ratio が不正です");
    require(eval_text("(ratio -2 4)") == -1000, "負の分子の ratio が不正です");

    // 有界ループ: 特徴量 own_pawn と次の特徴量の合計
    const FeatureLibrary& library = FeatureLibrary::v1();
    std::vector<std::int64_t> features(library.size(), 0);
    features[*library.index_of("own_pawn")] = 3;
    features[*library.index_of("own_lance")] = 4;
    const Node loop = parse_program("(sum_range $own_pawn 2)", library, ProgramLimits{});
    require(evaluate_program(loop, features, 64, nullptr).value == 7, "有界ループの合計が不正です");
    require(to_canonical_text(loop, library) == "(sum_range $own_pawn 2)", "有界ループの正準テキストが不正です");
    std::cout << "ok: dsl_semantics\n";
}

/*
{
  "責務": {"test_dsl_limits": "型・個数・範囲・深さ・節点数・予算・未知の名前の拒否を検査する"},
  "引数": {},
  "補足": ["", "不一致なら runtime_error"]
}
*/
void test_dsl_limits() {
    const ProgramLimits limits;
    expect_invalid("(lt 1 2)", limits, "根が真偽値なのに拒否されません");
    expect_invalid("(add 1 (lt 1 2))", limits, "整数の演算に真偽値が入っています");
    expect_invalid("(if 1 2 3)", limits, "if の条件が整数なのに拒否されません");
    expect_invalid("(if (lt 1 2) 1 (lt 1 2))", limits, "if の両枝の型が違うのに拒否されません");
    expect_invalid("(add 1 2 3)", limits, "引数の個数違いが拒否されません");
    expect_invalid("$no_such_feature", limits, "未知の特徴量が拒否されません");
    expect_invalid("(foo 1 2)", limits, "未知の演算が拒否されません");
    expect_invalid("(add 1 2) x", limits, "末尾の余分な文字が拒否されません");
    expect_invalid("(add 1", limits, "閉じていない括弧が拒否されません");
    expect_invalid("(add 1 1000001)", limits, "定数の範囲外が拒否されません");
    expect_invalid("(sum_range $own_pawn 17)", limits, "有界ループの反復数の上限が効いていません");
    expect_invalid("(sum_range $own_pawn)", limits, "有界ループの反復数の欠落が拒否されません");
    expect_invalid("(sum_range $phase_endgame 2)", limits, "有界ループの範囲外が拒否されません");
    ProgramLimits cheap;
    cheap.max_ops = 10;
    expect_invalid("(sum_range $own_pawn 16)", cheap, "有界ループの費用が予算を超えても拒否されません");

    ProgramLimits shallow;
    shallow.max_depth = 2;
    expect_invalid("(add (add (add 1 2) 3) 4)", shallow, "深さの上限が効いていません");
    ProgramLimits small;
    small.max_nodes = 3;
    small.max_ops = 3;
    expect_invalid("(add 1 (add 2 3))", small, "節点数の上限が効いていません");

    // 予算は節点数より小さければ超過として止まる
    const Node root = parse_program("(add 1 2)", FeatureLibrary::v1(), limits);
    const EvalOutcome outcome = evaluate_program(root, {}, 2, nullptr);
    require(!outcome.ok, "予算超過が検出されません");
    std::cout << "ok: dsl_limits\n";
}

/*
{
  "責務": {"test_canonical_and_hash": "正準テキストの並べ替え・読み戻し・hash の一致と不一致を検査する"},
  "引数": {},
  "補足": ["", "不一致なら runtime_error"]
}
*/
void test_canonical_and_hash() {
    const FeatureLibrary& library = FeatureLibrary::v1();
    const ProgramLimits limits;
    const Node a = parse_program("(add 1 $own_pawn)", library, limits);
    const Node b = parse_program("(add $own_pawn 1)", library, limits);
    require(to_canonical_text(a, library) == "(add $own_pawn 1)", "正準テキストが期待と違います");
    require(program_hash(a, library) == program_hash(b, library), "可換な並べ替えで hash が変わりました");
    require(program_hash(a, library).size() == 16, "hash の桁数が16ではありません");

    const Node round = parse_program(to_canonical_text(a, library), library, limits);
    require(to_canonical_text(round, library) == to_canonical_text(a, library), "読み戻しで正準テキストが変わりました");

    const Node c = parse_program("(sub 1 $own_pawn)", library, limits);
    require(program_hash(a, library) != program_hash(c, library), "異なる式で hash が一致しました");
    std::cout << "ok: canonical_and_hash\n";
}

/*
{
  "責務": {"test_mutation_determinism": "同じ seed の変異・交叉が同じ結果になり、全て制約を満たすことを検査する"},
  "引数": {},
  "補足": ["", "不一致なら runtime_error"]
}
*/
void test_mutation_determinism() {
    const FeatureLibrary& library = FeatureLibrary::v1();
    const ProgramLimits limits;
    SplitMix64 first(42);
    SplitMix64 second(42);
    const Node seed_a = random_program(first, library, limits);
    const Node seed_b = random_program(second, library, limits);
    require(to_canonical_text(seed_a, library) == to_canonical_text(seed_b, library), "同じ seed で生成が一致しません");

    SplitMix64 rng_one(7);
    SplitMix64 rng_two(7);
    const MutationOutcome one = mutate_program(seed_a, MutationKind::Structure, rng_one, library, limits);
    const MutationOutcome two = mutate_program(seed_a, MutationKind::Structure, rng_two, library, limits);
    require(to_canonical_text(one.child, library) == to_canonical_text(two.child, library),
            "同じ seed で変異が一致しません");

    // 多数回の変異と交叉で制約違反が出ないこと
    SplitMix64 rng(2026);
    Node current = seed_a;
    std::size_t applied = 0;
    for (int i = 0; i < 300; ++i) {
        const Node other = random_program(rng, library, limits);
        const MutationKind kind =
            i % 3 == 0 ? MutationKind::Coefficient : (i % 3 == 1 ? MutationKind::Structure : MutationKind::Crossover);
        MutationOutcome outcome = kind == MutationKind::Crossover
                                      ? crossover_programs(current, other, rng, library, limits)
                                      : mutate_program(current, kind, rng, library, limits);
        require(node_count(outcome.child) <= limits.max_nodes, "節点数の上限を超えた子が出ました");
        (void)check_program(outcome.child, library, limits);
        if (outcome.applied) {
            ++applied;
            current = outcome.child;
        }
    }
    require(applied > 200, "変異がほとんど適用されません");

    bool rejected_crossover_kind = false;
    try {
        (void)mutate_program(seed_a, MutationKind::Crossover, rng, library, limits);
    } catch (const std::invalid_argument&) {
        rejected_crossover_kind = true;
    }
    require(rejected_crossover_kind, "交叉を mutate_program で受け付けてしまいました");
    std::cout << "ok: mutation_determinism\n";
}

/*
{
  "責務": {"test_pure_reference_and_evaluator": "参照式の構造、探索との接続、内訳の記録を検査する"},
  "引数": {},
  "補足": ["", "不一致なら runtime_error"]
}
*/
void test_pure_reference_and_evaluator() {
    const FeatureLibrary& library = FeatureLibrary::v1();
    const ProgramLimits limits;
    const ProgramEvaluator reference(make_pure_symbolic_reference(library), library, limits);
    const Position start = Position::startpos();
    require(reference.evaluate(start) == 0, "対称な初期局面の参照評価が0ではありません");
    require(reference.hash().size() == 16, "参照式の hash が不正です");

    const EvaluationTrace trace = reference.explain(start);
    require(trace.score == 0 && trace.raw == 0, "内訳の値が評価と一致しません");
    require(trace.ops == node_count(reference.root()), "演算数が節点数と一致しません");
    require(trace.entries.size() == trace.ops, "内訳の記録数が演算数と一致しません");
    require(trace.entries.front().path == "r" && trace.entries.front().op == "add", "内訳の先頭が根ではありません");

    // 探索の葉の評価関数として使える
    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = 1;
    const auto result = kadoka::alpha_beta::AlphaBetaSearch(reference).search(start, options);
    require(result.best_move.has_value(), "探索が手を返しません");
    const auto again = kadoka::alpha_beta::AlphaBetaSearch(reference).search(start, options);
    require(same_move(again.best_move, result.best_move) && again.score == result.score, "探索が決定的ではありません");

    // 式が制約を超えると構築時に拒否される
    bool rejected = false;
    try {
        ProgramLimits tiny;
        tiny.max_nodes = 2;
        tiny.max_ops = 2;
        (void)ProgramEvaluator(make_pure_symbolic_reference(library), library, tiny);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "節点数の超過が拒否されません");
    std::cout << "ok: pure_reference_and_evaluator\n";
}

/*
{
  "責務": {"test_expert_response": "記号 Expert の応答（順位・内訳・確信度・版）を検査する"},
  "引数": {},
  "補足": ["", "不一致なら runtime_error"]
}
*/
void test_expert_response() {
    const FeatureLibrary& library = FeatureLibrary::v1();
    const ProgramEvaluator evaluator(make_pure_symbolic_reference(library), library, ProgramLimits{});
    const Position start = Position::startpos();
    const SymbolicExpertResponse response = answer_symbolic_expert(evaluator, start);
    require(response.score == evaluator.evaluate(start), "応答の評価値が評価と一致しません");
    require(response.candidate_ranking.size() == 30, "初期局面の候補数が30ではありません");
    for (std::size_t i = 1; i < response.candidate_ranking.size(); ++i) {
        require(response.candidate_ranking[i - 1].score >= response.candidate_ranking[i].score,
                "順位が降順ではありません");
    }
    require(response.contributions.size() == 2, "根の直下の寄与が2つではありません");
    require(response.confidence >= 0.0 && response.confidence <= 1.0, "確信度が範囲外です");
    require(response.feature_library_version == "feature_library_v2" && response.dsl_version == "dsl_v1",
            "版の記録が不正です");
    require(response.program_hash == evaluator.hash(), "応答の identity が式と一致しません");
    std::cout << "ok: expert_response\n";
}

/*
{
  "責務": {"test_search_program": "GP 探索が決定的で、世代の最良が単調に増えず減らず、殿堂と保留検査が働くことを検査する"},
  "引数": {},
  "補足": ["", "不一致なら runtime_error"]
}
*/
void test_search_program() {
    const FeatureLibrary& library = FeatureLibrary::v1();
    const auto features = library.compute(Position::startpos());
    const FitnessFunction fitness = [&features](const Node& root) {
        const EvalOutcome outcome = evaluate_program(root, features, ProgramLimits{}.max_ops, nullptr);
        return -std::abs(static_cast<double>(outcome.value) - 10.0);
    };

    SearchConfig config;
    config.seed = 11;
    config.population_size = 4;
    config.generations = 3;
    config.offspring_per_generation = 8;
    const SearchResult first = run_program_search(library, config, fitness);
    const SearchResult second = run_program_search(library, config, fitness);
    require(first.champion.hash == second.champion.hash, "同じ seed で最良の式が一致しません");
    require(first.history.size() == config.generations + 1, "世代の要約の数が不正です");
    require(first.hall_of_fame.size() == config.generations + 1, "殿堂の数が不正です");
    require(first.champion.fitness >= first.history.front().best, "最良の適応度が初期より悪くなりました");
    require(first.evaluations > 0, "適応度の計算回数が0です");

    // 系譜は親から子へ続く（最良の個体の系譜は各世代の変異を持つ）
    if (first.champion.generation > 0)
        require(!first.champion.lineage.empty(), "系譜が記録されていません");

    SearchConfig bad = config;
    bad.population_size = 1;
    bool rejected = false;
    try {
        (void)run_program_search(library, bad, fitness);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "集団の大きさ1が拒否されません");

    const HeldoutCheck check = check_heldout(first.champion, fitness, -1000.0, first.champion.fitness);
    require(check.passes, "参照より低い保留の値が通りました");
    const HeldoutCheck strict =
        check_heldout(first.champion, [](const Node&) { return -1.0e9; }, 0.0, first.champion.fitness);
    require(!strict.passes, "参照より低い保留の値が通りません");
    std::cout << "ok: search_program\n";
}

/*
{
  "責務": {"test_match_fitness": "対局適応度が [0,1] で、同一評価器の対局が 0.5 になることを検査する"},
  "引数": {},
  "補足": ["", "不一致なら runtime_error"]
}
*/
void test_match_fitness() {
    const FeatureLibrary& library = FeatureLibrary::v1();
    const ProgramEvaluator program(make_pure_symbolic_reference(library), library, ProgramLimits{});
    const kadoka::alpha_beta::MaterialEvaluator material;

    MatchSettings settings;
    settings.opening_sfens = {Position::startpos().to_sfen()};
    settings.max_plies = 6;
    settings.search_depth = 1;
    settings.node_limit = 100000;

    const double same = match_score(material, material, settings);
    require(same == 0.5, "同一評価器の対局が0.5になりません");
    const double versus = match_score(program, material, settings);
    require(versus >= 0.0 && versus <= 1.0, "対局の得点が範囲外です");

    MatchSettings empty;
    bool rejected = false;
    try {
        (void)match_score(program, material, empty);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "開始局面が空なのに拒否されません");
    std::cout << "ok: match_fitness\n";
}

/*
{
  "責務": {"test_archive_league_and_manifest": "系譜つきの探索結果の保存と読込、貢献記録の往復、League 入力の検証、保留検査の閾値、公式 manifest を確かめる"}
}
*/
void test_archive_league_and_manifest() {
    const FeatureLibrary& library = FeatureLibrary::v1();
    const auto features = library.compute(Position::startpos());
    const FitnessFunction fitness = [&features](const Node& root) {
        const EvalOutcome outcome = evaluate_program(root, features, ProgramLimits{}.max_ops, nullptr);
        return -std::abs(static_cast<double>(outcome.value) - 10.0);
    };
    SearchConfig config;
    config.seed = 5;
    config.population_size = 4;
    config.generations = 2;
    config.offspring_per_generation = 6;
    const SearchResult result = run_program_search(library, config, fitness);

    // 探索結果の往復: 最良・集団・殿堂・系譜が復元される
    const std::string archive = serialize_search_archive(result, library);
    const SearchResult restored = deserialize_search_archive(archive, library, ProgramLimits{});
    require(restored.champion.hash == result.champion.hash, "保存後に最良の式が一致しません");
    require(restored.population.size() == result.population.size(), "保存後に集団の数が一致しません");
    require(restored.hall_of_fame.size() == result.hall_of_fame.size(), "保存後に殿堂の数が一致しません");
    require(restored.history.size() == result.history.size(), "保存後に世代の要約の数が一致しません");
    require(restored.evaluations == result.evaluations, "保存後に評価回数が一致しません");
    require(restored.champion.lineage.size() == result.champion.lineage.size(), "保存後に系譜が一致しません");
    require(serialize_search_archive(restored, library) == archive, "保存の再現性が一致しません");

    bool archive_rejected = false;
    try {
        (void)deserialize_search_archive("kadoka.wrong.v1\n", library, ProgramLimits{});
    } catch (const std::invalid_argument&) {
        archive_rejected = true;
    }
    require(archive_rejected, "ヘッダーが不正な保存を拒否しません");

    // 貢献記録の往復
    const ProgramEvaluator evaluator(make_pure_symbolic_reference(library), library, ProgramLimits{});
    const ContributionRecord record = make_contribution_record(evaluator, Position::startpos());
    const std::string contributions = serialize_contributions({record});
    const auto loaded = deserialize_contributions(contributions);
    require(loaded.size() == 1, "貢献記録の件数が一致しません");
    require(loaded.front().program_hash == record.program_hash, "貢献記録の式の識別子が一致しません");
    require(loaded.front().score == record.score, "貢献記録の得点が一致しません");
    require(loaded.front().entries.size() == record.entries.size(), "貢献記録の内訳の数が一致しません");

    // League 入力: 正しい形式は読め、不正な形式は拒否される
    const auto league = parse_league_results("kadoka.league_results.v1\nalpha\t10\t6.5\nbeta\t4\t2\n");
    require(league.size() == 2, "League 結果の件数が不正です");
    require(std::abs(league_score(league) - 8.5 / 14.0) < 1e-9, "League の得点率が不正です");
    const std::vector<std::string> bad_league_texts = {
        "alpha\t10\t6.5\n",                                     // ヘッダーなし
        "kadoka.league_results.v1\nalpha\t10\t6.5",             // 末尾の改行なし
        "kadoka.league_results.v1\nalpha\t10\t6.3\n",           // 0.5刻みでない
        "kadoka.league_results.v1\nalpha\t10\t11\n",            // 局数を超える
        "kadoka.league_results.v1\nalpha\t0\t0\n",              // 局数が0
        "kadoka.league_results.v1\nalpha\t2\t1\nalpha\t2\t1\n", // 相手の重複
    };
    for (const auto& text : bad_league_texts) {
        bool league_rejected = false;
        try {
            (void)parse_league_results(text);
        } catch (const std::invalid_argument&) {
            league_rejected = true;
        }
        require(league_rejected, "不正な League 入力を拒否しません");
    }

    // 保留検査: 事前に決めた閾値（最小の差 0.0、許容する差 0.1）で判定する
    const FitnessFunction same = [](const Node&) { return 0.5; };
    const HeldoutCheck pass = check_heldout(result.champion, same, 0.5, 0.5, AntiOverfitPolicy{});
    require(pass.passes, "差が閾値内の個体が通りません");
    const HeldoutCheck low = check_heldout(result.champion, same, 0.6, 0.5, AntiOverfitPolicy{});
    require(!low.passes, "参照を下回る個体が通ってしまいます");
    const HeldoutCheck gap = check_heldout(result.champion, same, 0.0, 0.9, AntiOverfitPolicy{});
    require(!gap.passes, "学習と保留の差が閾値を超えても通ってしまいます");

    // 公式 manifest と登録テキスト: 系譜と League の依存が記録される
    OfficialRun run;
    run.config = config;
    run.train_openings = procedural_openings(7, 2, 4);
    run.heldout_openings = procedural_openings(8, 2, 4);
    run.result = result;
    run.heldout = pass;
    const std::string manifest = build_manifest_json(run, library);
    require(manifest.find("\"depends_on\": \"#302\"") != std::string::npos,
            "League の依存番号が manifest にありません");
    require(manifest.find("not_registered") != std::string::npos, "登録状態が manifest にありません");
    require(!build_registry_text(run, library).empty(), "登録テキストが空です");
    std::cout << "ok: archive_league_manifest\n";
}

/*
{
  "責務": {"test_piece_count_reference": "駒種別の参照式が初期局面で0になり、係数の数の違いを拒否し、得点の平均と標準誤差が正しいことを確かめる"}
}
*/
void test_piece_count_reference() {
    const FeatureLibrary& library = FeatureLibrary::v1();
    const std::vector<int> ones(kPieceCountTermCount, 1);
    const ProgramEvaluator reference(make_piece_count_reference(library, ones), library, ProgramLimits{});
    require(reference.evaluate(Position::startpos()) == 0, "初期局面の駒種別の参照が0ではありません");
    bool rejected = false;
    try {
        (void)make_piece_count_reference(library, {1, 2});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "係数の数の違いを拒否しません");
    // 計測の枠: 得点の平均と標準誤差（標本の標準偏差 / 局数の平方根）
    const ScoreSummary summary = summarize_points({1.0, 0.0, 1.0, 0.5});
    require(std::abs(summary.mean - 0.625) < 1e-12, "得点の平均が不正です");
    require(std::abs(summary.standard_error - std::sqrt((0.6875 / 3.0) / 4.0)) < 1e-12, "標準誤差が不正です");
    require(summary.games == 4, "局数が不正です");
    std::cout << "ok: piece_count_reference\n";
}

} // namespace

int main() {
    try {
        test_feature_library();
        test_dsl_semantics();
        test_dsl_limits();
        test_canonical_and_hash();
        test_mutation_determinism();
        test_pure_reference_and_evaluator();
        test_expert_response();
        test_search_program();
        test_match_fitness();
        test_archive_league_and_manifest();
        test_piece_count_reference();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_evaluation_program_test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "kadoka_evaluation_program_test passed\n";
    return EXIT_SUCCESS;
}
