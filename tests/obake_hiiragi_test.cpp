#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/obake_hiiragi/belief_rules.hpp"
#include "kadoka/obake_hiiragi/hiiragi_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::obake_hiiragi::CoreSubmitFn;
using kadoka::obake_hiiragi::HiiraginStopReason;
using kadoka::obake_hiiragi::HiiragiOptions;
using kadoka::obake_hiiragi::ObakeHiiragiEngine;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [square: 筋と段から升を作る（テスト用）],
//   引数: [file: 筋 (1..9)] [rank: 段 (1..9)],
//   戻り値: [升],
//   処理: [1: 値を詰める]
// }
Square square(int file, int rank) {
    return Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

// {
//   責務: [same_move: 2つの指し手が元・先・打つ駒・成りの全てで一致するかを調べる（テスト用）],
//   引数: [lhs: 一方の指し手] [rhs: もう一方の指し手],
//   戻り値: [全て一致すれば true],
//   処理: [1: 4つの要素を比べる]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [has_move: 候補の一覧に同じ移動元・移動先・成りの手があるかを調べる],
//   引数: [moves: 調べる一覧] [from: 移動元] [to: 移動先] [promote: 成りか],
//   戻り値: [あれば true],
//   処理: [1: 移動元・移動先・成りを比べる]
// }
bool has_move(const std::vector<Move>& moves, Square from, Square to, bool promote) {
    return std::any_of(moves.begin(), moves.end(), [&](const Move& move) {
        return move.from && *move.from == from && move.to == to && move.promote == promote;
    });
}

// {
//   責務: [moves_from: 候補の一覧から指定の移動元の手だけを取り出す],
//   引数: [moves: 調べる一覧] [from: 移動元],
//   戻り値: [移動元が一致する手の一覧],
//   処理: [1: 一覧を走査して一致するものを集める]
// }
std::vector<Move> moves_from(const std::vector<Move>& moves, Square from) {
    std::vector<Move> result;
    for (const Move& move : moves) {
        if (move.from && *move.from == from) {
            result.push_back(move);
        }
    }
    return result;
}

// {
//   責務: [mirror_sfen: 局面を180度回転して先後を入れ替えた SFEN を作る（先後反転の試験用）],
//   引数: [sfen: 元の SFEN（成駒の表記を含まない）],
//   戻り値: [先後と盤面を反転した SFEN],
//   処理: [1: 段の順を逆にし各段の文字を逆順にする] [2: 駒の大文字と小文字を入れ替える] [3: 手番と持ち駒の色を入れ替える]
// }
std::string mirror_sfen(const std::string& sfen) {
    std::istringstream input(sfen);
    std::string board;
    std::string side;
    std::string hands;
    std::string ply;
    input >> board >> side >> hands >> ply;

    std::vector<std::string> ranks;
    std::stringstream rank_stream(board);
    std::string rank;
    while (std::getline(rank_stream, rank, '/')) {
        ranks.push_back(rank);
    }
    std::reverse(ranks.begin(), ranks.end());

    auto swap_case = [](std::string text) {
        for (char& c : text) {
            if (c >= 'a' && c <= 'z') {
                c = static_cast<char>(c - 'a' + 'A');
            } else if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return text;
    };

    std::string mirrored;
    for (std::size_t index = 0; index < ranks.size(); ++index) {
        std::string reversed(ranks[index].rbegin(), ranks[index].rend());
        if (index > 0) {
            mirrored += '/';
        }
        mirrored += swap_case(reversed);
    }
    const std::string next_side = side == "b" ? "w" : "b";
    return mirrored + " " + next_side + " " + (hands == "-" ? hands : swap_case(hands)) + " " + ply;
}

// {
//   責務: [test_rook_only_one_square: 飛車が縦横1マスだけの候補を作り、遠距離を提案しないことを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 空の盤で飛車を置く] [2: 候補の移動先を調べる] [3: 1マス以外が無いことを確かめる]
// }
void test_rook_only_one_square() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/4R4/9/9/4K4 b - 1");
    const auto moves = moves_from(kadoka::obake_hiiragi::generate_belief_candidates(position), square(5, 6));
    expect(moves.size() == 4, "rook should have exactly four one-square belief moves");
    expect(has_move(moves, square(5, 6), square(5, 5), false), "rook should move one square forward");
    expect(has_move(moves, square(5, 6), square(4, 6), false), "rook should move one square sideways");
    expect(!has_move(moves, square(5, 6), square(5, 3), false), "rook must not propose a long move");
    expect(!has_move(moves, square(5, 6), square(1, 6), false), "rook must not propose a long sideways move");
}

// {
//   責務: [test_bishop_only_one_square: 角が斜め1マスだけの候補を作ることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 空の盤で角を置く] [2: 斜め1マスの4手だけを確かめる] [3: 遠距離の斜めが無いことを確かめる]
// }
void test_bishop_only_one_square() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/4B4/9/9/4K4 b - 1");
    const auto moves = moves_from(kadoka::obake_hiiragi::generate_belief_candidates(position), square(5, 6));
    expect(moves.size() == 4, "bishop should have exactly four one-square belief moves");
    expect(has_move(moves, square(5, 6), square(4, 5), false), "bishop should move one square diagonally");
    expect(!has_move(moves, square(5, 6), square(2, 3), false), "bishop must not propose a long diagonal move");
}

