#include "kadoka/music/core_adapter.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace kadoka::music {

namespace {

// { "責務": { "kind_of": "Core の駒種を成る前の PieceKind にする" }, "引数": ["type: Core の駒種"], "戻り値": ["PieceKind"], "エラー": ["None は std::invalid_argument"] }
PieceKind kind_of(const shogi::PieceType type) {
    using shogi::PieceType;
    switch (type) {
    case PieceType::Pawn:
    case PieceType::ProPawn:
        return PieceKind::Pawn;
    case PieceType::Lance:
    case PieceType::ProLance:
        return PieceKind::Lance;
    case PieceType::Knight:
    case PieceType::ProKnight:
        return PieceKind::Knight;
    case PieceType::Silver:
    case PieceType::ProSilver:
        return PieceKind::Silver;
    case PieceType::Gold:
        return PieceKind::Gold;
    case PieceType::Bishop:
    case PieceType::Horse:
        return PieceKind::Bishop;
    case PieceType::Rook:
    case PieceType::Dragon:
        return PieceKind::Rook;
    case PieceType::King:
        return PieceKind::King;
    case PieceType::None:
        break;
    }
    throw std::invalid_argument("駒がありません");
}

// { "責務": { "Line": "探索中の1手順の局面列・音列・採点状態" } }
struct Line {
    std::vector<shogi::Position> positions;
    std::vector<MusicNote> notes;
    MusicState state;
};

// { "責務": { "extend": "手順を1手延ばした複製を作る" }, "引数": ["line: 元の手順", "move: 合法手", "preset: 写像"], "戻り値": ["延ばした手順"] }
Line extend(const Line& line, const shogi::Move& move, const SonifierPreset& preset) {
    Line next = line;
    const auto& position = line.positions.back();
    const auto note = sonify_move(to_move_event(position, move, static_cast<int>(line.notes.size()) + 1), preset);
    next.positions.push_back(position.after_move(move));
    next.notes.push_back(note);
    next.state.append(note);
    return next;
}

// { "責務": { "leaf_score": "葉の音列を採点し、退化なら減点する" }, "引数": ["line: 手順", "config: 設定"], "戻り値": ["0 以上の点"] }
int leaf_score(const Line& line, const SearchConfig& config) {
    int score = config.scorer ? config.scorer(line.notes) : line.state.score().total;
    if (config.degeneracy_penalty > 0 && detect_degeneracy(line.notes, config.degeneracy).flagged)
        score -= config.degeneracy_penalty;
    return std::max(score, 0);
}

// { "責務": { "splitmix": "seed から決定論的な擬似乱数を作る" }, "引数": ["state: 乱数の状態（更新する）"], "戻り値": ["64bit の値"] }
std::uint64_t splitmix(std::uint64_t& state) {
    std::uint64_t value = (state += 0x9e3779b97f4a7c15ULL);
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

// { "責務": { "Totals": "1候補の葉の集計" } }
struct Totals {
    std::int64_t sum = 0;
    int best = 0;
    std::size_t count = 0;
};

// { "責務": { "Walker": "予算と取消を見ながら深さ優先で葉を集める" } }
struct Walker {
    const SearchConfig& config;
    const SonifierPreset& preset;
    std::size_t nodes = 0;
    StopReason stop = StopReason::Completed;

    // { "責務": { "halted": "取消か節点の上限に達したかを調べる" }, "戻り値": ["打ち切るなら true"] }
    bool halted() {
        if (stop != StopReason::Completed)
            return true;
        if (config.cancelled && config.cancelled())
            stop = StopReason::Cancelled;
        else if (config.node_budget != 0 && nodes >= config.node_budget)
            stop = StopReason::NodeBudget;
        return stop != StopReason::Completed;
    }

    // { "責務": { "walk": "残り深さだけ読み、葉の点を集める" }, "引数": ["line: 手順", "remaining: 残り手数", "random: 抽出の状態", "totals: 集計先"] }
    void walk(const Line& line, const int remaining, std::uint64_t& random, Totals& totals) {
        std::vector<shogi::Move> moves;
        if (remaining > 0)
            moves = shogi::generate_legal_moves(line.positions.back());
        if (moves.empty()) {
            const int score = leaf_score(line, config);
            totals.sum += score;
            totals.best = std::max(totals.best, score);
            ++totals.count;
            return;
        }
        std::size_t take = moves.size();
        if (config.width != 0 && config.width < take) {
            take = config.width;
            for (std::size_t i = 0; i < take; ++i)
                std::swap(moves[i], moves[i + splitmix(random) % (moves.size() - i)]);
        }
        for (std::size_t i = 0; i < take && !halted(); ++i) {
            ++nodes;
            walk(extend(line, moves[i], preset), remaining - 1, random, totals);
        }
    }
};

// { "責務": { "gives_mate_in_one": "手番側に詰ます手があるかを調べる" }, "引数": ["position: 局面"], "戻り値": ["あれば true"] }
bool gives_mate_in_one(const shogi::Position& position) {
    for (const auto& move : shogi::generate_legal_moves(position)) {
        const auto next = position.after_move(move);
        if (shogi::is_in_check(next, next.side_to_move()) && shogi::generate_legal_moves(next).empty())
            return true;
    }
    return false;
}

} // namespace

MusicGame::MusicGame(const shogi::Position& start, const SonifierPreset& preset, const EvaluatorConfig& config)
    : preset_(preset), positions_{start}, state_(config) {}

bool MusicGame::play(const shogi::Move& move) {
    const auto legal = shogi::generate_legal_moves(position());
    const bool found = std::any_of(legal.begin(), legal.end(), [&](const shogi::Move& other) {
        return other.from == move.from && other.to == move.to && other.promote == move.promote &&
               other.drop_piece == move.drop_piece;
    });
    if (!found)
        return false;
    const auto note = sonify_move(to_move_event(position(), move, static_cast<int>(moves_.size()) + 1), preset_);
    positions_.push_back(position().after_move(move));
    moves_.push_back(move);
    notes_.push_back(note);
    state_.append(note);
    return true;
}

GameEnd MusicGame::end() const {
    const auto terminal = shogi::adjudicate_terminal_position(position()).status;
    if (terminal == shogi::TerminalPositionStatus::Checkmate)
        return GameEnd::Checkmate;
    if (terminal == shogi::TerminalPositionStatus::NoLegalMoves)
        return GameEnd::NoLegalMoves;
    if (shogi::adjudicate_repetition(positions_).status != shogi::RepetitionStatus::None)
        return GameEnd::Repetition;
    return GameEnd::Ongoing;
}

MoveEvent to_move_event(const shogi::Position& position, const shogi::Move& move, const int ply) {
    MoveEvent event;
    event.ply = ply;
    event.side = position.side_to_move() == shogi::Color::Black ? Side::Black : Side::White;
    event.to = Square{move.to.file, move.to.rank};
    event.drop = move.is_drop();
    if (event.drop) {
        event.piece = kind_of(move.drop_piece);
    } else {
        event.from = Square{move.from->file, move.from->rank};
        event.piece = kind_of(position.at(*move.from).type);
        event.promotes = move.promote;
        if (const auto& target = position.at(move.to); !target.empty()) {
            event.captures = true;
            event.captured = kind_of(target.type);
        }
    }
    const auto next = position.after_move(move);
    event.check = shogi::is_in_check(next, next.side_to_move());
    return event;
}

SearchResult search_music_move(const MusicGame& game, const SearchConfig& config) {
    if (config.depth < 1)
        throw std::invalid_argument("depth は 1 以上である必要があります");
    if (config.mode == GuardMode::NearEqual && !config.shogi_scorer)
        throw std::invalid_argument("NearEqual には shogi_scorer が必要です");

    SearchResult result;
    if (game.end() != GameEnd::Ongoing) {
        result.stop = StopReason::Terminal;
        return result;
    }
    const auto moves = shogi::generate_legal_moves(game.position());
    const Line root{game.positions(), game.notes(), game.state()};

    result.candidates.reserve(moves.size());
    for (const auto& move : moves)
        result.candidates.push_back(CandidateTrace{move, 0, 0, {}, false, true});

    if (config.mode == GuardMode::WithSurvival) {
        for (auto& candidate : result.candidates)
            candidate.allowed = !gives_mate_in_one(game.position().after_move(candidate.move));
    } else if (config.mode == GuardMode::NearEqual) {
        std::vector<int> values;
        for (const auto& move : moves)
            values.push_back(-config.shogi_scorer(game.position().after_move(move))); // 相手視点の符号を反転
        const int best = *std::max_element(values.begin(), values.end());
        for (std::size_t i = 0; i < values.size(); ++i)
            result.candidates[i].allowed = values[i] >= best - config.near_equal_margin;
    }
    if (std::none_of(result.candidates.begin(), result.candidates.end(), [](const auto& c) { return c.allowed; }))
        for (auto& candidate : result.candidates)
            candidate.allowed = true;

    Walker walker{config, game.preset()};
    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        auto& candidate = result.candidates[i];
        if (!candidate.allowed)
            continue;
        if (walker.halted())
            break;
        ++walker.nodes;
        const Line line = extend(root, candidate.move, game.preset());
        candidate.components = line.state.score();
        candidate.degenerate = detect_degeneracy(line.notes, config.degeneracy).flagged;
        Totals totals;
        // 候補ごとに同じ seed から抽出し、候補の順序に点が依存しないようにする
        std::uint64_t random = config.seed;
        walker.walk(line, config.depth - 1, random, totals);
        if (totals.count == 0)
            break;
        candidate.lines = totals.count;
        candidate.score = config.aggregate == Aggregate::Best
                              ? totals.best
                              : static_cast<int>(totals.sum / static_cast<std::int64_t>(totals.count));
        if (!result.move.has_value() || candidate.score > result.score) {
            result.move = candidate.move;
            result.score = candidate.score;
        }
    }
    result.stop = walker.stop;
    result.nodes = walker.nodes;
    return result;
}

} // namespace kadoka::music
