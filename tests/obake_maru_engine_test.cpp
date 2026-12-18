#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/obake_maru/maru_candidate_generator.hpp"
#include "kadoka/obake_maru/maru_engine.hpp"
#include "kadoka/obake_maru/maru_fruit_thought.hpp"
#include "kadoka/obake_maru/maru_local_scorer.hpp"
#include "kadoka/obake_maru/maru_presentation.hpp"
#include "kadoka/obake_maru/maru_records.hpp"
#include "kadoka/obake_maru/maru_retry_state.hpp"
#include "kadoka/obake_maru/maru_thought_trace.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_maru;

// {
//   責務: [check: 条件がfalseならテストを失敗させる],
//   処理: [1: 条件を確認する 2: falseなら失敗理由を例外で通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [contains: 文字列に部分文字列が含まれるかを確かめる],
//   処理: [1: 部分文字列を探す 2: 見つかれば真を返す],
//   引数: [text: 検索対象] [part: 探す文字列],
//   戻り値: [found: 含まれるか]
// }
bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

// {
//   責務: [same_move: 2つの指し手が全項目で一致するかを判定する],
//   処理: [1: 移動元・移動先・打つ駒・成りを比べる],
//   引数: [lhs: 一方の指し手] [rhs: もう一方の指し手],
//   戻り値: [same: 一致するか]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [count_candidates_illegal: 候補のうち Core の合法手でないものの数を数える],
//   処理: [1: 合法手一覧を作る 2: 候補ごとに一覧にあるかを調べる],
//   引数: [position: 局面] [candidates: 候補列],
//   戻り値: [count: 違法な候補の数]
// }
std::size_t count_illegal_candidates(const Position& position, const std::vector<MaruCandidate>& candidates) {
    const std::vector<Move> legal = generate_legal_moves(position);
    std::size_t count = 0;
    for (const MaruCandidate& candidate : candidates) {
        const bool found =
            std::any_of(legal.begin(), legal.end(), [&](const Move& move) { return same_move(move, candidate.move); });
        if (!found) {
            ++count;
        }
    }
    return count;
}

// {
//   責務: [test_config_validation: 設定の検査が範囲外の値を拒否する],
//   処理: [1: 既定値は通る 2: 千分率と再試行上限の違反は例外になる],
//   引数: [],
//   戻り値: []
// }
void test_config_validation() {
    validate_maru_config(MaruConfig{});
    MaruConfig bad_permille;
    bad_permille.fruit_fire_permille = 1001;
    bool threw = false;
    try {
        validate_maru_config(bad_permille);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "permille above 1000 must be rejected");
    MaruConfig bad_attempts;
    bad_attempts.max_attempts_per_turn = 0;
    threw = false;
    try {
        validate_maru_config(bad_attempts);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "zero attempts must be rejected");
}

// {
//   責務: [test_candidates_are_own_knowledge: 候補は Core の合法手に頼らず作られ、違法手は設定どおりの場所にだけ出る],
//   処理: [
//     1: 平手の候補は同じ seed で同じ順になる
//     2: 平手の初手には違法候補が無い（自駒で止まる知識と、二歩の見落としは平手では起きない）
//     3: 敵駒で止まる利きを見落とす設定では、滑りの違法候補が出る。見落とさない設定では出ない
//     4: 自駒で止まる利きは、見落とす設定でも越えない
//   ],
//   引数: [],
//   戻り値: []
// }
void test_candidates_are_own_knowledge() {
    const Position start = Position::startpos();
    const MaruCandidateGenerator generator;
    MaruRandom rng_a(7);
    MaruRandom rng_b(7);
    const auto first = generator.generate(start, MaruConfig{}, rng_a);
    const auto second = generator.generate(start, MaruConfig{}, rng_b);
    check(!first.empty(), "startpos must produce candidates");
    check(first.size() == second.size(), "same seed must produce the same candidate count");
    for (std::size_t i = 0; i < first.size(); ++i) {
        check(same_move(first[i].move, second[i].move), "same seed must produce the same candidate order");
    }
    check(count_illegal_candidates(start, first) == 0, "the opening must have no illegal candidates");

    // 黒の飛（5h）が、白の歩（5f）の向こうへ滑る局面
    const Position blocked = Position::from_sfen("4k4/9/9/9/9/4p4/9/4R4/4K4 b - 1");
    MaruConfig miss_always;
    miss_always.enemy_blocker_miss_permille = 1000;
    MaruRandom rng_miss(3);
    const auto missed = generator.generate(blocked, miss_always, rng_miss);
    check(count_illegal_candidates(blocked, missed) > 0, "a missed enemy blocker must give illegal slides");
    MaruConfig never_miss;
    never_miss.enemy_blocker_miss_permille = 0;
    MaruRandom rng_never(3);
    const auto seen = generator.generate(blocked, never_miss, rng_never);
    check(count_illegal_candidates(blocked, seen) == 0, "a seen enemy blocker must not give illegal slides");

    // 自駒で止まる利きは、見落とす設定でも越えない（5g の自歩の向こうには行かない）
    const Position own_blocked = Position::from_sfen("4k4/9/9/9/9/9/4P4/4R4/4K4 b - 1");
    MaruRandom rng_own(3);
    const auto own = generator.generate(own_blocked, miss_always, rng_own);
    check(count_illegal_candidates(own_blocked, own) == 0, "an own blocker must never be passed");
}