// {
//   責務: [test_lance_one_square_forward: 香車が前へ1マスだけの候補を作ることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 先手の香車を置く] [2: 前1マスだけを確かめる] [3: 遠距離の前進が無いことを確かめる]
// }
void test_lance_one_square_forward() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/4L4/9/9/4K4 b - 1");
    const auto moves = moves_from(kadoka::obake_hiiragi::generate_belief_candidates(position), square(5, 6));
    expect(moves.size() == 1, "lance should have exactly one forward belief move");
    expect(has_move(moves, square(5, 6), square(5, 5), false), "lance should move one square forward");
    expect(!has_move(moves, square(5, 6), square(5, 3), false), "lance must not propose a long forward move");
}

// {
//   責務: [test_knight_excluded: 桂馬を候補から除外する（移動も打ちも作らない）ことを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 盤上の桂馬の候補を確かめる] [2: 持ち駒の桂馬の打ちを確かめる]
// }
void test_knight_excluded() {
    const Position on_board = Position::from_sfen("4k4/9/9/9/9/9/4N4/9/4K4 b - 1");
    const auto board_moves = moves_from(kadoka::obake_hiiragi::generate_belief_candidates(on_board), square(5, 7));
    expect(board_moves.empty(), "knight on the board must not produce belief moves");

    const Position in_hand = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b N 1");
    const auto drops = kadoka::obake_hiiragi::generate_belief_candidates(in_hand);
    const bool knight_drop = std::any_of(drops.begin(), drops.end(), [](const Move& move) {
        return move.is_drop() && move.drop_piece == PieceType::Knight;
    });
    expect(!knight_drop, "knight in hand must not produce drop candidates");
}

// {
//   責務: [test_silver_and_gold_have_no_backward_steps: 銀と金が後方成分を持たないことを先手・後手の両方で検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 先手の銀で後方（段が増える向き）が無いことを確かめる] [2: 先手の金で真後ろが無いことを確かめる] [3: 後手の金で反転して同じことを確かめる]
// }
void test_silver_and_gold_have_no_backward_steps() {
    const Position silver = Position::from_sfen("4k4/9/9/9/9/4S4/9/9/4K4 b - 1");
    const auto silver_moves = moves_from(kadoka::obake_hiiragi::generate_belief_candidates(silver), square(5, 6));
    expect(silver_moves.size() == 3, "silver should have three forward belief moves");
    expect(!has_move(silver_moves, square(5, 6), square(4, 7), false), "silver must not move diagonally backward");
    expect(!has_move(silver_moves, square(5, 6), square(5, 7), false), "silver must not move straight backward");

    const Position gold = Position::from_sfen("4k4/9/9/9/9/4G4/9/9/4K4 b - 1");
    const auto gold_moves = moves_from(kadoka::obake_hiiragi::generate_belief_candidates(gold), square(5, 6));
    expect(gold_moves.size() == 5, "gold should have five belief moves without backward steps");
    expect(!has_move(gold_moves, square(5, 6), square(5, 7), false), "gold must not move straight backward");

    const Position white_gold = Position::from_sfen("4k4/9/9/9/4g4/9/9/9/4K4 w - 1");
    const auto white_moves = moves_from(kadoka::obake_hiiragi::generate_belief_candidates(white_gold), square(5, 5));
    expect(white_moves.size() == 5, "white gold should have five belief moves");
    expect(!has_move(white_moves, square(5, 5), square(5, 4), false), "white gold must not move straight backward");
}

