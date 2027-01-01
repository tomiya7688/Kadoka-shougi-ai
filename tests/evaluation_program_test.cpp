#include "kadoka/evaluation_program/evolution.hpp"
#include "kadoka/evaluation_program/official_manifest.hpp"
#include "kadoka/evaluation_program/program.hpp"

#include <cmath>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <string_view>

namespace ep = kadoka::evaluation_program;
namespace shogi = kadoka::shogi;

namespace {

int g_failures = 0;

// { 責務: [check: 条件が偽なら失敗を数えて表示する], 処理: ["条件を評価し、偽なら標準エラーへ出す"], 引数: {"condition": "確認する条件", "label": "失敗時の表示名"}, 戻り値: {}, 副作用: {"g_failures": "失敗数を増やす"} }
void check(bool condition, const char* label) {
    if (!condition) {
        std::cerr << "CHECK failed: " << label << "\n";
        ++g_failures;
    }
}

// { 責務: [parse_or_fail: 正準表記を読み、失敗なら記録する], 処理: ["parse_program を呼ぶ", "失敗時は空の式を返し、失敗数を増やす"], 引数: {"text": "正準表記"}, 戻り値: {"program": "読めた式"}, 副作用: {"g_failures": "読めない時に増やす"} }
ep::EvaluationProgram parse_or_fail(std::string_view text) {
    std::optional<ep::EvaluationProgram> program = ep::parse_program(text);
    check(program.has_value(), "正準表記が読めること");
    return program.value_or(ep::EvaluationProgram{});
}

// { 責務: [make_fitness: 開始局面の評価を 3.0 に近づける決定的な適応度を作る], 処理: ["開始局面の観測を一度だけ計算する", "評価値との差の負数を返す"], 引数: {}, 戻り値: {"fitness": "適応度関数"}, 補足: ["League 結果の代わりに使う固定の検査用関数"] }
ep::FitnessFn make_fitness() {
    const ep::FeatureVector features = ep::compute_features(shogi::Position::startpos());
    return [features](const ep::EvaluationProgram& program) {
        return -std::fabs(ep::evaluate(program, features).score - 3.0);
    };
}

// { 責務: [test_features_startpos: 開始局面の観測値を確認する], 処理: ["各観測の値を比べる"], 引数: {}, 戻り値: {} }
void test_features_startpos() {
    const ep::FeatureVector f = ep::compute_features(shogi::Position::startpos());
    check(f[static_cast<std::size_t>(ep::FeatureId::OwnBoardPieces)] == 19.0, "開始局面の自分の駒数は19");
    check(f[static_cast<std::size_t>(ep::FeatureId::OpponentBoardPieces)] == 19.0, "開始局面の相手の駒数は19");
    check(f[static_cast<std::size_t>(ep::FeatureId::OwnHandPieces)] == 0.0, "開始局面の持ち駒は0");
    check(f[static_cast<std::size_t>(ep::FeatureId::OwnLegalMoves)] == 30.0, "開始局面の合法手は30");
    check(f[static_cast<std::size_t>(ep::FeatureId::OwnKingFreeSquares)] == 3.0,
          "開始局面の自玉の周囲で空きは4h5h6hの3マス");
    check(f[static_cast<std::size_t>(ep::FeatureId::Ply)] == 1.0, "開始局面の手数は1");
}

// { 責務: [test_evaluate_basic: 四則と観測の評価を確認する], 処理: ["観測を入れた式の値を比べる"], 引数: {}, 戻り値: {} }
void test_evaluate_basic() {
    ep::FeatureVector f{};
    f[0] = 5.0;
    const ep::EvalResult r = ep::evaluate(parse_or_fail("dsl_v1 (add (feature 0) (const 2))"), f);
    check(r.status == ep::EvalStatus::Ok && r.score == 7.0, "観測と定数の和は7");
}

// { 責務: [test_protection: 除算・NaN/Inf・予算超過の保護を確認する], 処理: ["各保護が 0 を返すか比べる"], 引数: {}, 戻り値: {} }
void test_protection() {
    const ep::FeatureVector f{};
    const ep::EvalResult div0 = ep::evaluate(parse_or_fail("dsl_v1 (div (const 1) (const 0))"), f);
    check(div0.status == ep::EvalStatus::Ok && div0.score == 0.0, "分母0の除算は0");

    const ep::EvalResult inf = ep::evaluate(parse_or_fail("dsl_v1 (mul (const 1e300) (const 1e300))"), f);
    check(inf.score == 0.0 && inf.sanitized == 1, "Inf は0に置換される");

    const ep::EvalResult budget = ep::evaluate(parse_or_fail("dsl_v1 (add (add (const 1) (const 1)) (const 1))"), f, 2);
    check(budget.status == ep::EvalStatus::BudgetExceeded && budget.score == 0.0, "予算超過は score 0");
}

// { 責務: [test_branch_and_trace: 分岐の選択と内訳の記録を確認する], 処理: ["手数に応じて枝が変わるか比べる", "記録に枝と根の値が残るか比べる"], 引数: {}, 戻り値: {} }
void test_branch_and_trace() {
    ep::FeatureVector f{};
    f[static_cast<std::size_t>(ep::FeatureId::Ply)] = 1.0;
    const ep::EvaluationProgram branch = parse_or_fail("dsl_v1 (if (gt (feature 7) (const 10)) (const 1) (const -1))");
    const ep::EvalResult r = ep::evaluate(branch, f, ep::kDefaultOperationBudget, true);
    check(r.score == -1.0, "手数が10以下なら else の枝");
    bool saw_branch = false;
    for (const ep::TraceEntry& entry : r.trace) {
        saw_branch = saw_branch || entry.expression == "branch=else";
    }
    check(saw_branch, "記録に選んだ枝が残る");

    const ep::EvalResult add =
        ep::evaluate(parse_or_fail("dsl_v1 (add (feature 0) (const 2))"), f, ep::kDefaultOperationBudget, true);
    check(add.trace.size() == 3 && add.trace.back().value == add.score, "記録は節ごとに残り、根の値が score と一致");
}

// { 責務: [test_serialization: 正準表記の往復と不正な入力の拒否を確認する], 処理: ["往復で同じ表記とハッシュになるか比べる", "不正な入力が読めないか確かめる"], 引数: {}, 戻り値: {} }
void test_serialization() {
    const ep::EvaluationProgram p = parse_or_fail("dsl_v1 (clamp (feature 3) (const -2.5) (const 0.25))");
    const std::string text = ep::serialize_program(p);
    const ep::EvaluationProgram again = parse_or_fail(text);
    check(ep::serialize_program(again) == text, "往復で同じ正準表記になる");
    check(ep::program_hash(again) == ep::program_hash(p), "往復で同じハッシュになる");
    check(ep::program_hash(p).size() == 16, "ハッシュは16桁");

    const char* invalid[] = {
        "dsl_v2 (const 1)",       // 版の不一致
        "dsl_v1 (add (const 1))", // arity の違反
        "dsl_v1 (feature 99)",    // 観測の添字が範囲外
        "dsl_v1 (const nan)",     // 有限でない定数
        "dsl_v1 (const 1) x",     // 末尾の余分な文字
        "dsl_v1 (unknown 1)",     // 未知の名前
        "dsl_v1 (const 1",        // 閉じ括弧が無い
    };
    for (const char* text_value : invalid) {
        check(!ep::parse_program(text_value).has_value(), text_value);
    }
}

// { 責務: [test_hash_distinguishes: 係数の違いがハッシュに出ることを確認する], 処理: ["定数が違う2式のハッシュを比べる"], 引数: {}, 戻り値: {} }
void test_hash_distinguishes() {
    const ep::EvaluationProgram a = parse_or_fail("dsl_v1 (const 1)");
    const ep::EvaluationProgram b = parse_or_fail("dsl_v1 (const 2)");
    check(ep::program_hash(a) != ep::program_hash(b), "係数が違えばハッシュも違う");
}

// { 責務: [test_mutation_and_crossover: 変異と交叉が常に上限内の式を作ることを確認する], 処理: ["乱数の式を繰り返し変異・交叉する", "全てが検査を通るか確かめる", "係数変異と構造変異の両方が出たか確かめる"], 引数: {}, 戻り値: {} }
void test_mutation_and_crossover() {
    std::mt19937_64 rng(7);
    bool saw_coefficient = false;
    bool saw_structural = false;
    bool all_valid = true;
    ep::EvaluationProgram current = ep::random_program(rng, 4);
    for (int i = 0; i < 300; ++i) {
        ep::MutationRecord record;
        current = ep::mutate(current, rng, &record);
        all_valid = all_valid && ep::validate_program(current);
        saw_coefficient = saw_coefficient || record.kind == ep::MutationKind::Coefficient;
        saw_structural = saw_structural || record.kind == ep::MutationKind::Structural;
    }
    check(all_valid, "変異後の式は全て検査を通る");
    check(saw_coefficient && saw_structural, "係数変異と構造変異を両方記録する");

    const ep::EvaluationProgram other = ep::random_program(rng, 4);
    bool crossover_valid = true;
    for (int i = 0; i < 200; ++i) {
        crossover_valid = crossover_valid && ep::validate_program(ep::crossover(current, other, rng));
    }
    check(crossover_valid, "交叉後の式は全て検査を通る");
}

// { 責務: [test_tune_constants: 定数の山登りが目標へ近づくことを確認する], 処理: ["定数0の式を目標2.0の適応度で調整する", "結果の評価値が2.0になるか比べる"], 引数: {}, 戻り値: {} }
void test_tune_constants() {
    const ep::FeatureVector f{};
    const ep::FitnessFn fitness = [&f](const ep::EvaluationProgram& program) {
        return -std::fabs(ep::evaluate(program, f).score - 2.0);
    };
    const ep::EvaluationProgram tuned = ep::tune_constants(parse_or_fail("dsl_v1 (const 0)"), fitness, 10, 0.5);
    check(std::fabs(ep::evaluate(tuned, f).score - 2.0) < 1e-9, "定数の調整は目標の2.0へ届く");
}

// { 責務: [test_evolve: 探索の決定性・単調性・殿堂入りの一意性・空候補を確認する], 処理: ["同じ seed の2回の結果を比べる", "世代0と世代4の最良の適応度を比べる", "殿堂入りのハッシュの重複を確かめる", "空の個体数で結果なしになるか確かめる"], 引数: {}, 戻り値: {} }
void test_evolve() {
    const ep::FitnessFn fitness = make_fitness();
    ep::EvolutionConfig config;
    const ep::EvolutionResult first = ep::evolve(config, fitness);
    const ep::EvolutionResult second = ep::evolve(config, fitness);
    check(first.valid, "既定の設定で結果が得られる");
    check(first.best.hash == second.best.hash && first.best.fitness == second.best.fitness,
          "同じ seed なら同じ最良の式");

    ep::EvolutionConfig initial = config;
    initial.generations = 0;
    const ep::EvolutionResult gen0 = ep::evolve(initial, fitness);
    check(first.best.fitness >= gen0.best.fitness, "世代を進めても最良の適応度は下がらない");

    bool unique = first.hall_of_fame.size() <= config.hall_of_fame_size;
    for (std::size_t i = 0; i < first.hall_of_fame.size(); ++i) {
        for (std::size_t j = i + 1; j < first.hall_of_fame.size(); ++j) {
            unique = unique && first.hall_of_fame[i].hash != first.hall_of_fame[j].hash;
        }
    }
    check(unique, "殿堂入りはハッシュが重複せず上限内");

    ep::EvolutionConfig empty = config;
    empty.population_size = 0;
    check(!ep::evolve(empty, fitness).valid, "空の個体数では結果なし");
}

// { 責務: [test_tie_order: 同点の個体がハッシュの小さい順に並ぶことを確認する], 処理: ["全個体で適応度を0にする", "殿堂入りの並びがハッシュ昇順か確かめる"], 引数: {}, 戻り値: {} }
void test_tie_order() {
    const ep::FitnessFn flat = [](const ep::EvaluationProgram&) { return 0.0; };
    const ep::EvolutionResult result = ep::evolve(ep::EvolutionConfig{}, flat);
    bool sorted = true;
    for (std::size_t i = 1; i < result.hall_of_fame.size(); ++i) {
        sorted = sorted && result.hall_of_fame[i - 1].hash < result.hall_of_fame[i].hash;
    }
    check(result.valid && sorted, "同点はハッシュの小さい順");
}

// { 責務: [test_manifest: 公式 manifest の固定と改ざん検出を確認する], 処理: ["固定した manifest が検査を通るか確かめる", "式を書き換えた manifest が拒否されるか確かめる"], 引数: {}, 戻り値: {} }
void test_manifest() {
    const ep::OfficialManifest manifest = ep::official_baseline_manifest();
    check(ep::verify_manifest(manifest), "固定した公式 manifest は検査を通る");

    ep::OfficialManifest tampered = manifest;
    tampered.program_text = "dsl_v1 (const 9)";
    check(!ep::verify_manifest(tampered), "式を書き換えた manifest は拒否される");
}

} // namespace

// { 責務: [main: 評価プログラムの試験を全て実行する], 処理: ["各試験を順に呼ぶ", "失敗があれば非0で終わる"], 引数: {}, 戻り値: {"exit_code": "0なら全て成功"} }
int main() {
    test_features_startpos();
    test_evaluate_basic();
    test_protection();
    test_branch_and_trace();
    test_serialization();
    test_hash_distinguishes();
    test_mutation_and_crossover();
    test_tune_constants();
    test_evolve();
    test_tie_order();
    test_manifest();
    if (g_failures != 0) {
        std::cerr << g_failures << " 件の確認に失敗しました\n";
        return 1;
    }
    std::cout << "evaluation_program_test: all checks passed\n";
    return 0;
}
