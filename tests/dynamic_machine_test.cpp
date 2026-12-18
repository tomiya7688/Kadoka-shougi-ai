#include "kadoka/dynamic_machine/board_delta.hpp"
#include "kadoka/dynamic_machine/dynamic_machine.hpp"
#include "kadoka/movegen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::dynamic_machine::BoardDeltaEvaluator;
using kadoka::dynamic_machine::DeltaComponent;
using kadoka::dynamic_machine::DynamicChoice;
using kadoka::dynamic_machine::DynamicMachine;
using kadoka::dynamic_machine::DynamicMachineOptions;
using kadoka::dynamic_machine::DynamicSignature;
using kadoka::dynamic_machine::kDeltaComponentCount;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/* {
  "責務": "[require: Releaseでも回帰条件を評価し、失敗理由を報告する]",
  "処理": "[1: 条件が偽なら例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[期待条件が偽ならruntime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[swap_side: 盤面と持駒を変えず、手番だけを反対の色にした局面を作る]",
  "処理": "[1: SFEN の手番欄を入れ替える] [2: 入れ替えた SFEN から局面を作る]",
  "引数": "[position: 元の局面]",
  "戻り値": "[swapped: 手番だけが異なる局面]",
  "副作用": "[なし]",
  "エラー": "[SFEN の形式が想定外なら runtime_error]"
} */
Position swap_side(const Position& position) {
    std::istringstream input(position.to_sfen());
    std::vector<std::string> fields;
    std::string field;
    while (input >> field)
        fields.push_back(field);
    require(fields.size() == 4, "SFEN must have four fields");
    fields[1] = fields[1] == "b" ? "w" : "b";
    std::string sfen;
    for (std::size_t index = 0; index < fields.size(); ++index) {
        if (index != 0)
            sfen += ' ';
        sfen += fields[index];
    }
    return Position::from_sfen(sfen);
}

/* {
  "責務": "[find_move: 移動元・行先・成りで指定した合法手を探す]",
  "処理": "[1: 合法手を順に見て条件に一致する手を返す]",
  "引数": "[moves: 合法手の列] [from_file: 移動元の筋] [from_rank: 移動元の段] [to_file: 行先の筋] [to_rank: 行先の段] [promote: 成りかどうか]",
  "戻り値": "[move: 一致した手]",
  "副作用": "[なし]",
  "エラー": "[一致する手が無ければ runtime_error]"
} */
Move find_move(const std::vector<Move>& moves, std::uint8_t from_file, std::uint8_t from_rank, std::uint8_t to_file,
               std::uint8_t to_rank, bool promote) {
    for (const auto& move : moves) {
        if (move.from && move.from->file == from_file && move.from->rank == from_rank && move.to.file == to_file &&
            move.to.rank == to_rank && move.promote == promote)
            return move;
    }
    throw std::runtime_error("expected legal move was not generated");
}