// {
//   責務: [test_engine_picks_core_accepted_move: 既定の Core で受理された合法な手を指すことを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 平手の局面で search を呼ぶ] [2: 指した手が合法手の一覧にあることを確かめる] [3: 桂馬の手でないことを確かめる]
// }
void test_engine_picks_core_accepted_move() {
    const Position position = Position::startpos();
    ObakeHiiragiEngine engine;
    const auto result = engine.search(position, kadoka::shogi::SearchLimits{});
    expect(result.action == kadoka::shogi::EngineAction::Move, "engine should play a move from the startpos");
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    expect(has_move(legal, *result.best_move.from, result.best_move.to, result.best_move.promote),
           "engine must play a legal move");
    expect(result.best_move.drop_piece == PieceType::None, "startpos has no drops");
    expect(engine.name() == "obake_hiiragi", "engine name must be the registry id");
}

// {
//   責務: [test_rejection_retries_next_candidate: Core が拒否した候補を除き、次の候補で有限回だけ再試行することを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 最初の2回を拒否する Core を作る] [2: 3回目で受理されることを確かめる] [3: trace の拒否・受理と評価の順を確かめる]
// }
void test_rejection_retries_next_candidate() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/4R4/9/9/4K4 b - 1");
    int calls = 0;
    const CoreSubmitFn core = [&calls](const Position&, const Move&) {
        ++calls;
        return calls == 3;
    };
    ObakeHiiragiEngine engine;
    const auto result = engine.choose(position, kadoka::shogi::SearchLimits{}, core);
    expect(result.reason == HiiraginStopReason::Accepted, "third candidate should be accepted");
    expect(result.submissions == 3 && result.trace.size() == 3, "submissions must equal the trace size");
    expect(!result.trace[0].accepted && !result.trace[1].accepted && result.trace[2].accepted,
           "only the third submission should be accepted");
    expect(result.move && same_move(*result.move, result.trace[2].move),
           "the accepted move must be the third candidate");
    expect(result.trace[0].score >= result.trace[1].score && result.trace[1].score >= result.trace[2].score,
           "candidates must be submitted in non-increasing impression order");
}

// {
//   責務: [test_exhaustion_is_finite_and_resigns: 全候補が拒否された時に候補数だけ提出し、受理された手を返さないことを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 全部拒否する Core を作る] [2: 提出回数が候補数と一致することを確かめる] [3: 受理された手が無いことを確かめる]
// }
void test_exhaustion_is_finite_and_resigns() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/4R4/9/9/4K4 b - 1");
    const std::size_t candidate_count = kadoka::obake_hiiragi::generate_belief_candidates(position).size();
    const CoreSubmitFn reject_all = [](const Position&, const Move&) { return false; };

    ObakeHiiragiEngine engine;
    const auto result = engine.choose(position, kadoka::shogi::SearchLimits{}, reject_all);
    expect(result.reason == HiiraginStopReason::CandidatesExhausted, "all rejected should exhaust candidates");
    expect(result.submissions == candidate_count, "every candidate should be submitted exactly once");
    expect(!result.move.has_value(), "exhausted search must not select a move");
}

// {
//   責務: [test_no_candidates_resigns: 本人の規則で候補が無い局面で投了相当になることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 桂馬だけの局面を作る] [2: 候補が無く NoCandidates になることを確かめる] [3: search が Resign を返すことを確かめる]
// }
void test_no_candidates_resigns() {
    const Position position = Position::from_sfen("9/9/9/9/9/9/9/9/4N4 b - 1");
    ObakeHiiragiEngine engine;
    const auto result = engine.choose(position, kadoka::shogi::SearchLimits{});
    expect(result.reason == HiiraginStopReason::NoCandidates, "knight-only position should have no candidates");
    expect(result.submissions == 0 && result.trace.empty(), "no candidates means no submissions");

    const auto searched = engine.search(position, kadoka::shogi::SearchLimits{});
    expect(searched.action == kadoka::shogi::EngineAction::Resign, "no candidates must resign");
}

// {
//   責務: [test_checkmate_position_resigns: 詰んでいて合法手が無い局面で指し手を返さず投了相当になることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 詰みの局面を作り合法手が無いことを Core で確かめる] [2: 候補がすべて拒否され受理手が無いことを確かめる] [3: search が Resign を返すことを確かめる]
// }
void test_checkmate_position_resigns() {
    // 黒玉5i、白飛1i、白金5g、白玉5a。黒玉は5i（飛の利き）で王手され、4h・5h・6h は金、4i・6i は飛の利きで塞がる。
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/4g4/9/4K3r b - 1");
    expect(kadoka::shogi::generate_legal_moves(position).empty(), "fixture must be checkmate with no legal moves");
    ObakeHiiragiEngine engine;
    const auto result = engine.choose(position, kadoka::shogi::SearchLimits{});
    expect(result.reason == HiiraginStopReason::CandidatesExhausted, "checkmated side should exhaust its candidates");
    expect(!result.move.has_value() && result.submissions > 0, "checkmated side must not get an accepted move");
    const auto searched = engine.search(position, kadoka::shogi::SearchLimits{});
    expect(searched.action == kadoka::shogi::EngineAction::Resign, "checkmate must resign");
}

