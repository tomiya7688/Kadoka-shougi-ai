#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/evaluation_program/archive.hpp"
#include "kadoka/evaluation_program/dsl.hpp"
#include "kadoka/evaluation_program/feature_library.hpp"
#include "kadoka/evaluation_program/match_fitness.hpp"
#include "kadoka/evaluation_program/mutation.hpp"
#include "kadoka/evaluation_program/official_manifest.hpp"
#include "kadoka/evaluation_program/optimizer.hpp"
#include "kadoka/evaluation_program/program_evaluator.hpp"
#include "kadoka/movegen.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::evaluation_program::ArchiveEntry;
using kadoka::evaluation_program::DslLimits;
using kadoka::evaluation_program::FeatureVector;
using kadoka::evaluation_program::MatchConfig;
using kadoka::evaluation_program::Node;
using kadoka::evaluation_program::OptimizerConfig;
using kadoka::evaluation_program::ProgramEvaluator;
using kadoka::evaluation_program::SplitMix64;
using kadoka::shogi::Position;

// 通過した検査の数。
int g_passed = 0;

/*
{
  "責務": {
    "require": "条件が偽なら失敗理由つきで例外を投げる"
  },
  "処理": [
    "1: 条件を確かめる",
    "2: 偽なら例外にする"
  ],
  "引数": {
    "condition": "期待する条件",
    "message": "失敗の理由"
  },
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "条件が偽なら"
  }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
    ++g_passed;
}

/*
{
  "責務": {
    "feature": "特徴量の名前から値を取り出す"
  },
  "処理": [
    "1: 名前の添字を探す",
    "2: 値を返す"
  ],
  "引数": {
    "features": "特徴量ベクトル",
    "name": "名前"
  },
  "戻り値": {
    "value": "特徴量の値"
  },
  "副作用": {},
  "エラー": {
    "std::runtime_error": "名前が無ければ"
  }
}
*/
std::int64_t feature(const FeatureVector& features, const std::string& name) {
    const auto index = kadoka::evaluation_program::feature_index(name);
    require(index.has_value(), "特徴量名が見つかりません: " + name);
    return features[*index];
}

/*
{
  "責務": {
    "expect_error": "式の検査が違反を返すことを確かめる"
  },
  "処理": [
    "1: 式を読む",
    "2: 検査する",
    "3: 違反が無ければ失敗にする"
  ],
  "引数": {
    "text": "式のテキスト",
    "limits": "検査の上限"
  },
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "違反が無ければ"
  }
}
*/
void expect_error(const std::string& text, const DslLimits& limits = DslLimits{}) {
    const Node root = kadoka::evaluation_program::parse_program(text);
    require(kadoka::evaluation_program::check_program(root, limits).has_value(), "違反を検出できません: " + text);
}

/*
{
  "責務": {
    "eval_text": "式を読み、検査して評価する"
  },
  "処理": [
    "1: 式を読む",
    "2: 検査する",
    "3: 空の特徴量で評価する"
  ],
  "引数": {
    "text": "式のテキスト"
  },
  "戻り値": {
    "value": "評価値"
  },
  "副作用": {},
  "エラー": {
    "std::runtime_error": "検査に失敗したら"
  }
}
*/
std::int64_t eval_text(const std::string& text) {
    const Node root = kadoka::evaluation_program::parse_program(text);
    require(!kadoka::evaluation_program::check_program(root, DslLimits{}).has_value(), "検査に失敗: " + text);
    return kadoka::evaluation_program::evaluate_program(root, FeatureVector{});
}