// {
//   責務: [test_nifu_knowledge: 二歩は、知っている筋では避け、見落とす設定では打ちの候補になる],
//   処理: [1: 自分の歩がある筋の歩の打ちを、知っている設定で数える 2: 見落とす設定で同じ数を数える 3: 見落とす設定でだけ候補が増える],
//   引数: [],
//   戻り値: []
// }
void test_nifu_knowledge() {
    // 先手の歩 1 枚を持ち、盤上の 5g に自分の歩がある局面
    const Position nifu = Position::from_sfen("4k4/9/9/9/9/9/4P4/9/4K4 b P 1");
    const auto pawn_drops_on_file5 = [&](std::uint32_t miss) {
        MaruConfig config;
        config.nifu_miss_permille = miss;
        MaruRandom rng(5);
        const auto candidates = MaruCandidateGenerator{}.generate(nifu, config, rng);
        std::size_t count = 0;
        for (const MaruCandidate& candidate : candidates) {
            if (candidate.is_drop && candidate.move.drop_piece == PieceType::Pawn && candidate.move.to.file == 5) {
                ++count;
            }
        }
        return count;
    };
    check(pawn_drops_on_file5(0) == 0, "a known nifu must not give pawn drops on the file");
    check(pawn_drops_on_file5(1000) > 0, "a missed nifu must give pawn drops on the file");
}

// {
//   責務: [test_capture_bonus_ignores_piece_value: 取った駒の種類で取りの加点が変わらない],
//   処理: [1: 歩を取る局面と飛を取る局面で同じ手を採点する 2: capture_bonus が同じ値で、取り以外の特徴も同じ],
//   引数: [],
//   戻り値: []
// }
void test_capture_bonus_ignores_piece_value() {
    // 金（先手）が 5d から 5c へ動く。5c の相手駒が歩の局面と飛の局面
    const Position pawn_target = Position::from_sfen("4k4/9/4p4/4G4/9/9/9/9/4K4 b - 1");
    const Position rook_target = Position::from_sfen("4k4/9/4r4/4G4/9/9/9/9/4K4 b - 1");
    const MaruCandidate candidate{Move{Square{5, 4}, Square{5, 3}, PieceType::None, false}, PieceType::Gold, false};
    const MaruLocalScorer scorer(MaruConfig{});
    MaruRandom rng_a(1);
    MaruRandom rng_b(1);
    const MaruScore pawn_score = scorer.score(pawn_target, candidate, rng_a);
    const MaruScore rook_score = scorer.score(rook_target, candidate, rng_b);
    double pawn_capture = -1.0;
    double rook_capture = -1.0;
    for (const auto& c : pawn_score.contributions) {
        if (c.feature == MaruFeature::CaptureBonus)
            pawn_capture = c.value;
    }
    for (const auto& c : rook_score.contributions) {
        if (c.feature == MaruFeature::CaptureBonus)
            rook_capture = c.value;
    }
    check(pawn_capture > 0.0, "a capture must give a positive capture_bonus");
    check(pawn_capture == rook_capture, "capture_bonus must not depend on the captured piece kind");
    check(pawn_score.total == rook_score.total, "the total must not depend on the captured piece kind");
    check(pawn_score.reason == MaruReasonCode::Capture, "the capture must be the reason");
}

