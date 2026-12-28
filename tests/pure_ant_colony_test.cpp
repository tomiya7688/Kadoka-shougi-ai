#include "kadoka/ant_colony/food_map.hpp"
#include "kadoka/ant_colony/genome.hpp"
#include "kadoka/ant_colony/swarm_decision.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/*
{
  "責務": "expect: 失敗した契約検証をテスト失敗へ変換する（Issue #324）",
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "処理": ["1: 条件が偽なら例外を送出する"],
  "戻り値": "なし"
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "expect_throws: 関数が例外を送出することを検証する",
  "引数": { "action": "実行する処理", "message": "例外が出なかった時の失敗理由" },
  "処理": ["1: 処理を実行する", "2: 例外が出ればtrueを確かめて戻る", "3: 出なければ失敗にする"],
  "戻り値": "なし"
}
*/
template <typename Action> void expect_throws(Action action, const char* message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": "test_food_map_is_bijection: 餌IDが入力順の添字で、合法手キーと1対1に対応することを検証する",
  "処理": ["1: 3件の合法手から餌を作る", "2: 餌IDと合法手キーを双方向に引く", "3: 一覧に無いキーはnulloptになることを確かめる"],
  "戻り値": "なし"
}
*/
void test_food_map_is_bijection() {
    const kadoka::ant_colony::FoodMap map({"7g7f", "2h2b+", "P*5e"});
    expect(map.food_count() == 3, "food_count must equal the number of legal moves");
    for (kadoka::ant_colony::FoodId food = 0; food < map.food_count(); ++food) {
        const std::string& key = map.move_key_of(food);
        const auto back = map.food_id_of(key);
        expect(back.has_value() && *back == food, "food_id_of must invert move_key_of");
    }
    expect(map.move_key_of(0) == "7g7f", "food 0 must be the first legal move");
    expect(!map.food_id_of("unknown").has_value(), "unknown move key must not map to a food");
    expect_throws([&map] { (void)map.move_key_of(3); }, "out of range food id must throw");
}

/*
{
  "責務": "test_food_map_rejects_invalid_input: 空の合法手と重複した合法手を拒否することを検証する",
  "処理": ["1: 空の一覧で例外になることを確かめる", "2: 重複した一覧で例外になることを確かめる"],
  "戻り値": "なし"
}
*/
void test_food_map_rejects_invalid_input() {
    expect_throws([] { kadoka::ant_colony::FoodMap empty(std::vector<std::string>{}); },
                  "empty legal move list must be rejected");
    expect_throws([] { kadoka::ant_colony::FoodMap dup({"7g7f", "2g2f", "7g7f"}); },
                  "duplicate legal move key must be rejected");
}

/*
{
  "責務": "test_select_food_argmax: 最も多くのアリが集まった餌を選ぶことを検証する",
  "処理": ["1: 中央付近の餌が最大の場合を調べる", "2: 同点が無いので tied_count が1になることを確かめる"],
  "戻り値": "なし"
}
*/
void test_select_food_argmax() {
    const auto decision = kadoka::ant_colony::select_food({3, 9, 4}, kadoka::ant_colony::TieBreak::LowestFoodId, 0);
    expect(decision.food_id == 1, "argmax must pick the food with the most ants");
    expect(decision.ant_count == 9, "ant_count must be the maximum count");
    expect(decision.tied_count == 1, "tied_count must be 1 without a tie");
}

/*
{
  "責務": "test_select_food_tie_break: 同点の時に最小の餌IDを選び、seed付きの選択は同じseedで再現することを検証する",
  "処理": [
    "1: LowestFoodId で同点の最小IDを選ぶ",
    "2: 同点の数を記録する",
    "3: Seeded は同じseedで同じ結果になり、同点の中から選ぶことを確かめる"
  ],
  "戻り値": "なし"
}
*/
void test_select_food_tie_break() {
    const std::vector<std::uint64_t> counts{5, 7, 2, 7, 7};
    const auto lowest = kadoka::ant_colony::select_food(counts, kadoka::ant_colony::TieBreak::LowestFoodId, 99);
    expect(lowest.food_id == 1, "LowestFoodId must pick the smallest tied food id");
    expect(lowest.tied_count == 3, "tied_count must count all tied foods");

    const auto first = kadoka::ant_colony::select_food(counts, kadoka::ant_colony::TieBreak::Seeded, 12345);
    const auto again = kadoka::ant_colony::select_food(counts, kadoka::ant_colony::TieBreak::Seeded, 12345);
    expect(first.food_id == again.food_id, "same seed must give the same food");
    const std::vector<kadoka::ant_colony::FoodId> tied{1, 3, 4};
    bool in_tied = false;
    for (const auto food : tied) {
        in_tied = in_tied || food == first.food_id;
    }
    expect(in_tied, "seeded tie-break must choose among the tied foods");
}

/*
{
  "責務": "test_select_food_edges: 空の入力を拒否し、全餌が0匹の時も決定的に選ぶことを検証する",
  "処理": ["1: 空の入力で例外になることを確かめる", "2: 全て0のとき ant_count が0で、同点数が餌数と一致することを確かめる"],
  "戻り値": "なし"
}
*/
void test_select_food_edges() {
    expect_throws([] { (void)kadoka::ant_colony::select_food({}, kadoka::ant_colony::TieBreak::LowestFoodId, 0); },
                  "empty counts must be rejected");
    const auto none = kadoka::ant_colony::select_food({0, 0, 0}, kadoka::ant_colony::TieBreak::LowestFoodId, 0);
    expect(none.ant_count == 0, "all-zero counts must report ant_count 0 for the caller to detect");
    expect(none.food_id == 0 && none.tied_count == 3, "all-zero counts must tie across every food");
}