/* {
  "責務": "[same_move: 2つの指し手が移動元・行先・打つ駒・成りで同じかを判定する]",
  "処理": "[1: 各フィールドを比べる]",
  "引数": "[lhs: 比較する手] [rhs: 比較する手]",
  "戻り値": "[same: 同じならtrue]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// 白の金が1枚、黒の玉と白の玉がいる局面。黒の飛車が白の歩を取れる。
const char* kCaptureSfen = "4k4/9/9/9/4p4/9/4R4/9/4K4 b - 1";
// 黒の歩が2段目で成れる局面。
const char* kPromotionSfen = "8k/9/4P4/9/9/9/9/9/4K4 b - 1";
// 黒の玉が詰まされている局面（合法手が無い）。
const char* kMateSfen = "4k4/9/9/9/9/9/9/3grg3/4K4 b - 1";

/* {
  "責務": "[test_start_position_features: 平手の初期局面の特徴量（合法手数）を検証する]",
  "処理": "[1: 両色の合法手数が30であることを確かめる] [2: 同一局面の BoardDelta が0であることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_start_position_features() {
    const Position start = Position::startpos();
    const auto features = kadoka::dynamic_machine::extract_features(start);
    require(features.legal_moves[0] == 30, "black should have 30 legal moves in the start position");
    require(features.legal_moves[1] == 30, "white should have 30 legal moves in the start position");

    const BoardDeltaEvaluator evaluator;
    const DynamicSignature same = evaluator.evaluate(start, start);
    require(same.total == 0.0, "identical positions must have zero BoardDelta");
}

/* {
  "責務": "[test_side_flip_has_no_delta: 手番だけが異なる局面の変化量が0になることを検証する]",
  "処理": "[1: 初期局面と手番を反転した局面の BoardDelta を計算する] [2: 全成分が0であることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[0でなければ runtime_error]"
} */
void test_side_flip_has_no_delta() {
    const Position start = Position::startpos();
    const Position flipped = swap_side(start);
    const BoardDeltaEvaluator evaluator;
    const DynamicSignature signature = evaluator.evaluate(start, flipped);
    require(signature.total == 0.0, "side-to-move flip alone must not create board delta");
    for (const double raw : signature.raw)
        require(raw == 0.0, "every component must be zero for a side-to-move flip");
}

/* {
  "責務": "[test_capture_components: 取る手と静かな手で成分の値が想定どおりになることを検証する]",
  "処理": "[1: 取る手は盤面の占有2升と材料差2を持つ] [2: 静かな手は占有2升で材料差0を持つ]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[想定と異なれば runtime_error]"
} */
void test_capture_components() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move capture = find_move(moves, 5, 7, 5, 5, false);
    const Move quiet = find_move(moves, 5, 7, 1, 7, false);

    const BoardDeltaEvaluator evaluator;
    const auto index = [](DeltaComponent component) { return static_cast<std::size_t>(component); };

    const DynamicSignature captured = evaluator.evaluate(position, position.after_move(capture));
    // 白の歩が盤上から消え（盤上の価値-1）、黒の持駒に入る（持駒の価値+1）ので材料差は2になる。
    require(captured.raw[index(DeltaComponent::Material)] == 2.0, "capture must change material by 2 (board and hand)");
    // 移動元と取った升の2升だけが変わる。
    require(captured.raw[index(DeltaComponent::PiecePlacement)] == 2.0, "capture must change exactly two squares");
    require(captured.total > 0.0, "capture must have positive board delta");

    const DynamicSignature moved = evaluator.evaluate(position, position.after_move(quiet));
    require(moved.raw[index(DeltaComponent::Material)] == 0.0, "quiet move must not change material");
    require(moved.raw[index(DeltaComponent::PiecePlacement)] == 2.0, "quiet rook move must change exactly two squares");
}

/* {
  "責務": "[test_promotion_component: 成りで成り駒数の差分が1になることを検証する]",
  "処理": "[1: 成る手を探す] [2: 成りの成分が1であることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[想定と異なれば runtime_error]"
} */
void test_promotion_component() {
    const Position position = Position::from_sfen(kPromotionSfen);
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move promote = find_move(moves, 5, 3, 5, 2, true);
    const BoardDeltaEvaluator evaluator;
    const DynamicSignature signature = evaluator.evaluate(position, position.after_move(promote));
    require(signature.raw[static_cast<std::size_t>(DeltaComponent::Promotion)] == 1.0,
            "promotion must add exactly one promoted piece");
}