// {
//   責務: [test_check_response_bonus: 王手を解く手だけに check_response_bonus が入る],
//   処理: [1: 飛の利きが玉に届く局面で、玉が利きの外へ逃げる手と利きの上に留まる手を採点する 2: 王手でない局面では加点されない],
//   引数: [],
//   戻り値: []
// }
void test_check_response_bonus() {
    // 先手玉 5i を、5a の後手飛が王手している
    const Position checked = Position::from_sfen("4r4/9/9/9/9/9/9/9/4K4 b - 1");
    const Position quiet = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const MaruCandidate escape{Move{Square{5, 9}, Square{4, 9}, PieceType::None, false}, PieceType::King, false};
    const MaruCandidate stay{Move{Square{5, 9}, Square{5, 8}, PieceType::None, false}, PieceType::King, false};
    const MaruLocalScorer scorer(MaruConfig{});
    const auto response_value = [&scorer](const Position& position, const MaruCandidate& candidate) {
        MaruRandom rng(1);
        const MaruScore score = scorer.score(position, candidate, rng);
        for (const auto& c : score.contributions) {
            if (c.feature == MaruFeature::CheckResponseBonus) {
                return c.value;
            }
        }
        return -1.0;
    };
    check(response_value(checked, escape) > 0.0, "a king move that leaves the check must get check_response_bonus");
    check(response_value(checked, stay) == 0.0, "a king move that stays in check must not get check_response_bonus");
    check(response_value(quiet, escape) == 0.0, "without check the bonus must stay at zero");
}

// {
//   責務: [test_check_candidates_resolve: 王手を受けた時の候補は、全て王手を解く手だけになる],
//   処理: [1: 飛の王手を受ける局面で候補を生成する 2: 全候補の後に玉が取られないことを確かめる 3: 玉が利きの上に留まる手が無いことを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_check_candidates_resolve() {
    // 先手玉 5i を、5a の後手飛が王手している。合駒は無いので、玉の逃げだけが解く手
    const Position checked = Position::from_sfen("4r4/9/9/9/9/9/9/9/4K4 b - 1");
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        MaruRandom rng(seed);
        const std::vector<MaruCandidate> candidates = MaruCandidateGenerator{}.generate(checked, MaruConfig{}, rng);
        check(!candidates.empty(), "a checked king must still have a resolving candidate");
        for (const MaruCandidate& candidate : candidates) {
            check(!is_in_check(checked.after_move(candidate.move), Color::Black),
                  "every candidate under check must resolve the check");
        }
    }
}

// {
//   責務: [test_retry_learns_from_rejection: 拒否された二歩と止まりマスは、同じ局面の残りの候補から同じ原因の候補を除く],
//   処理: [1: 5 筋に歩がある局面で、5 筋の歩打ちが拒否されたと記録する 2: 同じ筋の歩打ちは除かれ、別の筋は除かれない 3: 敵駒の手前で止まる滑りが拒否されると、その止まりマスを越える候補が除かれる],
//   引数: [],
//   戻り値: []
// }
void test_retry_learns_from_rejection() {
    MaruRetryState retry;
    const Position pawn_file = Position::from_sfen("4k4/9/9/9/9/9/4P4/9/4K4 b P 1");
    retry.record_rejection(pawn_file, Move{std::nullopt, Square{5, 5}, PieceType::Pawn, false});
    check(retry.is_excluded_by_learning(pawn_file, Move{std::nullopt, Square{5, 4}, PieceType::Pawn, false}),
          "a rejected nifu must exclude other pawn drops on the same file");
    check(!retry.is_excluded_by_learning(pawn_file, Move{std::nullopt, Square{4, 4}, PieceType::Pawn, false}),
          "a rejected nifu must not exclude pawn drops on other files");

    // 5i の飛が 5g の敵歩を越えて 5c へ進む手が拒否されると、5g を止まりマスとして覚える
    MaruRetryState blockers;
    const Position rook_line = Position::from_sfen("4k4/9/9/9/9/9/4p4/9/4R4 b - 1");
    blockers.record_rejection(rook_line, Move{Square{5, 9}, Square{5, 3}, PieceType::None, false});
    check(blockers.is_excluded_by_learning(rook_line, Move{Square{5, 9}, Square{5, 5}, PieceType::None, false}),
          "a move passing the learned blocker must be excluded");
    check(!blockers.is_excluded_by_learning(rook_line, Move{Square{5, 9}, Square{5, 8}, PieceType::None, false}),
          "a move that does not pass the learned blocker must not be excluded");
}