/*
{
  "責務": "test_selection_is_permutation_invariant: 合法手の並べ替えで、選ばれる合法手が変わらないことを検証する（餌配置の位置への依存を防ぐ）",
  "処理": [
    "1: 元の順序で餌を作り、アリ数の表を作る",
    "2: 同じ合法手を逆順に並べ、アリ数も同じ合法手ごとに並べ替える",
    "3: 両方で選ばれた合法手が同じことを確かめる"
  ],
  "戻り値": "なし"
}
*/
void test_selection_is_permutation_invariant() {
    const std::vector<std::string> keys{"7g7f", "2g2f", "6i7h", "5i5h"};
    const std::map<std::string, std::uint64_t> counts{{"7g7f", 4}, {"2g2f", 11}, {"6i7h", 2}, {"5i5h", 6}};

    const kadoka::ant_colony::FoodMap original(keys);
    std::vector<std::uint64_t> original_counts;
    for (kadoka::ant_colony::FoodId food = 0; food < original.food_count(); ++food) {
        original_counts.push_back(counts.at(original.move_key_of(food)));
    }

    std::vector<std::string> reversed(keys.rbegin(), keys.rend());
    const kadoka::ant_colony::FoodMap permuted(reversed);
    std::vector<std::uint64_t> permuted_counts;
    for (kadoka::ant_colony::FoodId food = 0; food < permuted.food_count(); ++food) {
        permuted_counts.push_back(counts.at(permuted.move_key_of(food)));
    }

    const auto a = kadoka::ant_colony::select_food(original_counts, kadoka::ant_colony::TieBreak::LowestFoodId, 0);
    const auto b = kadoka::ant_colony::select_food(permuted_counts, kadoka::ant_colony::TieBreak::LowestFoodId, 0);
    expect(original.move_key_of(a.food_id) == permuted.move_key_of(b.food_id),
           "permuting food order must not change the selected legal move");
}

/*
{
  "責務": "test_genome_validation: 遺伝子の範囲検査を検証する",
  "処理": [
    "1: 既定の値（全て0）は半径の項目で拒否されることを確かめる",
    "2: 範囲内の値は通ることを確かめる",
    "3: 割合の上限超え、速度の0、NaNをそれぞれ拒否することを確かめる"
  ],
  "戻り値": "なし"
}
*/
void test_genome_validation() {
    kadoka::ant_colony::AntGenome genome{};
    expect(kadoka::ant_colony::validate_genome(genome).has_value(), "all-zero genome must be rejected");

    genome = {.sensor_radius = 2.5,
              .turn_rate = 0.3,
              .max_speed = 1.0,
              .pheromone_deposit = 0.5,
              .persistence = 0.8,
              .noise = 0.0};
    expect(!kadoka::ant_colony::validate_genome(genome).has_value(), "in-range genome must be accepted");

    auto over = genome;
    over.turn_rate = 1.5;
    auto error = kadoka::ant_colony::validate_genome(over);
    expect(error.has_value() && error->find("turn_rate") != std::string::npos, "turn_rate above 1 must name the field");

    auto zero_speed = genome;
    zero_speed.max_speed = 0.0;
    expect(kadoka::ant_colony::validate_genome(zero_speed).has_value(), "zero max_speed must be rejected");

    auto nan = genome;
    nan.noise = std::numeric_limits<double>::quiet_NaN();
    expect(kadoka::ant_colony::validate_genome(nan).has_value(), "NaN must be rejected");
}

/*
{
  "責務": "test_genome_hash: 遺伝子のハッシュが同じ値で一致し、1項目の違いで変わることを検証する",
  "処理": ["1: 同じ値のハッシュが一致することを確かめる", "2: 1項目だけ変えるとハッシュが変わることを確かめる"],
  "戻り値": "なし"
}
*/
void test_genome_hash() {
    const kadoka::ant_colony::AntGenome a{.sensor_radius = 2.0,
                                          .turn_rate = 0.1,
                                          .max_speed = 1.0,
                                          .pheromone_deposit = 0.2,
                                          .persistence = 0.3,
                                          .noise = 0.4};
    auto b = a;
    expect(kadoka::ant_colony::genome_hash(a) == kadoka::ant_colony::genome_hash(b), "equal genomes must hash equally");
    b.noise = 0.5;
    expect(kadoka::ant_colony::genome_hash(a) != kadoka::ant_colony::genome_hash(b),
           "a changed field must change the hash");
}

} // namespace

/*
{
  "責務": "main: アリの巣 v1 の契約（餌の対応、選択、遺伝子）の試験を順に実行する",
  "処理": ["1: 各試験を実行する", "2: 失敗した試験の理由を表示する", "3: 全て成功なら0、失敗があれば1を返す"],
  "戻り値": { "exit_code": "0は全成功、1は失敗あり" }
}
*/
int main() {
    const std::map<std::string, void (*)()> tests{
        {"food_map_is_bijection", test_food_map_is_bijection},
        {"food_map_rejects_invalid_input", test_food_map_rejects_invalid_input},
        {"select_food_argmax", test_select_food_argmax},
        {"select_food_tie_break", test_select_food_tie_break},
        {"select_food_edges", test_select_food_edges},
        {"selection_is_permutation_invariant", test_selection_is_permutation_invariant},
        {"genome_validation", test_genome_validation},
        {"genome_hash", test_genome_hash},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