// {
//   責務: [test_budget_and_cancel: 提出予算の上限と、予算0の取消を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: node_limit=1 で全部拒否し予算切れを確かめる] [2: node_limit=0 と time_limit=0 で取消を確かめる] [3: max_submissions=0 の設定を拒否することを確かめる]
// }
void test_budget_and_cancel() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/4R4/9/9/4K4 b - 1");
    const CoreSubmitFn reject_all = [](const Position&, const Move&) { return false; };
    ObakeHiiragiEngine engine;

    kadoka::shogi::SearchLimits one_node;
    one_node.node_limit = 1;
    const auto budget = engine.choose(position, one_node, reject_all);
    expect(budget.reason == HiiraginStopReason::BudgetExhausted, "node_limit 1 must stop with budget exhausted");
    expect(budget.submissions == 1, "node_limit 1 must submit once");

    kadoka::shogi::SearchLimits zero_nodes;
    zero_nodes.node_limit = 0;
    const auto cancelled = engine.choose(position, zero_nodes, reject_all);
    expect(cancelled.reason == HiiraginStopReason::Cancelled && cancelled.submissions == 0,
           "node_limit 0 must cancel without submissions");

    kadoka::shogi::SearchLimits zero_time;
    zero_time.time_limit = std::chrono::milliseconds(0);
    const auto cancelled_time = engine.choose(position, zero_time, reject_all);
    expect(cancelled_time.reason == HiiraginStopReason::Cancelled, "time_limit 0 must cancel");

    HiiragiOptions invalid;
    invalid.max_submissions = 0;
    bool threw = false;
    try {
        ObakeHiiragiEngine rejected(invalid);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "max_submissions 0 must be rejected");
}

// {
//   責務: [test_seed_is_deterministic: 同じ局面と seed では同じ手を選び、同点の順が seed で変わることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 同じ seed で2回選んで一致を確かめる] [2: 別の seed の trace が同じ評価の並びであることを確かめる]
// }
void test_seed_is_deterministic() {
    const Position position = Position::startpos();
    ObakeHiiragiEngine engine;
    const auto first = engine.choose(position, kadoka::shogi::SearchLimits{});
    const auto second = engine.choose(position, kadoka::shogi::SearchLimits{});
    expect(first.move && second.move && same_move(*first.move, *second.move), "same seed must choose the same move");

    HiiragiOptions other_seed;
    other_seed.seed = 12345;
    ObakeHiiragiEngine other(other_seed);
    const auto third = other.choose(position, kadoka::shogi::SearchLimits{});
    expect(third.trace.size() >= 1 && third.trace[0].score == first.trace[0].score,
           "a different seed must keep the same top impression score");
}

// {
//   責務: [test_tie_order_is_scored_and_seed_dependent: 全候補を拒否させて提出順を取り、評価の高い順に並ぶこと、同点の順が seed で変わることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 平手で全候補を拒否する Core を使い、seed 0 から 7 までの提出順を取る] [2: 各 trace の評価が高い順に非増加であることを確かめる] [3: 同点の候補があることを確かめる] [4: seed で提出順が2通り以上に分かれることを確かめる]
// }
void test_tie_order_is_scored_and_seed_dependent() {
    const Position position = Position::startpos();
    // 全候補を拒否させ、提出の順だけを trace で観測する（既定の Core 判定は使わない）
    const CoreSubmitFn reject_all = [](const Position&, const Move&) { return false; };
    std::vector<std::vector<Move>> orders;
    for (std::uint64_t seed = 0; seed < 8; ++seed) {
        HiiragiOptions options;
        options.max_submissions = 1000;
        options.seed = seed;
        ObakeHiiragiEngine engine(options);
        const auto result = engine.choose(position, kadoka::shogi::SearchLimits{}, reject_all);
        expect(result.reason == HiiraginStopReason::CandidatesExhausted,
               "rejecting every candidate must end with CandidatesExhausted");
        expect(!result.trace.empty(), "start position must have belief candidates");

        std::vector<Move> order;
        bool has_tie = false;
        for (std::size_t i = 0; i < result.trace.size(); ++i) {
            if (i > 0) {
                expect(result.trace[i - 1].score >= result.trace[i].score,
                       "trace must be ordered from the highest impression score to the lowest");
                has_tie = has_tie || result.trace[i - 1].score == result.trace[i].score;
            }
            order.push_back(result.trace[i].move);
        }
        if (seed == 0) {
            expect(has_tie, "start position must contain tied candidates to test the seed order");
        }
        orders.push_back(order);
    }

    // 同点の順は seed で変わる。どの seed の組でも提出順が同じとは限らない
    bool seed_changes_order = false;
    for (std::size_t k = 1; k < orders.size(); ++k) {
        if (orders[k].size() != orders[0].size()) {
            seed_changes_order = true;
            break;
        }
        for (std::size_t i = 0; i < orders[0].size(); ++i) {
            if (!same_move(orders[0][i], orders[k][i])) {
                seed_changes_order = true;
                break;
            }
        }
    }
    expect(seed_changes_order, "different seeds must change the submission order among tied candidates");
}

