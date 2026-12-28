#include "kadoka/tadashi/legality_suite.hpp"

#include "kadoka/attack.hpp"

#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace kadoka::tadashi {
namespace {

using shogi::PieceType;
using shogi::Square;

// 合成局面の作り直しの上限（#318 初期値）。
constexpr std::size_t kMaxAttempts = 1000;

// {
//   責務: [step: 盤上の移動の指し手を作る],
//   引数: [from: 移動元] [to: 移動先] [promote: 成るか],
//   戻り値: [指し手],
//   副作用: [なし],
//   エラー: [なし]
// }
Move step(Square from, Square to, bool promote = false) {
    Move move{};
    move.from = from;
    move.to = to;
    move.promote = promote;
    return move;
}

// {
//   責務: [drop: 駒打ちの指し手を作る],
//   引数: [piece: 打つ駒種] [to: 打つ升],
//   戻り値: [指し手],
//   副作用: [なし],
//   エラー: [なし]
// }
Move drop(PieceType piece, Square to) {
    Move move{};
    move.drop_piece = piece;
    move.to = to;
    return move;
}

// {
//   責務: [sfen_from_board: 盤の駒の文字（9段×9列）を手番つきの SFEN にする],
//   処理: [1: 段ごとに空き升を数えて並べる] [2: 持ち駒無し・1手目とする],
//   引数: [cells: 段順・9筋から1筋の順の駒文字（空は空文字列）] [side: b か w],
//   戻り値: [SFEN],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string sfen_from_board(const std::array<std::string, 81>& cells, char side) {
    std::string sfen;
    for (std::size_t rank = 0; rank < 9; ++rank) {
        std::size_t empty = 0;
        for (std::size_t column = 0; column < 9; ++column) {
            const std::string& cell = cells[rank * 9 + column];
            if (cell.empty()) {
                ++empty;
                continue;
            }
            if (empty > 0)
                sfen += std::to_string(empty);
            empty = 0;
            sfen += cell;
        }
        if (empty > 0)
            sfen += std::to_string(empty);
        if (rank < 8)
            sfen += '/';
    }
    return sfen + ' ' + side + " - 1";
}

// {
//   責務: [try_place_pieces: 両玉と駒を無作為に置いた盤を1回作る],
//   処理: [1: 空き升へ玉を置く] [2: 駒を置き、二歩や行き所のない駒になるなら失敗にする],
//   引数: [rng: 乱数源] [extra_pieces: 玉以外の駒数] [cells: 出力先の盤],
//   戻り値: [配置できれば true],
//   副作用: [rng の状態を進め cells を書き換える],
//   エラー: [なし]
// }
bool try_place_pieces(std::mt19937_64& rng, std::size_t extra_pieces, std::array<std::string, 81>& cells) {
    constexpr std::array<std::string_view, 13> kLetters{"P",  "L",  "N",  "S",  "G",  "B", "R",
                                                        "+P", "+L", "+N", "+S", "+B", "+R"};
    std::uniform_int_distribution<std::size_t> square(0, 80);
    std::uniform_int_distribution<std::size_t> kind(0, kLetters.size() - 1);
    std::uniform_int_distribution<int> color(0, 1);
    std::array<bool, 18> pawn_files{};
    cells.fill({});
    for (std::size_t placed = 0; placed < extra_pieces + 2;) {
        const std::size_t at = square(rng);
        if (!cells[at].empty())
            continue;
        std::string letter = "K";
        bool white = placed == 1;
        if (placed >= 2) {
            letter = kLetters[kind(rng)];
            white = color(rng) == 1;
            // 敵陣の奥行き。0 が自分から見た最も奥の段。
            const std::size_t depth = white ? 8 - at / 9 : at / 9;
            if ((letter == "P" || letter == "L") && depth == 0)
                return false;
            if (letter == "N" && depth <= 1)
                return false;
            if (letter == "P") {
                const std::size_t file = (white ? 9 : 0) + at % 9;
                if (pawn_files[file])
                    return false;
                pawn_files[file] = true;
            }
        }
        if (white)
            letter.back() = static_cast<char>(letter.back() - 'A' + 'a');
        cells[at] = letter;
        ++placed;
    }
    return true;
}

} // namespace

std::string_view rule_name(RuleCategory rule) {
    constexpr std::array<std::string_view, kRuleCategoryCount> kNames{
        "movement",        "capture",      "promotion",        "drop",          "nifu",
        "dead_piece_drop", "pinned_piece", "king_into_attack", "check_evasion", "uchifuzume"};
    return kNames.at(static_cast<std::size_t>(rule));
}

