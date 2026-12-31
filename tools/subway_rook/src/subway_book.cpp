#include "kadoka/subway/subway_book.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/subway/root_search.hpp"

#include <array>
#include <cstdint>

namespace kadoka::shogi::subway {

namespace {

/*
{
  "責務": { "BookStep": "先手の座標で書いた基本手順の1手を保持する" },
  "フィールド": { "piece": "動かす駒", "from_file": "出発の筋", "from_rank": "出発の段", "to_file": "行き先の筋", "to_rank": "行き先の段" }
}
*/
struct BookStep {
    PieceType piece;
    int from_file;
    int from_rank;
    int to_file;
    int to_rank;
};

// 四間飛車から飛車を最下段へ引く手書きの手順（棋譜データではない仮の手順 #338）
constexpr std::array<BookStep, 12> kBookSteps{{
    {PieceType::Pawn, 7, 7, 7, 6},
    {PieceType::Pawn, 6, 7, 6, 6},
    {PieceType::Bishop, 8, 8, 7, 7},
    {PieceType::Silver, 7, 9, 7, 8},
    {PieceType::Rook, 2, 8, 6, 8},
    {PieceType::King, 5, 9, 4, 8},
    {PieceType::King, 4, 8, 3, 8},
    {PieceType::King, 3, 8, 2, 8},
    {PieceType::Silver, 3, 9, 3, 8},
    {PieceType::Gold, 6, 9, 5, 8},
    {PieceType::Rook, 6, 8, 6, 9},
    {PieceType::Pawn, 9, 7, 9, 6},
}};

// 安全床・深さ・ノード上限（統合版の初期値と同じ）
constexpr int kBookDepth = 2;                   // 初期値 #338
constexpr std::int64_t kBookNodeLimit = 200000; // 初期値 #338
constexpr int kBookMarginCp = 150;              // 初期値 #338
// 基本手順の手の加点。安全床の内側の他の手より必ず優先する
constexpr int kBookBonus = 100000; // 初期値 #338

} // namespace

/*
{
  "責務": { "find_book_move": "手順を順に調べて最初の合法手を返す" },
  "引数": { "position": "局面" },
  "戻り値": { "move": "基本手順の手か空" }
}
*/
std::optional<Move> find_book_move(const Position& position) {
    const Color side = position.side_to_move();
    const auto square = [side](int file, int rank) {
        const bool black = side == Color::Black;
        return Square{static_cast<std::uint8_t>(black ? file : 10 - file),
                      static_cast<std::uint8_t>(black ? rank : 10 - rank)};
    };
    const std::vector<Move> legal = generate_legal_moves(position);
    for (const BookStep& step : kBookSteps) {
        const Square from = square(step.from_file, step.from_rank);
        const Square to = square(step.to_file, step.to_rank);
        const Piece& piece = position.at(from);
        if (piece.type != step.piece || piece.color != side || !position.at(to).empty()) {
            continue;
        }
        for (const Move& move : legal) {
            if (move.from && *move.from == from && move.to == to && !move.promote) {
                return move;
            }
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "name": "版の ID を返す" },
  "戻り値": { "name": "ID" }
}
*/
std::string SubwayBookEngine::name() const {
    return std::string(kSubwayBookId);
}

/*
{
  "責務": { "search": "基本手順の手を安全床の内側でだけ優先する" },
  "引数": { "position": "局面", "limits": "制限" },
  "戻り値": { "result": "探索結果" }
}
*/
shogi::SearchResult SubwayBookEngine::search(const Position& position, const SearchLimits& limits) {
    const std::optional<Move> book = find_book_move(position);
    return select_with_safety_floor(
        position, limits, kBookDepth, kBookNodeLimit, kBookMarginCp, name(), [&](const Position&, const Move& move) {
            return book && move.from && *move.from == *book->from && move.to == book->to && !move.promote ? kBookBonus
                                                                                                          : 0;
        });
}

/*
{
  "責務": { "make_subway_book_participant": "Book 版の個体を作る" },
  "戻り値": { "participant": "個体" }
}
*/
kadoka::best::Participant make_subway_book_participant() {
    const std::string id(kSubwayBookId);
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = id;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = id;
    participant.model_version = "v1";
    participant.search_config_hash =
        kadoka::best::compute_config_hash({{"variant", id},
                                           {"depth", std::to_string(kBookDepth)},
                                           {"safety_margin_cp", std::to_string(kBookMarginCp)},
                                           {"evaluator", "material"}});
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::shogi::subway
