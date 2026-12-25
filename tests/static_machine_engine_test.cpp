#include "kadoka/dynamic_machine/board_delta.hpp"
#include "kadoka/dynamic_machine/dynamic_machine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/static_machine/static_machine_engine.hpp"

#include <cmath>
#include <cstddef>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::static_machine::StaticChoice;
using kadoka::static_machine::StaticMachine;
using kadoka::static_machine::StaticMachineOptions;

// 取る手と利きの変化がある局面（黒の飛車が白の歩を取れる）。
const char* kCaptureSfen = "4k4/9/9/9/4p4/9/4R4/9/4K4 b - 1";
// 黒の玉が詰まされている局面（合法手が無い）。
const char* kMateSfen = "4k4/9/9/9/9/9/9/3grg3/4K4 b - 1";

/*
{
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "same_move": "2つの指し手が同じかを比べる" },
  "処理": ["移動元の有無・移動元・行先・打つ駒・成りを比べる"],
  "引数": {
    "left": "比較する指し手",
    "right": "比較する指し手"
  },
  "戻り値": { "same": "同じなら true" },
  "副作用": "なし",
  "エラー": {}
}
*/
bool same_move(const Move& left, const Move& right) {
    return left.from.has_value() == right.from.has_value() &&
           (!left.from || (left.from->file == right.from->file && left.from->rank == right.from->rank)) &&
           left.to.file == right.to.file && left.to.rank == right.to.rank && left.drop_piece == right.drop_piece &&
           left.promote == right.promote;
}

/*
{
  "責務": { "mover_material": "着手した側から見た、着手後の局面の材料差（盤上と持駒の駒価値の差）を求める" },
  "処理": ["着手後の局面の特徴量を作る", "手番側と相手側の盤上・持駒の価値を比べる"],
  "引数": {
    "after": "着手後の局面",
    "mover": "着手した側の色"
  },
  "戻り値": { "difference": "着手した側から見た材料差" },
  "副作用": "なし",
  "エラー": {}
}
*/
int mover_material(const Position& after, kadoka::shogi::Color mover) {
    const auto features = kadoka::dynamic_machine::extract_features(after);
    const std::size_t m = static_cast<std::size_t>(mover);
    const std::size_t o = 1 - m;
    return features.material_on_board[m] + features.material_in_hand[m] - features.material_on_board[o] -
           features.material_in_hand[o];
}

/*
{
  "責務": { "test_names": "公式Pureと強さガード変種の識別名を確かめる" },
  "処理": ["既定設定の名前が公式Pureの識別名と一致することを確かめる", "epsilon を指定すると強さガード変種の名前になることを確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_names() {
    using kadoka::static_machine::kPureName;
    using kadoka::static_machine::kStrengthGuardName;
    const StaticMachine pure;
    require(pure.name() == std::string(kPureName), "default machine must use the pure name");
    require(std::string(kPureName) == "pure_static_position_v1", "pure name must be pure_static_position_v1");
    StaticMachineOptions options;
    options.strength_guard_epsilon = 0.0;
    const StaticMachine guarded(options);
    require(guarded.name() == std::string(kStrengthGuardName), "guarded machine must use the guard name");
    require(std::string(kStrengthGuardName) != std::string(kPureName), "guard name must differ from the pure name");
}

/*
{
  "責務": { "test_choice_is_argmin": "選ばれた手の変化量が全合法手の最小値に等しく、同じ局面で同じ手を返すことを確かめる" },
  "処理": [
    "全合法手の BoardDelta を #359 の評価器で独立に求め、最小値を作る",
    "choose の結果の総量がその最小値に等しいことを確かめる",
    "choose を2回呼んで同じ手になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_choice_is_argmin() {
    using kadoka::dynamic_machine::BoardDeltaEvaluator;
    for (const char* sfen : {kCaptureSfen, "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"}) {
        const Position position = Position::from_sfen(sfen);
        const BoardDeltaEvaluator evaluator;
        const auto before = kadoka::dynamic_machine::extract_features(position);
        double minimum = std::numeric_limits<double>::infinity();
        for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
            const Position after = position.after_move(move);
            const double total = evaluator.evaluate(before, kadoka::dynamic_machine::extract_features(after)).total;
            if (total < minimum)
                minimum = total;
        }

        const StaticMachine machine;
        const StaticChoice choice = machine.choose(position);
        require(std::abs(choice.signature.total - minimum) < 1e-12,
                "chosen BoardDelta must equal the minimum over all legal moves");
        require(choice.candidates == kadoka::shogi::generate_legal_moves(position).size(),
                "candidate count must equal the number of legal moves");
        require(choice.guarded == choice.candidates, "pure selection must not restrict candidates");

        // 変化量は #359 の evaluate(Position, Position) と同じ値であること（契約の共有）。
        const auto direct = evaluator.evaluate(position, position.after_move(choice.move));
        require(std::abs(direct.total - choice.signature.total) < 1e-12,
                "signature must match the shared BoardDelta contract");

        const StaticChoice again = machine.choose(position);
        require(same_move(again.move, choice.move), "choice must be deterministic");
    }
}

/*
{
  "責務": { "test_static_not_above_dynamic": "同じ局面で、静かな手の変化量が動的な手（最大）以下になることを確かめる" },
  "処理": ["StaticMachine と DynamicMachine の選択の総量を比べる"],
  "引数": {},
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "逆転したとき" }
}
*/
void test_static_not_above_dynamic() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const StaticChoice quiet = StaticMachine{}.choose(position);
    const auto loud = kadoka::dynamic_machine::DynamicMachine{}.choose(position);
    require(quiet.signature.total <= loud.signature.total,
            "static choice must not exceed the dynamic choice on the same contract");
}