// {
//   責務: [test_abundance_and_scarcity: 多く見える駒は「たくさん」、1枚だけの駒は「希少」として扱う],
//   処理: [1: 歩 4 枚の局面で歩を動かす 2: abundance が入り歩専用の文言になる 3: 金 1 枚は scarcity になる],
//   引数: [],
//   戻り値: []
// }
void test_abundance_and_scarcity() {
    const Position pawns = Position::from_sfen("4k4/9/9/9/9/9/PPPP5/9/4K4 b - 1");
    const MaruCandidate pawn_move{Move{Square{9, 7}, Square{9, 6}, PieceType::None, false}, PieceType::Pawn, false};
    // 判定を見るため、ノイズを 0 にして寄与を固定する
    MaruConfig quiet;
    quiet.weights.intuition_amplitude = 0.0;
    const MaruLocalScorer scorer(quiet);
    MaruRandom rng(3);
    const MaruScore score = scorer.score(pawns, pawn_move, rng);
    double abundance = 0.0;
    for (const auto& c : score.contributions) {
        if (c.feature == MaruFeature::AbundanceBias)
            abundance = c.value;
    }
    check(abundance > 0.0, "four visible pawns must give abundance_bias");
    check(score.reason == MaruReasonCode::Abundance, "abundance must be the reason");
    check(score.reason_piece == PieceType::Pawn, "the reason piece must be the pawn");
    const MaruPresenter presenter(true, MaruSpeechCatalog{});
    const auto speech = presenter.speech_for_reason(score.reason, score.reason_piece);
    check(speech.has_value() && *speech == "歩はたくさんいるのだ！", "pawn abundance must use the pawn speech");

    // 金が 1 枚だけの局面では希少として扱う
    const Position one_gold = Position::from_sfen("4k4/9/9/9/9/9/9/4G4/4K4 b - 1");
    const MaruCandidate gold_move{Move{Square{5, 2}, Square{5, 1}, PieceType::None, false}, PieceType::Gold, false};
    MaruRandom rng_gold(3);
    const MaruScore gold_score = scorer.score(one_gold, gold_move, rng_gold);
    double scarcity = 0.0;
    for (const auto& c : gold_score.contributions) {
        if (c.feature == MaruFeature::ScarcityBias)
            scarcity = c.value;
    }
    check(scarcity > 0.0, "a single visible gold must give scarcity_bias");
}

// {
//   責務: [test_feature_contributions_and_trace: 寄与と理由が Thought Trace に残り、選択結果が一つだけ記録される],
//   処理: [1: 平手で探索する 2: 全候補の寄与が 10 項目 3: 選ばれた候補が 1 件 4: JSON に主要な語が含まれる],
//   引数: [],
//   戻り値: []
// }
void test_feature_contributions_and_trace() {
    MaruEngine engine;
    const Position start = Position::startpos();
    const SearchResult result = engine.search(start, SearchLimits{});
    const MaruThoughtTrace& trace = engine.last_trace();
    check(trace.decision_status == "complete" || trace.decision_status == "partial", "a move must be decided");
    check(!trace.candidates.empty(), "the trace must hold candidates");
    std::size_t selected = 0;
    for (const MaruCandidateTrace& candidate : trace.candidates) {
        if (candidate.selected) {
            ++selected;
        }
        if (candidate.scored) {
            check(candidate.contributions.size() == 11, "every scored candidate must have 11 feature values");
        }
    }
    check(selected == 1, "exactly one candidate must be selected");
    const std::string json = trace.to_json();
    check(contains(json, "\"capture_bonus\""), "trace json must contain the capture feature");
    check(contains(json, "\"decision_status\""), "trace json must contain the decision status");
    check(contains(json, "\"selected_move\":\"" + move_to_usi(result.best_move) + "\""),
          "trace json must name the selected move");
}