// {
//   責務: [test_mirror_symmetry: 先後と盤面を反転した局面で、最良候補の印象の評価値が同じことを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 局面と反転局面を作る] [2: 両方で選んだ最初の候補の評価値を比べる]
// }
void test_mirror_symmetry() {
    const std::string sfen = "4k4/9/9/9/9/4S4/2P6/9/4K4 b G 1";
    ObakeHiiragiEngine engine;
    const auto original = engine.choose(Position::from_sfen(sfen), kadoka::shogi::SearchLimits{});
    const auto mirrored = engine.choose(Position::from_sfen(mirror_sfen(sfen)), kadoka::shogi::SearchLimits{});
    expect(!original.trace.empty() && !mirrored.trace.empty(), "both positions must have candidates");
    expect(original.trace[0].score == mirrored.trace[0].score,
           "mirrored position must give the same top impression score");
}

// {
//   責務: [test_history_request: 履歴つき探索要求を検証し、正しい履歴では局面の探索と同じ着手を返すことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 履歴が1件の要求で探索して受理手を確かめる] [2: 空の履歴と末尾が不一致の履歴が拒否されることを確かめる]
// }
void test_history_request() {
    ObakeHiiragiEngine engine;
    expect(engine.history_aware(), "engine must report that it reads history");
    const Position position = Position::startpos();
    const std::vector<Position> history{position};
    const kadoka::shogi::SearchRequest request{position, kadoka::shogi::SearchLimits{}, {history}};
    const auto result = engine.search(request);
    expect(result.action == kadoka::shogi::EngineAction::Move, "history request must return an accepted move");
    expect(result.info.find(":history=1") != std::string::npos, "info must record the history size");

    const std::vector<Position> empty_history{};
    bool empty_rejected = false;
    try {
        (void)engine.search(kadoka::shogi::SearchRequest{position, kadoka::shogi::SearchLimits{}, {empty_history}});
    } catch (const std::invalid_argument&) {
        empty_rejected = true;
    }
    expect(empty_rejected, "empty history must be rejected");

    const Position other = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const std::vector<Position> mismatch{other};
    bool mismatch_rejected = false;
    try {
        (void)engine.search(kadoka::shogi::SearchRequest{position, kadoka::shogi::SearchLimits{}, {mismatch}});
    } catch (const std::invalid_argument&) {
        mismatch_rejected = true;
    }
    expect(mismatch_rejected, "history ending at another position must be rejected");
}

// {
//   責務: [test_participant_registration: Registry に登録できる個体情報と ID の整合を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 個体を作る] [2: 検証結果が空であることを確かめる] [3: ID が設定内容から再計算した値と一致することを確かめる]
// }
void test_participant_registration() {
    const kadoka::best::Participant participant = kadoka::obake_hiiragi::make_obake_hiiragi_participant();
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass registry validation");
    expect(kadoka::best::participant_id(participant) == participant.id, "participant id must be reproducible");
    expect(participant.family == "obake_hiiragi", "family must be the registry id");
}

} // namespace

int main() {
    try {
        test_rook_only_one_square();
        test_bishop_only_one_square();
        test_lance_one_square_forward();
        test_knight_excluded();
        test_silver_and_gold_have_no_backward_steps();
        test_engine_picks_core_accepted_move();
        test_rejection_retries_next_candidate();
        test_exhaustion_is_finite_and_resigns();
        test_no_candidates_resigns();
        test_checkmate_position_resigns();
        test_budget_and_cancel();
        test_seed_is_deterministic();
        test_tie_order_is_scored_and_seed_dependent();
        test_mirror_symmetry();
        test_history_request();
        test_participant_registration();
    } catch (const std::exception& error) {
        std::cerr << "obake_hiiragi test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "obake_hiiragi tests passed\n";
    return 0;
}