/* {
  "責務": "[test_choice_is_argmax_and_deterministic: 公式Pureの選択が最大値の手で、繰り返しても同じ手になることを検証する]",
  "処理": "[1: 全合法手の BoardDelta を計算する] [2: 選ばれた手の値が最大であることを確かめる] [3: 2回選んで同じ手になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_choice_is_argmax_and_deterministic() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const BoardDeltaEvaluator evaluator;
    double best = -1.0;
    for (const auto& move : moves) {
        const double total = evaluator.evaluate(position, position.after_move(move)).total;
        if (total > best)
            best = total;
    }

    DynamicMachine machine;
    require(machine.name() == "pure_dynamic_position_v1", "Pure identity must be pure_dynamic_position_v1");
    const DynamicChoice first = machine.choose(position);
    const DynamicChoice second = machine.choose(position);
    require(first.signature.total == best, "selected move must have the maximum BoardDelta");
    require(same_move(first.move, second.move), "selection must be deterministic");
    require(first.candidates == moves.size(), "candidate count must match legal move count");
    require(first.guarded == moves.size(), "Pure must keep every legal move as a candidate");
}

/* {
  "責務": "[test_search_result_matches_choice: Engine の search が選択結果と同じ手と候補数を返すことを検証する]",
  "処理": "[1: search と choose の結果を比べる] [2: 探索深さが1であることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_search_result_matches_choice() {
    const Position position = Position::from_sfen(kCaptureSfen);
    DynamicMachine machine;
    const auto result = machine.search(position, kadoka::shogi::SearchLimits{});
    const DynamicChoice choice = machine.choose(position);
    require(same_move(result.best_move, choice.move), "search must return the chosen move");
    require(result.nodes == choice.candidates, "search nodes must equal the candidate count");
    require(result.depth == 1, "the official selector is a one-ply search");
}

/* {
  "責務": "[test_empty_candidates_throw: 合法手が無い局面で例外を送出することを検証する]",
  "処理": "[1: 詰みの局面に合法手が無いことを確かめる] [2: 選択が invalid_argument を送出することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[例外が出なければ runtime_error]"
} */
void test_empty_candidates_throw() {
    const Position mate = Position::from_sfen(kMateSfen);
    require(kadoka::shogi::generate_legal_moves(mate).empty(), "fixture must have no legal moves");
    DynamicMachine machine;
    bool thrown = false;
    try {
        (void)machine.choose(mate);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "choosing without legal moves must throw std::invalid_argument");
}