// {
//   責務: [test_same_seed_same_decision: 同じ版・設定・局面・seed なら同じ提案と同じ記録になる],
//   処理: [1: 2 つのエンジンで同じ局面を探索する 2: 提案と Thought Trace の JSON が一致する],
//   引数: [],
//   戻り値: []
// }
void test_same_seed_same_decision() {
    MaruConfig config;
    config.fruit_fire_permille = 800;
    MaruEngine first(config);
    MaruEngine second(config);
    const Position start = Position::startpos();
    const SearchResult a = first.search(start, SearchLimits{});
    const SearchResult b = second.search(start, SearchLimits{});
    check(same_move(a.best_move, b.best_move), "same seed must give the same proposal");
    check(a.info == b.info, "same seed must give the same thought trace");
    check(a.nodes == b.nodes, "same seed must spend the same budget");
}

// {
//   責務: [test_budget_and_fruit_thought: 予算が尽きると途中終了し、Fruit Thought は予算を消費する],
//   処理: [1: 予算 0 で候補なし 2: 少ない予算で partial 3: 果物を必ず考える設定で予算が果物に使われる],
//   引数: [],
//   戻り値: []
// }
void test_budget_and_fruit_thought() {
    MaruConfig none;
    none.budget_steps = 0;
    MaruEngine empty_budget(none);
    const SearchResult nothing = empty_budget.search(Position::startpos(), SearchLimits{});
    check(empty_budget.last_trace().decision_status == "no_candidate", "zero budget must give no candidate");
    check(nothing.best_move.to.valid() == false, "no candidate must return an empty move");

    MaruConfig tight;
    tight.budget_steps = 6;
    tight.fruit_thought_enabled = false;
    MaruEngine small(tight);
    static_cast<void>(small.search(Position::startpos(), SearchLimits{}));
    check(small.last_trace().decision_status == "partial", "a small budget must end partially");
    check(small.last_trace().scored_count < small.last_trace().generated_count,
          "a small budget must leave candidates unscored");

    MaruConfig fruit;
    fruit.budget_steps = 500;
    fruit.fruit_fire_permille = 1000;
    fruit.compare_permille = 0;
    MaruEngine fruit_engine(fruit);
    static_cast<void>(fruit_engine.search(Position::startpos(), SearchLimits{}));
    const MaruThoughtTrace& trace = fruit_engine.last_trace();
    check(!trace.fruit_thoughts.empty(), "a certain fire must record fruit thoughts");
    std::uint32_t fruit_cost = 0;
    for (const MaruFruitEvent& event : trace.fruit_thoughts) {
        fruit_cost += event.paid;
    }
    check(trace.budget_total - trace.budget_remaining >= fruit_cost, "fruit thoughts must consume the budget");
}

// {
//   責務: [test_fruit_thought_is_reproducible: 果物の発火と消費量は seed と予算で再現する],
//   処理: [1: 同じ条件で 2 回実行する 2: 果物の記録と残り予算が一致する],
//   引数: [],
//   戻り値: []
// }
void test_fruit_thought_is_reproducible() {
    MaruConfig config;
    config.budget_steps = 80;
    config.fruit_fire_permille = 600;
    MaruEngine a(config);
    MaruEngine b(config);
    static_cast<void>(a.search(Position::startpos(), SearchLimits{}));
    static_cast<void>(b.search(Position::startpos(), SearchLimits{}));
    check(a.last_trace().fruit_thoughts.size() == b.last_trace().fruit_thoughts.size(),
          "fruit thoughts must repeat in count");
    check(a.last_trace().budget_remaining == b.last_trace().budget_remaining,
          "fruit thoughts must repeat in consumption");
    check(a.last_trace().to_json() == b.last_trace().to_json(), "the whole trace must repeat");
}