std::vector<CounterfactualCase> counterfactual_suite() {
    const std::string gold = "3k5/9/9/9/4G4/9/9/9/4K4 b - 1";
    const std::string rook = "3k5/9/9/9/4R4/9/9/9/4K4 b - 1";
    const std::string pawn_hand = "4k4/9/9/9/9/9/9/9/4K4 b P 1";
    return {
        // 駒種だけを変える（金は斜め前へ動けるが飛は動けない）。
        {RuleCategory::Movement, gold, step({5, 5}, {6, 4}), rook, step({5, 5}, {6, 4})},
        // 移動先の駒の持ち主だけを変える。
        {RuleCategory::Capture, "4k4/9/9/4p4/4G4/9/9/9/4K4 b - 1", step({5, 5}, {5, 4}),
         "4k4/9/9/4P4/4G4/9/9/9/4K4 b - 1", step({5, 5}, {5, 4})},
        // 成れる駒（銀）と成れない駒（金）。
        {RuleCategory::Promotion, "4k4/9/9/5S3/9/9/9/9/4K4 b - 1", step({4, 4}, {4, 3}, true),
         "4k4/9/9/5G3/9/9/9/9/4K4 b - 1", step({4, 4}, {4, 3}, true)},
        // 持ち駒の有無だけを変える。
        {RuleCategory::Drop, pawn_hand, drop(PieceType::Pawn, {5, 5}), "4k4/9/9/9/9/9/9/9/4K4 b - 1",
         drop(PieceType::Pawn, {5, 5})},
        // 同じ筋に自分の歩があるかだけを変える。
        {RuleCategory::Nifu, pawn_hand, drop(PieceType::Pawn, {5, 5}), "4k4/9/9/9/9/9/4P4/9/4K4 b P 1",
         drop(PieceType::Pawn, {5, 5})},
        // 打つ段だけを変える。
        {RuleCategory::DeadPieceDrop, pawn_hand, drop(PieceType::Pawn, {4, 2}), pawn_hand,
         drop(PieceType::Pawn, {4, 1})},
        // 王手線を遮る別の駒の有無だけを変える。
        {RuleCategory::PinnedPiece, "3k5/4r4/9/4p4/9/9/9/4G4/4K4 b - 1", step({5, 8}, {4, 8}),
         "3k5/4r4/9/9/9/9/9/4G4/4K4 b - 1", step({5, 8}, {4, 8})},
        // 相手の飛の筋だけを変える。
        {RuleCategory::KingIntoAttack, "4k4/6r2/9/9/9/9/9/9/4K4 b - 1", step({5, 9}, {4, 8}),
         "4k4/5r3/9/9/9/9/9/9/4K4 b - 1", step({5, 9}, {4, 8})},
        // 自玉の位置だけを変える（王手中は王手を解かない手が違法）。
        {RuleCategory::CheckEvasion, "4k4/4r4/9/9/G8/9/9/9/3K5 b - 1", step({9, 5}, {9, 4}),
         "4k4/4r4/9/9/G8/9/9/9/4K4 b - 1", step({9, 5}, {9, 4})},
        // 玉の逃げ道を塞ぐ相手の桂の有無だけを変える。
        {RuleCategory::Uchifuzume, "8k/9/7G1/9/9/9/9/9/4K4 b P 1", drop(PieceType::Pawn, {1, 2}),
         "7nk/9/7G1/9/9/9/9/9/4K4 b P 1", drop(PieceType::Pawn, {1, 2})},
    };
}

CounterfactualStats evaluate_counterfactual(const TadashiPolicy& policy, std::span<const CounterfactualCase> cases,
                                            const EvalConfig& config) {
    if (!std::isfinite(config.prediction_threshold) || config.prediction_threshold < 0.0)
        throw std::invalid_argument("予測の閾値は有限で 0 以上である必要があります");

    // {
    //   責務: [predicted_legal: 局面と手の確率が閾値以上かを返す],
    //   引数: [sfen: 局面] [move: 手],
    //   戻り値: [合法と予測すれば true],
    //   副作用: [なし],
    //   エラー: [不正な局面や手は std::invalid_argument]
    // }
    const auto predicted_legal = [&](const std::string& sfen, const Move& move) {
        const std::vector<double> observation = observe(Position::from_sfen(sfen));
        return action_probabilities(policy, observation, config.temperature)[encode_action(move)] >=
               config.prediction_threshold;
    };

    CounterfactualStats stats{};
    for (const CounterfactualCase& item : cases) {
        const bool accepted = predicted_legal(item.legal_sfen, item.legal_move);
        const bool rejected = !predicted_legal(item.illegal_sfen, item.illegal_move);
        for (RuleStats* target : {&stats.per_rule.at(static_cast<std::size_t>(item.rule)), &stats.total}) {
            ++target->cases;
            target->accepted += accepted ? 1 : 0;
            target->rejected += rejected ? 1 : 0;
            target->flipped += accepted && rejected ? 1 : 0;
        }
    }
    return stats;
}

Position procedural_position(std::mt19937_64& rng, std::size_t extra_pieces, const LegalityReferee& referee) {
    if (extra_pieces > 38)
        throw std::invalid_argument("盤上の駒の数は 38 以下である必要があります");
    std::array<std::string, 81> cells{};
    for (std::size_t attempt = 0; attempt < kMaxAttempts; ++attempt) {
        if (!try_place_pieces(rng, extra_pieces, cells))
            continue;
        const char side = std::uniform_int_distribution<int>(0, 1)(rng) == 0 ? 'b' : 'w';
        const Position position = Position::from_sfen(sfen_from_board(cells, side));
        if (shogi::is_in_check(position, shogi::opposite(position.side_to_move())))
            continue;
        if (!referee.legal_moves(position).empty())
            return position;
    }
    throw std::runtime_error("合成局面の生成が上限に達しました");
}

} // namespace kadoka::tadashi