/* {
  "責務": "[test_strength_guard_restricts_candidates: 強さガードが最良材料差の手だけに絞ることを検証する]",
  "処理": "[1: epsilon=0 では唯一の取る手だけが残ることを確かめる] [2: 十分大きい epsilon では全手が残ることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_strength_guard_restricts_candidates() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move capture = find_move(moves, 5, 7, 5, 5, false);

    DynamicMachineOptions strict;
    strict.strength_guard_epsilon = 0.0;
    DynamicMachine guarded(strict);
    require(guarded.name() == "pure_dynamic_position_guard_v1", "guard variant must have its own identity");
    const DynamicChoice choice = guarded.choose(position);
    require(choice.guarded == 1, "epsilon 0 must keep only the move with the best material");
    require(same_move(choice.move, capture), "guarded choice must be the capture");
    // 味方の飛車10と持駒の歩1で11。取らない手は飛車10と相手の歩1の差で9になる。
    require(choice.material_after == 11, "capture must leave the mover with rook plus captured pawn");

    DynamicMachineOptions loose;
    loose.strength_guard_epsilon = 1000.0;
    DynamicMachine relaxed(loose);
    require(relaxed.choose(position).guarded == moves.size(), "large epsilon must keep every candidate");
}

/* {
  "責務": "[test_invalid_options_throw: 不正な設定を拒否することを検証する]",
  "処理": "[1: 負の epsilon を拒否する] [2: 負の重みと非有限の重みを拒否する] [3: 負の閾値を拒否する]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[拒否しなければ runtime_error]"
} */
void test_invalid_options_throw() {
    bool thrown = false;
    DynamicMachineOptions negative;
    negative.strength_guard_epsilon = -1.0;
    try {
        DynamicMachine machine(negative);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative epsilon must be rejected");

    thrown = false;
    try {
        std::array<double, kDeltaComponentCount> weights = BoardDeltaEvaluator::default_weights();
        weights[0] = -0.5;
        BoardDeltaEvaluator evaluator(weights);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative weight must be rejected");

    thrown = false;
    try {
        std::array<double, kDeltaComponentCount> weights = BoardDeltaEvaluator::default_weights();
        weights[1] = std::numeric_limits<double>::quiet_NaN();
        BoardDeltaEvaluator evaluator(weights);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-finite weight must be rejected");

    thrown = false;
    try {
        (void)kadoka::dynamic_machine::dataset_tags(DynamicSignature{}, -1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative tag threshold must be rejected");
}

/* {
  "責務": "[test_dataset_tags: 変化量からデータタグが想定どおり付くことを検証する]",
  "処理": "[1: 同一局面はタグなし] [2: 取る手は高遷移と支配的な成分（材料または占有）を持つ]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_dataset_tags() {
    const Position position = Position::from_sfen(kCaptureSfen);
    const BoardDeltaEvaluator evaluator;
    const auto same = kadoka::dynamic_machine::dataset_tags(evaluator.evaluate(position, position), 0.0);
    require(same.empty(), "identical positions must get no tags");

    const auto moves = kadoka::shogi::generate_legal_moves(position);
    const Move capture = find_move(moves, 5, 7, 5, 5, false);
    const DynamicSignature signature = evaluator.evaluate(position, position.after_move(capture));
    const auto tags = kadoka::dynamic_machine::dataset_tags(signature, 0.0);
    require(!tags.empty() && tags.front() == "high_transition", "high_transition must come first");

    // 支配的な成分は、重み付き合計の半分以上を1成分が占めたときだけ付く（合成した内訳で確かめる）。
    DynamicSignature material_only;
    material_only.weighted[static_cast<std::size_t>(DeltaComponent::Material)] = 2.0;
    material_only.total = 2.0;
    const auto dominant = kadoka::dynamic_machine::dataset_tags(material_only, 0.0);
    bool has_dominant = false;
    for (const auto& tag : dominant) {
        if (tag == "dominant:material")
            has_dominant = true;
    }
    require(has_dominant, "a component with half of the total must be tagged as dominant");

    const auto none = kadoka::dynamic_machine::dataset_tags(signature, signature.total + 1.0);
    for (const auto& tag : none)
        require(tag != "high_transition", "high_transition must depend on the threshold");
}

/* {
  "責務": "[test_component_helpers: 成分名と升の添字の対応を検証する]",
  "処理": "[1: 先頭と末尾の升の添字を確かめる] [2: 成分名が空でないことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_component_helpers() {
    using kadoka::dynamic_machine::component_name;
    using kadoka::dynamic_machine::square_index;
    require(square_index(Square{1, 1}) == 0, "square 1a must map to index 0");
    require(square_index(Square{9, 9}) == 80, "square 9i must map to index 80");
    for (std::size_t index = 0; index < kDeltaComponentCount; ++index) {
        require(!component_name(static_cast<DeltaComponent>(index)).empty(), "every component must have a name");
        require(component_name(static_cast<DeltaComponent>(index)) != "unknown", "every component must be named");
    }
}

// 各テストを実行し、失敗を報告する。
int run_all() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"start_position_features", test_start_position_features},
        {"side_flip_has_no_delta", test_side_flip_has_no_delta},
        {"capture_components", test_capture_components},
        {"promotion_component", test_promotion_component},
        {"choice_is_argmax_and_deterministic", test_choice_is_argmax_and_deterministic},
        {"search_result_matches_choice", test_search_result_matches_choice},
        {"empty_candidates_throw", test_empty_candidates_throw},
        {"strength_guard_restricts_candidates", test_strength_guard_restricts_candidates},
        {"invalid_options_throw", test_invalid_options_throw},
        {"dataset_tags", test_dataset_tags},
        {"component_helpers", test_component_helpers},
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