// {
//   責務: [test_speech_does_not_change_decision: 発話の文言と ON/OFF は着手と予算へ影響しない],
//   処理: [1: 同じ局面を探索する 2: 別の文言・発話 OFF の表示器を作って使う 3: 探索結果が変わらない],
//   引数: [],
//   戻り値: []
// }
void test_speech_does_not_change_decision() {
    MaruEngine engine;
    const Position start = Position::startpos();
    const SearchResult before = engine.search(start, SearchLimits{});
    const std::string before_trace = engine.last_trace().to_json();

    MaruSpeechCatalog changed;
    changed.fruit_apple = "まったく別の文言なのだ";
    changed.capture = "別の文言";
    const MaruPresenter on(true, changed);
    const MaruPresenter off(false, MaruSpeechCatalog{});
    check(on.speech_for_fruit(MaruFruitKind::Apple).has_value(), "enabled presenter must speak");
    check(!off.speech_for_fruit(MaruFruitKind::Apple).has_value(), "disabled presenter must stay silent");

    const SearchResult after = engine.search(start, SearchLimits{});
    check(same_move(before.best_move, after.best_move), "speech settings must not change the proposal");
    check(before_trace == engine.last_trace().to_json(), "speech settings must not change the trace");
}

// {
//   責務: [test_retry_excludes_rejected: 拒否された候補は同じ局面の次の提案で繰り返さない],
//   処理: [1: 提案を拒否記録へ入れる 2: 次の提案が別の手になり、拒否の記録が trace に残る 3: 再試行回数が増える],
//   引数: [],
//   戻り値: []
// }
void test_retry_excludes_rejected() {
    MaruEngine engine;
    const Position start = Position::startpos();
    const SearchResult first = engine.search(start, SearchLimits{});
    engine.report_rejection(start, first.best_move);
    check(engine.retry_state().is_rejected(start, first.best_move), "the rejection must be recorded");
    check(engine.retry_state().rejection_count(start) == 1, "the retry count must increase");
    const SearchResult second = engine.search(start, SearchLimits{});
    check(!same_move(first.best_move, second.best_move), "a rejected candidate must not be proposed again");
    bool marked = false;
    for (const MaruCandidateTrace& candidate : engine.last_trace().candidates) {
        if (candidate.move_usi == move_to_usi(first.best_move)) {
            marked = candidate.rejected_by_maru && !candidate.scored;
        }
    }
    check(marked, "the trace must mark the rejected candidate as not evaluated");
    engine.reset_retry_state();
    check(engine.retry_state().rejection_count(start) == 0, "reset must clear the rejection records");
}

// {
//   責務: [test_rejected_record_json: 拒否記録は生データとして 1 行の JSON になり、accepted は偽],
//   処理: [1: 拒否記録を作る 2: JSON に accepted false と生データの区分が入る 3: 引用符が escape される],
//   引数: [],
//   戻り値: []
// }
void test_rejected_record_json() {
    MaruRejectedActionRecord record;
    record.game_ref = "game \"1\"";
    record.ply = 3;
    record.observation_sfen = Position::startpos().to_sfen();
    record.proposed_usi = "9i9f";
    record.rejection_category = "illegal_move";
    record.retry_index = 0;
    record.provenance = MaruProvenance{"obake_maru", "obake-maru-v1", "maru-config-v1", 203};
    const std::string line = to_json_line(record);
    check(contains(line, "\"accepted\":false"), "a rejected record must say accepted false");
    check(contains(line, "\"dataset_kind\":\"raw_maru\""), "a rejected record must be raw data by default");
    check(contains(line, "\"game_ref\":\"game \\\"1\\\"\""), "quotes in the game reference must be escaped");
    check(line.find('\n') == std::string::npos, "a record must be one line");
}

// {
//   責務: [test_belief_gap: まるの最上位が強いエンジンで下位なら誤解として分析できる],
//   処理: [1: 3 候補の得点を入れる 2: 順位差と誤解の印を確かめる 3: 候補集合が違えば例外],
//   引数: [],
//   戻り値: []
// }
void test_belief_gap() {
    const std::vector<std::pair<std::string, double>> maru{{"7g7f", 10.0}, {"2g2f", 5.0}, {"5i5h", 1.0}};
    const std::vector<std::pair<std::string, double>> teacher{{"7g7f", -300.0}, {"2g2f", 20.0}, {"5i5h", 10.0}};
    const auto entries = analyze_belief_gap(maru, teacher);
    check(entries.size() == 3, "every candidate must be analyzed");
    check(entries[0].maru_rank == 1 && entries[0].teacher_rank == 3, "ranks must be computed");
    check(entries[0].misconception, "a maru favourite that is weak for the teacher must be a misconception");
    check(!entries[1].misconception, "a non-top candidate is not a misconception");
    bool threw = false;
    try {
        static_cast<void>(analyze_belief_gap(maru, {{"7g7f", 1.0}, {"2g2f", 2.0}, {"9i9h", 3.0}}));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "mismatched candidate sets must be rejected");
}