/*
{
  "責務": { "test_search_matches_choice": "search が choose と同じ手を返し、評価数と深さを正しく詰めることを確かめる" },
  "処理": ["search の結果の手を choose の手と比べる", "深さが1で候補数と評価数が一致することを確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_search_matches_choice() {
    const Position position = Position::from_sfen(kCaptureSfen);
    StaticMachine machine;
    const StaticChoice choice = machine.choose(position);
    const auto result = machine.search(position, kadoka::shogi::SearchLimits{});
    require(same_move(result.best_move, choice.move), "search must return the chosen move");
    require(result.action != kadoka::shogi::EngineAction::Resign, "search with legal moves must not resign");
    require(result.depth == 1, "one-ply selection must report depth 1");
    require(result.nodes == choice.candidates, "nodes must equal the number of evaluated candidates");
}

/*
{
  "責務": { "test_no_legal_moves": "合法手が無い局面で search が投了を返し、choose が例外を出すことを確かめる" },
  "処理": ["search の結果が投了で手が空であることを確かめる", "choose が invalid_argument を送出することを確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と異なるとき" }
}
*/
void test_no_legal_moves() {
    const Position mate = Position::from_sfen(kMateSfen);
    require(kadoka::shogi::generate_legal_moves(mate).empty(), "fixture must have no legal moves");
    StaticMachine machine;
    const auto result = machine.search(mate, kadoka::shogi::SearchLimits{});
    require(result.action == kadoka::shogi::EngineAction::Resign, "search without legal moves must resign");
    bool threw = false;
    try {
        (void)machine.choose(mate);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "choose without legal moves must throw invalid_argument");
}

/*
{
  "責務": { "test_strength_guard": "強さガード変種が最良の材料差から epsilon 以内の手だけに絞ることを確かめる" },
  "処理": [
    "全合法手の材料差から最良値を独立に求める",
    "epsilon 0 の変種が最良の材料差の手だけを選ぶことを確かめる",
    "通過数が1以上で候補数以下であることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_strength_guard() {
    const Position position = Position::from_sfen(kCaptureSfen);
    int best = std::numeric_limits<int>::min();
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        const int material = mover_material(position.after_move(move), position.side_to_move());
        if (material > best)
            best = material;
    }
    StaticMachineOptions options;
    options.strength_guard_epsilon = 0.0;
    const StaticChoice choice = StaticMachine(options).choose(position);
    require(mover_material(position.after_move(choice.move), position.side_to_move()) == best,
            "epsilon 0 must choose among the best material moves");
    require(choice.guarded >= 1 && choice.guarded <= choice.candidates,
            "guarded count must be between 1 and the candidate count");
}

/*
{
  "責務": { "test_invalid_options_throw": "強さガードの epsilon が負または非有限のとき拒否されることを確かめる" },
  "処理": ["負・NaN・無限大の epsilon で構築が invalid_argument を送出することを確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "拒否されないとき" }
}
*/
void test_invalid_options_throw() {
    for (const double epsilon :
         {-1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
        StaticMachineOptions options;
        options.strength_guard_epsilon = epsilon;
        bool threw = false;
        try {
            StaticMachine machine(options);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        require(threw, "invalid epsilon must be rejected");
    }
}

/*
{
  "責務": { "test_reference_names": "Pure/Reference の識別名が6件あり、公式Pureを含み、重複しないことを確かめる" },
  "処理": ["識別名の件数と公式Pureの包含を確かめる", "重複が無いことを確かめる"],
  "引数": {},
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "不一致のとき" }
}
*/
void test_reference_names() {
    using kadoka::static_machine::kPureName;
    using kadoka::static_machine::kReferenceNames;
    require(kReferenceNames.size() == 6, "reference names must have six entries");
    bool has_pure = false;
    for (std::size_t i = 0; i < kReferenceNames.size(); ++i) {
        has_pure = has_pure || kReferenceNames[i] == kPureName;
        for (std::size_t j = i + 1; j < kReferenceNames.size(); ++j)
            require(kReferenceNames[i] != kReferenceNames[j], "reference names must be distinct");
    }
    require(has_pure, "reference names must include the pure name");
}

/*
{
  "責務": { "run_all": "各テストを実行し、失敗を報告する" },
  "処理": ["テストを順に実行して結果を表示する", "失敗が1件でもあれば非0を返す"],
  "引数": {},
  "戻り値": { "exit_code": "全件成功なら0" },
  "副作用": "標準出力に結果を書く",
  "エラー": {}
}
*/
int run_all() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"names", test_names},
        {"choice_is_argmin", test_choice_is_argmin},
        {"static_not_above_dynamic", test_static_not_above_dynamic},
        {"search_matches_choice", test_search_matches_choice},
        {"no_legal_moves", test_no_legal_moves},
        {"strength_guard", test_strength_guard},
        {"invalid_options_throw", test_invalid_options_throw},
        {"reference_names", test_reference_names},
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
    std::cout << (tests.size() - static_cast<std::size_t>(failures)) << "/" << tests.size() << " passed\n";
    return failures == 0 ? 0 : 1;
}

} // namespace

int main() {
    return run_all();
}
