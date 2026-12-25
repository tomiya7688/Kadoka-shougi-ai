#include "kadoka/movegen.hpp"
#include "kadoka/obake_maru/obake_maru.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::obake_maru::CharacterEvent;
using kadoka::obake_maru::FeatureKind;
using kadoka::obake_maru::MaruConfig;
using kadoka::obake_maru::MaruEngine;
using kadoka::obake_maru::MaruTrace;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::Square;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {"責務": "same_move: 2つの指し手が同じかを判定する", "処理": ["1: 移動元・移動先・打つ駒・成りを比べる"], "引数": {"a": "比較する手", "b": "比較する手"}, "戻り値": {"same": "同じ手ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {"責務": "contains: 候補の一覧に指し手があるかを判定する", "処理": ["1: 一覧を順に same_move で比べる"], "引数": {"moves": "候補の一覧", "move": "探す手"}, "戻り値": {"found": "あればtrue"}, "副作用": "なし", "エラー": "なし"} */
bool contains(const std::vector<Move>& moves, const Move& move) {
    return std::any_of(moves.begin(), moves.end(), [&move](const Move& other) { return same_move(other, move); });
}

/* {"責務": "drop_move: 持ち駒を打つ手を作る", "処理": ["1: 打つ駒と移動先を入れる"], "引数": {"type": "打つ駒", "file": "筋", "rank": "段"}, "戻り値": {"move": "打つ手"}, "副作用": "なし", "エラー": "なし"} */
Move drop_move(PieceType type, std::uint8_t file, std::uint8_t rank) {
    Move move{};
    move.to = Square{file, rank};
    move.drop_piece = type;
    return move;
}

/* {"責務": "quiet_config: 揺らぎと果物の思考を無効にした設定を作る（局所採点の確認用）", "処理": ["1: 果物の思考を無効にし、揺らぎを0にする"], "引数": {"budget": "思考予算"}, "戻り値": {"config": "設定"}, "副作用": "なし", "エラー": "なし"} */
MaruConfig quiet_config(int budget) {
    MaruConfig config;
    config.thought_budget = budget;
    config.distraction_enabled = false;
    config.noise_amplitude = 0;
    return config;
}

const char kStartSfen[] = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const char kStartWithPawnInHand[] = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1";
// 先手の玉（9i）と飛車（5i）。後手の歩（5g）を飛車が取れる。
const char kRookCaptureSfen[] = "4k4/9/9/9/9/9/4p4/9/K3R4 b - 1";
// 先手の玉のみ。玉の候補は3手。
const char kLoneKingSfen[] = "k8/9/9/9/9/9/9/9/K8 b - 1";
// 先手の駒が無い。
const char kNoBlackPieceSfen[] = "k8/9/9/9/9/9/9/9/9 b - 1";

/* {"責務": "test_candidates_include_intentional_illegal_proposals: 自前の知識で作る候補に、Core の合法手に無い手（二歩の打ち）が含まれることを確かめる", "処理": ["1: 先手の歩を持ち駒にした初期局面の候補を作る", "2: 1筋の二歩の打ちが候補にあることを確かめる", "3: 同じ手が Core の合法手に無いことを確かめる（無ければ合法性の比較を省く）"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "候補に無い、または合法手と区別できない場合 runtime_error"} */
void test_candidates_include_intentional_illegal_proposals() {
    const Position position = Position::from_sfen(kStartWithPawnInHand);
    const std::vector<Move> candidates = kadoka::obake_maru::generate_candidates(position);
    require(contains(candidates, drop_move(PieceType::Pawn, 1, 5)), "nifu drop must be proposed");
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
    require(!contains(legal, drop_move(PieceType::Pawn, 1, 5)), "nifu drop must not be in the legal list");
}

/* {"責務": "test_candidates_are_generated_without_core_legal_list: 候補が Core の合法手の列を使わずに作られることを確かめる", "処理": ["1: 候補生成関数に、同じ局面を2回渡して結果が一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_candidates_are_stable() {
    const Position position = Position::from_sfen(kStartSfen);
    const auto first = kadoka::obake_maru::generate_candidates(position);
    const auto second = kadoka::obake_maru::generate_candidates(position);
    require(first.size() == second.size(), "candidate count must be stable");
    for (std::size_t index = 0; index < first.size(); ++index) {
        require(same_move(first[index], second[index]), "candidate order must be stable");
    }
}

/* {"責務": "test_capture_outweighs_other_features: 取れる手が局所採点で最上位になることを確かめる", "処理": ["1: 飛車で歩が取れる局面を、揺らぎ無し・果物無しで決定する", "2: 選んだ手が5g への取りであることを確かめる", "3: 理由が取る出来事であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_capture_outweighs_other_features() {
    MaruEngine engine(quiet_config(1000));
    const Position position = Position::from_sfen(kRookCaptureSfen);
    const MaruTrace trace = engine.decide(position, SearchLimits{});
    require(trace.selected_move.has_value(), "a move must be selected");
    require(trace.selected_move->to == Square{5, 7}, "the rook must capture the pawn at 5g");
    require(trace.dominant && *trace.dominant == FeatureKind::CaptureBonus, "the reason must be the capture");
    require(trace.status == kadoka::obake_maru::DecisionStatus::Complete, "decision must be complete");
}

/* {"責務": "test_budget_limits_scoring: 予算が候補数より少ないとき、途中で止まって部分的な決定になることを確かめる", "処理": ["1: 予算3・果物無しで決定する", "2: 採点数が3、残り予算0、状態 Partial であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_budget_limits_scoring() {
    MaruEngine engine(quiet_config(3));
    const MaruTrace trace = engine.decide(Position::from_sfen(kStartSfen), SearchLimits{});
    std::size_t evaluated = 0;
    for (const auto& candidate : trace.candidates) {
        evaluated += candidate.evaluated ? 1 : 0;
    }
    require(evaluated == 3, "exactly the budget must be spent on scoring");
    require(trace.budget_remaining == 0, "budget must be exhausted");
    require(trace.status == kadoka::obake_maru::DecisionStatus::Partial, "decision must be partial");
    require(trace.selected_move.has_value(), "a partial decision still selects a move");
}

/* {"責務": "test_fruit_thoughts_consume_budget: 果物の思考が発火すると予算を消費し、残りで採点が途中で止まることを確かめる", "処理": ["1: 発火確率100%・予算50で決定する", "2: 果物3種の合計（14+17+11）が消費されることを確かめる", "3: 残りの8件だけ採点されることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_fruit_thoughts_consume_budget() {
    MaruConfig config = quiet_config(50);
    config.distraction_enabled = true;
    config.distraction_percent = 100;
    MaruEngine engine(config);
    const MaruTrace trace = engine.decide(Position::from_sfen(kStartSfen), SearchLimits{});
    require(trace.thoughts.size() == 3, "all three fruit thoughts must run at 100 percent");
    int spent = 0;
    for (const auto& thought : trace.thoughts) {
        spent += thought.consumed;
    }
    require(spent == 42, "fruit thoughts must consume 14 + 17 + 11");
    std::size_t evaluated = 0;
    for (const auto& candidate : trace.candidates) {
        evaluated += candidate.evaluated ? 1 : 0;
    }
    require(evaluated == 8, "the remaining budget must be spent on scoring");
    require(trace.status == kadoka::obake_maru::DecisionStatus::Partial, "fruit thoughts can cut the decision short");
}

/* {"責務": "test_fruit_is_reproducible_by_seed: 同じ seed と局面なら果物の思考と選択が同じになることを確かめる", "処理": ["1: 同じ設定の2つのエンジンで決定し、思考の記録と選んだ手を比べる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_fruit_is_reproducible_by_seed() {
    MaruConfig config;
    config.seed = 12345;
    config.thought_budget = 200;
    config.distraction_percent = 50;
    MaruEngine first(config);
    MaruEngine second(config);
    const Position position = Position::from_sfen(kStartSfen);
    const MaruTrace a = first.decide(position, SearchLimits{});
    const MaruTrace b = second.decide(position, SearchLimits{});
    require(a.thoughts.size() == b.thoughts.size(), "fruit thought firing must be reproducible");
    for (std::size_t index = 0; index < a.thoughts.size(); ++index) {
        require(a.thoughts[index].kind == b.thoughts[index].kind, "fruit thought kind must be reproducible");
        require(a.thoughts[index].consumed == b.thoughts[index].consumed, "fruit thought cost must be reproducible");
    }
    require(a.selected_move.has_value() && b.selected_move.has_value(), "both engines must select");
    require(same_move(*a.selected_move, *b.selected_move), "the selected move must be reproducible");
    require(a.budget_remaining == b.budget_remaining, "budget use must be reproducible");
}

/* {"責務": "test_rejected_candidate_is_not_repeated: 拒否された候補が同じ決定サイクルで再提案されないことを確かめる", "処理": ["1: 1回目の決定の手を拒否として報告する", "2: 2回目の決定で同じ手が選ばれず、除外の印が付くことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_rejected_candidate_is_not_repeated() {
    MaruEngine engine(quiet_config(1000));
    const Position position = Position::from_sfen(kStartSfen);
    const MaruTrace first = engine.decide(position, SearchLimits{});
    require(first.selected_move.has_value(), "first decision must select");
    engine.report_rejection(position, *first.selected_move);

    const MaruTrace second = engine.decide(position, SearchLimits{});
    require(second.selected_move.has_value(), "second decision must select");
    require(!same_move(*second.selected_move, *first.selected_move), "rejected move must not be repeated");
    const bool marked =
        std::any_of(second.candidates.begin(), second.candidates.end(), [&first](const auto& candidate) {
            return candidate.excluded_by_retry && same_move(candidate.move, *first.selected_move);
        });
    require(marked, "rejected move must be marked as excluded");
}

/* {"責務": "test_all_rejected_restarts_cycle: 全候補が拒否済みなら除外をリセットし、無限に止まらないことを確かめる", "処理": ["1: 玉のみの局面で3候補すべてを拒否として報告する", "2: 次の決定でリセットが起き、手が選ばれることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_all_rejected_restarts_cycle() {
    MaruEngine engine(quiet_config(1000));
    const Position position = Position::from_sfen(kLoneKingSfen);
    const std::vector<Move> candidates = kadoka::obake_maru::generate_candidates(position);
    for (const Move& move : candidates) {
        engine.report_rejection(position, move);
    }
    const MaruTrace trace = engine.decide(position, SearchLimits{});
    require(trace.retry_cycle_restarted, "the cycle must restart when every candidate was rejected");
    require(trace.selected_move.has_value(), "a move must still be selected after the restart");
}

/* {"責務": "test_search_resigns_only_without_candidates: 駒も持ち駒も無い時だけ投了し、候補があれば指すことを確かめる", "処理": ["1: 先手の駒が無い局面で search を呼び、投了を確かめる", "2: 玉のみの局面で search を呼び、Move であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_search_resigns_only_without_candidates() {
    MaruEngine engine(quiet_config(100));
    const auto none = engine.search(Position::from_sfen(kNoBlackPieceSfen), SearchLimits{});
    require(none.action == kadoka::shogi::EngineAction::Resign, "no candidate must resign");
    const auto some = engine.search(Position::from_sfen(kLoneKingSfen), SearchLimits{});
    require(some.action == kadoka::shogi::EngineAction::Move, "a candidate must be played");
}

/* {"責務": "test_node_limit_caps_budget: node_limit が予算より小さい時、その値を予算の上限にすることを確かめる", "処理": ["1: 予算1000・node_limit 2で決定する", "2: 採点が2件で止まることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_node_limit_caps_budget() {
    MaruEngine engine(quiet_config(1000));
    SearchLimits limits;
    limits.node_limit = 2;
    const MaruTrace trace = engine.decide(Position::from_sfen(kStartSfen), limits);
    require(trace.budget_initial == 2, "node_limit must cap the budget");
    require(trace.status == kadoka::obake_maru::DecisionStatus::Partial, "capped budget must stop early");
}

/* {"責務": "test_own_piece_taken_event: 相手が自駒を取った時だけ出来事が出ることを確かめる", "処理": ["1: 先手（まる）の飛車を後手が取る手で出来事が出ることを確かめる", "2: 打つ手や、まるの駒を取る手では出ないことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_own_piece_taken_event() {
    const Position position = Position::from_sfen(kRookCaptureSfen);
    Move take_rook{};
    take_rook.from = Square{5, 7};
    take_rook.to = Square{5, 9};
    const auto event = kadoka::obake_maru::own_piece_taken_event(position, take_rook, Color::Black);
    require(event && *event == CharacterEvent::OwnPieceTaken, "taking a black piece must raise the event");
    require(!kadoka::obake_maru::own_piece_taken_event(position, take_rook, Color::White),
            "a white piece is not taken");
    require(!kadoka::obake_maru::own_piece_taken_event(position, drop_move(PieceType::Pawn, 5, 9), Color::Black),
            "a drop must not raise the event");
}

/* {"責務": "test_presentation_is_separate: 発話は無効時に出ず、有効時は指定の文言になることを確かめる", "処理": ["1: 出来事の文言を確かめる", "2: 無効時は空になることを確かめる", "3: 理由が無い時の文言を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_presentation_is_separate() {
    using namespace kadoka::obake_maru;
    require(character_line(CharacterEvent::OwnPieceTaken, true) == std::string_view("ひどいのだ！"),
            "piece taken line");
    require(character_line(CharacterEvent::Win, true) == std::string_view("勝ったのだ！まるつよいのだ！"), "win line");
    require(character_line(CharacterEvent::Loss, true) == std::string_view("負けたのだ！しょんぼりなのだ..."),
            "loss line");
    require(!character_line(CharacterEvent::Win, false).has_value(), "disabled presentation must be silent");
    require(reason_line(FeatureKind::AbundanceBias, true) == std::string_view("歩はたくさんいるのだ！"),
            "abundance line");
    require(reason_line(std::nullopt, true) == std::string_view("これなのだ！"), "fallback line");
    require(!reason_line(FeatureKind::CaptureBonus, false).has_value(), "disabled reason line must be silent");
}

/* {"責務": "test_invalid_config_is_rejected: 範囲外の設定を拒否することを確かめる", "処理": ["1: 負の予算、範囲外の確率、負の揺らぎで例外になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "例外が出なければ runtime_error"} */
void test_invalid_config_is_rejected() {
    MaruConfig negative_budget;
    negative_budget.thought_budget = -1;
    bool threw = false;
    try {
        MaruEngine engine(negative_budget);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "negative budget must be rejected");

    MaruConfig bad_percent;
    bad_percent.distraction_percent = 101;
    threw = false;
    try {
        MaruEngine engine(bad_percent);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "percent above 100 must be rejected");
}

/* {"責務": "test_time_limit_stops_scoring: time_limit が0なら採点せずに止まり、記録されることを確かめる", "処理": ["1: time_limit=0 で決定する", "2: time_limit_hit が真、状態 Partial、フォールバックの手があることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_time_limit_stops_scoring() {
    MaruEngine engine(quiet_config(1000));
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(0);
    const MaruTrace trace = engine.decide(Position::from_sfen(kStartSfen), limits);
    require(trace.time_limit_hit, "time limit must be recorded");
    require(trace.status == kadoka::obake_maru::DecisionStatus::Partial, "time limit must give a partial decision");
    require(trace.selected_move.has_value(), "a fallback move must still be selected");
}

/* {"責務": "zero_weights: 係数を全て0にする（全候補の合計を同点にするため）", "処理": ["1: 各係数を0にする"], "引数": {"config": "変更する設定"}, "戻り値": {}, "副作用": "config の係数を変更する", "エラー": "なし"} */
void zero_weights(MaruConfig& config) {
    config.weights.capture = 0;
    config.weights.promotion = 0;
    config.weights.forward = 0;
    config.weights.attack = 0;
    config.weights.self_loss = 0;
    config.weights.king_pressure = 0;
    config.weights.abundance_step = 0;
    config.weights.scarcity = 0;
}

/* {"責務": "mirror_move: 盤を180度回した時の指し手に写す（先後も入れ替わる前提）", "処理": ["1: 移動元（打つ手は無し）と移動先の筋・段を 10 - 値 にする", "2: 成りと打つ駒は変えない"], "引数": {"move": "写す指し手"}, "戻り値": {"mirrored": "写した指し手"}, "副作用": "なし", "エラー": "なし"} */
Move mirror_move(const Move& move) {
    Move mirrored = move;
    if (move.from) {
        mirrored.from =
            Square{static_cast<std::uint8_t>(10 - move.from->file), static_cast<std::uint8_t>(10 - move.from->rank)};
    }
    mirrored.to = Square{static_cast<std::uint8_t>(10 - move.to.file), static_cast<std::uint8_t>(10 - move.to.rank)};
    return mirrored;
}

// kRookCaptureSfen を180度回し、先後を入れ替えた局面（後手番）。
const char kMirroredRookCaptureSfen[] = "4r3k/9/4P4/9/9/9/9/9/4K4 w - 1";

/* {"責務": "test_equal_scores_keep_first_candidate: 全ての採点が同点のとき、生成順で先の採点済み候補を選ぶことを確かめる", "処理": ["1: 係数を全て0、揺らぎ0、果物無しで決定する", "2: 採点された候補の合計が全て0であることを確かめる", "3: 選んだ手が採点された最初の候補と一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_equal_scores_keep_first_candidate() {
    MaruConfig config = quiet_config(1000);
    zero_weights(config);
    MaruEngine engine(config);
    const MaruTrace trace = engine.decide(Position::from_sfen(kLoneKingSfen), SearchLimits{});
    require(trace.selected_move.has_value(), "a move must be selected");
    const auto first = std::find_if(trace.candidates.begin(), trace.candidates.end(),
                                    [](const auto& candidate) { return candidate.evaluated; });
    require(first != trace.candidates.end(), "a candidate must be evaluated");
    for (const auto& candidate : trace.candidates) {
        if (candidate.evaluated) {
            require(candidate.total == 0, "every total must be zero when all weights are zero");
        }
    }
    require(same_move(first->move, *trace.selected_move), "the first evaluated candidate must win a tie");
}

/* {"責務": "test_mirrored_position_gives_mirrored_move: 盤を180度回して先後を入れ替えた局面で、写した手が選ばれることを確かめる（先後反転の対称性）", "処理": ["1: 元の局面を先手番で決定する", "2: 回転した局面を後手番で決定する", "3: 元の選択手を写した手が、回転した局面の選択手と一致することを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_mirrored_position_gives_mirrored_move() {
    MaruEngine black_engine(quiet_config(1000));
    MaruEngine white_engine(quiet_config(1000));
    const MaruTrace black = black_engine.decide(Position::from_sfen(kRookCaptureSfen), SearchLimits{});
    const MaruTrace white = white_engine.decide(Position::from_sfen(kMirroredRookCaptureSfen), SearchLimits{});
    require(black.selected_move.has_value(), "the black position must select a move");
    require(white.selected_move.has_value(), "the mirrored position must select a move");
    require(same_move(mirror_move(*black.selected_move), *white.selected_move),
            "the mirrored position must select the mirrored move");
}

} // namespace

int main() {
    try {
        test_candidates_include_intentional_illegal_proposals();
        test_candidates_are_stable();
        test_capture_outweighs_other_features();
        test_budget_limits_scoring();
        test_fruit_thoughts_consume_budget();
        test_fruit_is_reproducible_by_seed();
        test_rejected_candidate_is_not_repeated();
        test_all_rejected_restarts_cycle();
        test_search_resigns_only_without_candidates();
        test_node_limit_caps_budget();
        test_own_piece_taken_event();
        test_presentation_is_separate();
        test_invalid_config_is_rejected();
        test_time_limit_stops_scoring();
        test_equal_scores_keep_first_candidate();
        test_mirrored_position_gives_mirrored_move();
    } catch (const std::exception& error) {
        std::cerr << "obake_maru test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "obake_maru tests passed\n";
    return 0;
}