// {
//   責務: [test_character_events: 自駒を取られた出来事は駒の種類によらず、指定の台詞を出す],
//   処理: [1: 相手が自駒を取る局面で判定する（歩・飛のどちらを取られても真）2: まるが取る局面は偽 3: 指定の台詞を確かめる 4: 発話 OFF は無言],
//   引数: [],
//   戻り値: []
// }
void test_character_events() {
    // 後手の歩（5f）が先手の金（5g）を取る局面。先手（まる）の駒が取られる
    const Position gold_taken = Position::from_sfen("4k4/9/9/9/9/4p4/4G4/9/4K4 w - 1");
    // 同じ動きで、取られる駒が先手の飛車の局面
    const Position rook_taken = Position::from_sfen("4k4/9/9/9/9/4p4/4R4/9/4K4 w - 1");
    const Move capture{Square{5, 6}, Square{5, 7}, PieceType::None, false};
    check(detect_own_piece_captured(gold_taken, capture, Color::Black), "losing a gold must raise the event");
    check(detect_own_piece_captured(rook_taken, capture, Color::Black), "losing a rook must raise the same event");

    // 先手（まる）が後手の歩を取る局面では、取られた側ではないので偽
    const Position maru_takes = Position::from_sfen("4k4/9/9/9/9/4G4/4p4/9/4K4 b - 1");
    const Move maru_capture{Square{5, 5}, Square{5, 6}, PieceType::None, false};
    check(!detect_own_piece_captured(maru_takes, maru_capture, Color::Black),
          "maru's own capture must not raise the event");

    const MaruPresenter presenter(true, MaruSpeechCatalog{});
    check(presenter.speech_for_event(MaruCharacterEvent::OwnPieceCaptured) ==
              std::optional<std::string>("ひどいのだ！"),
          "own piece captured speech");
    check(presenter.speech_for_event(MaruCharacterEvent::Win) ==
              std::optional<std::string>("勝ったのだ！まるつよいのだ！"),
          "win speech");
    check(presenter.speech_for_event(MaruCharacterEvent::Loss) ==
              std::optional<std::string>("負けたのだ！しょんぼりなのだ..."),
          "loss speech");
    const MaruPresenter silent(false, MaruSpeechCatalog{});
    check(!silent.speech_for_event(MaruCharacterEvent::Win).has_value(), "disabled presenter must not speak");
}

// {
//   責務: [test_engine_name_and_provenance: エンジン名と版の記録が一致する],
//   処理: [1: 名前を確かめる 2: 思考記録の版と seed が設定と一致する],
//   引数: [],
//   戻り値: []
// }
void test_engine_name_and_provenance() {
    MaruConfig config;
    config.seed = 99;
    MaruEngine engine(config);
    check(engine.name() == "obake_maru", "engine name must be obake_maru");
    static_cast<void>(engine.search(Position::startpos(), SearchLimits{}));
    check(engine.last_trace().algorithm_version == "obake-maru-v1", "trace must record the algorithm version");
    check(engine.last_trace().config_version == "maru-config-v1", "trace must record the config version");
    check(engine.last_trace().seed == derive_decision_seed(99, Position::startpos(), 0), "trace must record the seed");
}

int main() {
    try {
        test_config_validation();
        test_candidates_are_own_knowledge();
        test_nifu_knowledge();
        test_capture_bonus_ignores_piece_value();
        test_abundance_and_scarcity();
        test_check_response_bonus();
        test_check_candidates_resolve();
        test_retry_learns_from_rejection();
        test_feature_contributions_and_trace();
        test_same_seed_same_decision();
        test_budget_and_fruit_thought();
        test_fruit_thought_is_reproducible();
        test_speech_does_not_change_decision();
        test_retry_excludes_rejected();
        test_rejected_record_json();
        test_belief_gap();
        test_character_events();
        test_engine_name_and_provenance();
    } catch (const std::exception& error) {
        std::cerr << "obake_maru_engine_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "obake_maru_engine_test passed\n";
    return 0;
}