/*
{
  "責務": {
    "test_features": "平手の特徴量が期待どおりかを確かめる"
  },
  "処理": [
    "1: 平手の特徴量を計算する",
    "2: 駒数・合法手数・終盤判定を確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_features() {
    const auto features = kadoka::evaluation_program::compute_features(Position::startpos());
    require(kadoka::evaluation_program::kFeatureNames.size() == kadoka::evaluation_program::kFeatureCount,
            "特徴量の名前と個数が一致しません");
    require(feature(features, "own_pawn") == 9 && feature(features, "opp_pawn") == 9, "歩の枚数が違います");
    require(feature(features, "own_lance") == 2, "香の枚数が違います");
    require(feature(features, "own_board_pieces") == 19, "盤上の玉以外の駒数が違います");
    require(feature(features, "non_king_pieces") == 38, "玉以外の駒数の合計が違います");
    require(feature(features, "own_legal_moves") == 30, "手番側の合法手数が違います");
    require(feature(features, "own_legal_moves") == feature(features, "opp_legal_moves"),
            "平手では両側の合法手数が等しいはずです");
    require(feature(features, "own_in_check") == 0, "平手では王手ではありません");
    require(feature(features, "ply") == 1, "平手の手数は1です");
    require(feature(features, "phase_endgame") == 0, "平手は終盤ではありません");
    require(!kadoka::evaluation_program::feature_index("no_such_feature").has_value(), "未知の名前を受け付けています");
}

/*
{
  "責務": {
    "test_dsl_text": "正準形・hash・読み戻しを確かめる"
  },
  "処理": [
    "1: 可換な演算の子の順序を変えても同じ正準形と hash になることを確かめる",
    "2: 読み戻しで同じ正準形になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_dsl_text() {
    using namespace kadoka::evaluation_program;
    const Node a = parse_program("(add 3 $own_pawn)");
    const Node b = parse_program("(add $own_pawn 3)");
    require(to_canonical_text(a) == "(add $own_pawn 3)", "正準形が期待と違います: " + to_canonical_text(a));
    require(to_canonical_text(a) == to_canonical_text(b), "可換な演算の順序で正準形が変わりました");
    require(program_hash(a) == program_hash(b), "同じ正準形で hash が変わりました");
    require(program_hash(a).size() == 16, "hash は16桁の16進のはずです");
    const Node again =
        parse_program(to_canonical_text(parse_program("(sub (max 1 $opp_pawn) (sum_range $own_pawn 2))")));
    require(to_canonical_text(again) == "(sub (max $opp_pawn 1) (sum_range $own_pawn 2))",
            "読み戻しの正準形が違います");
    require(program_hash(a) != program_hash(parse_program("(add 4 $own_pawn)")), "異なる式で hash が一致しました");
}

/*
{
  "責務": {
    "test_dsl_check": "型・arity・深さ・費用・範囲の違反を検出できることを確かめる"
  },
  "処理": [
    "1: 正しい式が通ることを確かめる",
    "2: 型・範囲・深さ・費用の違反を検出する"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_dsl_check() {
    using namespace kadoka::evaluation_program;
    require(!check_program(parse_program("(add $own_pawn 3)"), DslLimits{}).has_value(), "正しい式を拒否しました");
    expect_error("(add (lt 1 2) 3)");
    expect_error("(lt 1 2)");
    expect_error("(if 1 2 3)");
    expect_error("(if (lt 1 2) 2 (lt 1 2))");
    expect_error("(sum_range $phase_endgame 2)");
    expect_error("(sum_range $own_pawn 0)");
    expect_error("(sum_range $own_pawn 17)");
    expect_error("(mul 100001 1)");

    std::string deep = "1";
    for (int i = 0; i < 10; ++i)
        deep = "(abs " + deep + ")";
    expect_error(deep);

    // 深さは浅いまま費用だけを超える式（32個の有界ループを平衡に足す）。
    std::vector<std::string> level(32, "(sum_range $own_pawn 16)");
    while (level.size() > 1) {
        std::vector<std::string> next;
        for (std::size_t i = 0; i < level.size(); i += 2)
            next.push_back("(add " + level[i] + " " + level[i + 1] + ")");
        level = next;
    }
    require(program_cost(parse_program(level[0])) > DslLimits{}.max_ops, "費用の試験式が上限を超えていません");
    expect_error(level[0]);

    // 読み込みの失敗は例外で知らせる。
    bool threw = false;
    try {
        (void)parse_program("(foo 1)");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "未知の演算子を受け付けました");
    threw = false;
    try {
        (void)parse_program("(add 1 2");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "閉じ括弧の不足を受け付けました");
}

/*
{
  "責務": {
    "test_dsl_eval": "保護演算と飽和と有界ループの値を確かめる"
  },
  "処理": [
    "1: 0除算・切り捨て・比率・対数・平方根を確かめる",
    "2: 飽和と条件分岐と有界ループを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_dsl_eval() {
    using namespace kadoka::evaluation_program;
    require(eval_text("(div 7 0)") == 0, "0除算は0のはずです");
    require(eval_text("(div -7 2)") == -3, "整数除算は0方向へ切り捨てるはずです");
    require(eval_text("(ratio 1 3)") == 250, "比率は a / (a + b) の千分率のはずです");
    require(eval_text("(ratio 0 0)") == 0, "分母0の比率は0のはずです");
    require(eval_text("(log2 8)") == 3 && eval_text("(log2 0)") == 0, "対数の値が違います");
    require(eval_text("(sqrt 17)") == 4 && eval_text("(sqrt -5)") == 0, "平方根の値が違います");
    require(eval_text("(clamp 15 0 10)") == 10 && eval_text("(abs -4)") == 4, "clamp または abs が違います");
    require(eval_text("(if (lt 1 2) 5 6)") == 5, "if の値が違います");
    // 根は Int でなければならないので、論理演算は if で包んで確かめる。
    require(eval_text("(if (and (lt 1 2) (not (eq 1 1))) 1 0)") == 0, "論理演算の値が違います");
    require(eval_text("(if (or (lt 2 1) (eq 1 1)) 7 0)") == 7, "論理和の値が違います");
    require(eval_text("(mul (mul 100000 100000) (mul 100000 100000))") == kadoka::evaluation_program::kValueLimit,
            "積は上限へ飽和するはずです");
    const auto features = kadoka::evaluation_program::compute_features(Position::startpos());
    const Node loop = parse_program("(sum_range $own_pawn 2)");
    require(kadoka::evaluation_program::evaluate_program(loop, features) == 11, "有界ループの和が違います");
}

/*
{
  "責務": {
    "test_evaluator_and_trace": "評価関数の対称性・内訳・探索との接続を確かめる"
  },
  "処理": [
    "1: 平手の対称な式が0になることを確かめる",
    "2: 不正な式を拒否することを確かめる",
    "3: 内訳の項数を確かめる",
    "4: 探索が手を返すことを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_evaluator_and_trace() {
    using namespace kadoka::evaluation_program;
    const ProgramEvaluator symmetric(parse_program("(sub $own_legal_moves $opp_legal_moves)"));
    require(symmetric.evaluate(Position::startpos()) == 0, "平手の対称な式は0のはずです");
    require(symmetric.hash() == program_hash(symmetric.program()), "評価関数の hash が式の hash と一致しません");

    bool threw = false;
    try {
        const ProgramEvaluator invalid(parse_program("(lt 1 2)"));
        (void)invalid;
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "型の違う式で評価関数を作れてしまいました");

    const Node sum = parse_program("(add (sub $own_pawn $opp_pawn) 4)");
    const auto trace = trace_program(sum, Position::startpos());
    require(trace.terms.size() == 2, "根の直下の項数が違います");
    require(trace.total == 4, "内訳の合計が違います");
    require(trace.branch.empty(), "根が if でないのに枝が入っています");
    const auto branch_trace = trace_program(parse_program("(if (lt 1 2) 5 6)"), Position::startpos());
    require(branch_trace.branch == "then", "if の枝が違います");

    // 木の全節点: 根・sub・own_pawn・opp_pawn・定数4 の5個で、根の値は total と一致する。
    require(trace.nodes.size() == 5, "全節点の数が違います");
    require(trace.nodes.front().path == "/" && trace.nodes.front().value == trace.total, "根の節点の内訳が違います");
    const auto find_node = [&trace](const std::string& path) -> const SubtreeTerm* {
        for (const auto& node : trace.nodes) {
            if (node.path == path)
                return &node;
        }
        return nullptr;
    };
    const SubtreeTerm* constant_node = find_node("/1");
    require(constant_node != nullptr && constant_node->value == 4, "定数の節点の内訳が違います");
    const SubtreeTerm* sub_node = find_node("/0");
    const SubtreeTerm* own_node = find_node("/0/0");
    const SubtreeTerm* opp_node = find_node("/0/1");
    require(sub_node != nullptr && own_node != nullptr && opp_node != nullptr, "子の節点の位置が違います");
    require(sub_node->value == own_node->value - opp_node->value, "部分木の値が子の値と合いません");
    require(find_node("/0/2") == nullptr, "存在しない位置の節点があります");
    // if の全節点: 根・lt・1・2・then の5・else の6 の6個。
    require(branch_trace.nodes.size() == 6 && branch_trace.nodes.front().value == 5, "if の全節点の内訳が違います");

    const ProgramEvaluator material(parse_program("(sub $own_board_pieces $opp_board_pieces)"));
    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = 1;
    options.node_limit = 1000;
    const auto result = kadoka::alpha_beta::AlphaBetaSearch(material).search(Position::startpos(), options);
    require(result.best_move.has_value(), "探索が手を返しませんでした");
}

/*
{
  "責務": {
    "test_mutation": "乱数・ランダム生成・係数変異・構造変異・交叉が型と上限を保つことを確かめる"
  },
  "処理": [
    "1: 乱数の再現性を確かめる",
    "2: ランダム生成が検査を通ることを確かめる",
    "3: 係数変異で定数だけが変わることを確かめる",
    "4: 交叉の型を確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_mutation() {
    using namespace kadoka::evaluation_program;
    SplitMix64 first(42);
    SplitMix64 second(42);
    for (int i = 0; i < 8; ++i)
        require(first.next() == second.next(), "同じ種で乱数列が違います");
    for (int i = 0; i < 50; ++i)
        require(first.below(7) < 7, "below が上限を超えました");

    const DslLimits limits{};
    SplitMix64 rng(7);
    std::vector<Node> programs;
    for (int i = 0; i < 40; ++i) {
        Node program = random_program(rng, limits);
        require(!check_program(program, limits).has_value(), "ランダム生成が検査を通りません");
        require(node_type(program) == Type::Int, "ランダム生成の根が Int ではありません");
        programs.push_back(std::move(program));
    }

    SplitMix64 same_a(99);
    SplitMix64 same_b(99);
    require(to_canonical_text(random_program(same_a, limits)) == to_canonical_text(random_program(same_b, limits)),
            "同じ種でランダム生成の結果が違います");

    const Node base = parse_program("(add 3 $own_pawn)");
    bool changed = false;
    for (int i = 0; i < 10 && !changed; ++i) {
        const Node child = mutate_coefficient(base, rng);
        require(!check_program(child, limits).has_value(), "係数変異の子が検査を通りません");
        changed = to_canonical_text(child) != to_canonical_text(base);
        require(to_canonical_text(child).find("$own_pawn") != std::string::npos, "係数変異が特徴量を消しました");
    }
    require(changed, "係数変異が定数を変えませんでした");

    int crossed = 0;
    for (std::size_t i = 0; i + 1 < programs.size(); ++i) {
        const auto child = crossover(programs[i], programs[i + 1], rng);
        if (!child)
            continue;
        ++crossed;
        require(node_type(*child) == Type::Int, "交叉の子の根が Int ではありません");
    }
    require(crossed > 0, "交叉が一度も成立しませんでした");

    for (const auto& program : programs) {
        const Node child = mutate_structure(program, rng, limits);
        require(node_type(child) == Type::Int, "構造変異で型が変わりました");
    }
}

/*
{
  "責務": {
    "test_optimizer": "進化が決定的で、集団・殿堂・系譜の規則を保つことを確かめる"
  },
  "処理": [
    "1: 同じ条件で2回進化し結果が同じことを確かめる",
    "2: 集団と殿堂の規則を確かめる",
    "3: 不正な設定を拒否する",
    "4: 定数調整が悪化させないことを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_optimizer() {
    using namespace kadoka::evaluation_program;
    // 固定の特徴量での評価が100に近いほど良いという、対局を使わない適応度。
    FeatureVector sample{};
    for (std::size_t i = 0; i < sample.size(); ++i)
        sample[i] = static_cast<std::int64_t>(i) + 1;
    const FitnessFunction fitness = [&sample](const Node& program) {
        const std::int64_t value = evaluate_program(program, sample);
        return -static_cast<double>(std::llabs(value - 100)) / 100.0;
    };

    OptimizerConfig config;
    config.population_size = 8;
    config.generations = 3;
    config.elite_count = 2;
    config.tournament_size = 2;
    config.hall_of_fame_size = 4;
    config.seed = 7;
    const auto first = run_search(config, fitness);
    const auto second = run_search(config, fitness);
    require(first.generations.size() == 4, "世代の要約の数が違います");
    require(first.hall_of_fame.size() == second.hall_of_fame.size(), "同じ条件で殿堂の大きさが違います");
    for (std::size_t i = 0; i < first.hall_of_fame.size(); ++i)
        require(first.hall_of_fame[i].hash == second.hall_of_fame[i].hash, "同じ条件で殿堂の結果が違います");

    require(!first.hall_of_fame.empty() && first.hall_of_fame.size() <= 4, "殿堂の大きさが違います");
    for (std::size_t i = 0; i < first.hall_of_fame.size(); ++i) {
        for (std::size_t j = i + 1; j < first.hall_of_fame.size(); ++j)
            require(first.hall_of_fame[i].hash != first.hall_of_fame[j].hash, "殿堂に同じ hash があります");
        if (i > 0)
            require(first.hall_of_fame[i - 1].fitness >= first.hall_of_fame[i].fitness, "殿堂が良い順ではありません");
    }
    for (const auto& individual : first.population) {
        require(!check_program(individual.program, config.limits).has_value(), "集団に検査で落ちる式があります");
        require(individual.hash == program_hash(individual.program), "個体の hash が式と一致しません");
        if (individual.generation > 0)
            require(!individual.provenance.parent_hash.empty(), "世代の系譜に親がありません");
    }

    OptimizerConfig invalid = config;
    invalid.population_size = 1;
    bool threw = false;
    try {
        (void)run_search(invalid, fitness);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "集団の大きさ1を受け付けました");

    const Node start = parse_program("(add $own_pawn 3)");
    const Node tuned = tune_constants(start, fitness, 30, 5, DslLimits{});
    require(fitness(tuned) >= fitness(start), "定数調整で適応度が下がりました");
    require(!check_program(tuned, DslLimits{}).has_value(), "定数調整の結果が検査を通りません");
}

/*
{
  "責務": {
    "test_match": "開始局面が決定的で、対局の得点と適応度が範囲内で、検査用の種が学習の種と分かれることを確かめる"
  },
  "処理": [
    "1: 開始局面の再現性を確かめる",
    "2: 1局の得点の値を確かめる",
    "3: 適応度の範囲を確かめる",
    "4: 同じ種の検査を拒否する"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_match() {
    using namespace kadoka::evaluation_program;
    const auto openings = make_openings(1, 4, 11);
    const auto again = make_openings(1, 4, 11);
    require(openings.size() == 1 && again.size() == 1, "開始局面の数が違います");
    require(openings[0].to_sfen() == again[0].to_sfen(), "同じ種で開始局面が違います");

    MatchConfig config;
    config.opening_count = 1;
    config.opening_plies = 4;
    config.max_plies = 12;
    config.search_depth = 1;
    config.node_limit = 200;
    config.seed = 11;

    const kadoka::alpha_beta::MaterialEvaluator material;
    const kadoka::alpha_beta::KingSafetyEvaluator king;
    const double score = play_game(material, king, openings[0], true, config);
    require(score == 0.0 || score == 0.5 || score == 1.0, "1局の得点が0・0.5・1のどれでもありません");

    const double fitness =
        program_fitness(parse_program("(sub $own_board_pieces $opp_board_pieces)"), openings, config);
    require(fitness >= 0.0 && fitness <= 1.0, "適応度が0以上1以下ではありません");

    bool threw = false;
    try {
        (void)held_out_rate(parse_program("(add 1 1)"), config, config.seed);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "検査用の種が学習の種と同じでも受け付けました");
}

/*
{
  "責務": {
    "test_archive_and_manifest": "保存と読込が往復し、hash の改ざんを検出し、manifest が登録の未達を示すことを確かめる"
  },
  "処理": [
    "1: 小さな進化の結果を保存して読み戻す",
    "2: hash の不一致と版の不一致を拒否する",
    "3: manifest の内容を確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_archive_and_manifest() {
    using namespace kadoka::evaluation_program;
    FeatureVector sample{};
    for (std::size_t i = 0; i < sample.size(); ++i)
        sample[i] = static_cast<std::int64_t>(i % 5);
    const FitnessFunction fitness = [&sample](const Node& program) {
        return static_cast<double>(evaluate_program(program, sample)) / 1000.0;
    };
    OptimizerConfig config;
    config.population_size = 4;
    config.generations = 2;
    config.elite_count = 1;
    config.hall_of_fame_size = 2;
    config.seed = 3;
    const auto outcome = run_search(config, fitness);

    const std::string text = serialize_archive(outcome);
    const LoadedArchive loaded = parse_archive(text);
    require(loaded.entries.size() == outcome.population.size() + outcome.hall_of_fame.size(),
            "読み込んだ個体の数が違います");
    require(loaded.generations.size() == outcome.generations.size(), "読み込んだ世代の数が違います");
    for (const auto& entry : loaded.entries)
        require(entry.hash == program_hash(entry.program), "読み込んだ hash が式と一致しません");

    bool threw = false;
    try {
        (void)parse_archive("evaluation_program_archive_v0\n");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "版の違うアーカイブを受け付けました");

    const std::string tampered = std::string(kArchiveFormatVersion) +
                                 "\ndsl_version\tdsl_v1\nfeature_library_version\tfeature_library_v2\n"
                                 "population\t0\t0\t0000000000000000\tgeneration\t-\t-\t$own_pawn\n";
    threw = false;
    try {
        (void)parse_archive(tampered);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "hash の不一致を検出できませんでした");

    const auto& champion = outcome.hall_of_fame.front();
    const std::string manifest = build_official_manifest(champion, config, MatchConfig{}, 0.5, 77);
    require(manifest.find(champion.hash) != std::string::npos, "manifest に hash がありません");
    require(manifest.find("not_registered") != std::string::npos, "manifest に登録の未達がありません");
    require(manifest.find("#302") != std::string::npos && manifest.find("#317") != std::string::npos,
            "manifest に依存 Issue の番号がありません");
}

/*
{
  "責務": {
    "test_expert_and_usi": "記号 Expert の順位と USI 形式の文字列を確かめる"
  },
  "処理": [
    "1: 候補手の数と並び順を確かめる",
    "2: 打つ手と通常の手の文字列を確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::runtime_error": "不一致なら"
  }
}
*/
void test_expert_and_usi() {
    using namespace kadoka::evaluation_program;
    const ProgramEvaluator evaluator(parse_program("(sub $own_legal_moves $opp_legal_moves)"));
    const auto response = answer_symbolic_expert(evaluator, Position::startpos());
    require(response.ranking.size() == kadoka::shogi::generate_legal_moves(Position::startpos()).size(),
            "候補手の数が合法手の数と違います");
    for (std::size_t i = 1; i < response.ranking.size(); ++i)
        require(response.ranking[i - 1].score >= response.ranking[i].score, "候補手が評価の大きい順ではありません");
    require(response.program_hash == evaluator.hash(), "応答の hash が評価関数と一致しません");
    require(response.dsl_version == "dsl_v1", "応答の DSL の版が違います");

    kadoka::shogi::Move step;
    step.from = kadoka::shogi::Square{7, 7};
    step.to = kadoka::shogi::Square{7, 6};
    require(move_to_usi(step) == "7g7f", "通常の手の USI が違います");
    kadoka::shogi::Move drop;
    drop.to = kadoka::shogi::Square{5, 5};
    drop.drop_piece = kadoka::shogi::PieceType::Pawn;
    require(move_to_usi(drop) == "P*5e", "打つ手の USI が違います");
}

} // namespace

/*
{
  "責務": {
    "main": "評価式の仕組みの検査をすべて実行し、結果を表示する"
  },
  "処理": [
    "1: 各検査を順に実行する",
    "2: 失敗があれば理由を表示して失敗を返す"
  ],
  "引数": {},
  "戻り値": {
    "exit_code": "全て通れば0"
  },
  "副作用": [
    "標準出力へ結果を書く"
  ],
  "エラー": [
    "検査が失敗すると1を返す"
  ]
}
*/
int main() {
    try {
        test_features();
        test_dsl_text();
        test_dsl_check();
        test_dsl_eval();
        test_evaluator_and_trace();
        test_mutation();
        test_optimizer();
        test_match();
        test_archive_and_manifest();
        test_expert_and_usi();
    } catch (const std::exception& error) {
        std::cerr << "失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "evaluation_program_test: 通過=" << g_passed << '\n';
    return 0;
}
