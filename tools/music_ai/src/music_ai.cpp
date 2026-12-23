#include "kadoka/music_ai/music_ai.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace kadoka::music_ai {

namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 長音階の音度（半音数）。筋の循環に使う。仮の値 #362
constexpr std::array<int, 7> kMajorScale{0, 2, 4, 5, 7, 9, 11};

// 跳躍とみなす半音数（これを超える音程）。仮の値 #362
constexpr int kLeapThreshold = 7;

// 順次進行とみなす最大の半音数。仮の値 #362
constexpr int kStepThreshold = 2;

// 手の鍵の型（同点の決定に使う）。
using MoveKey = std::tuple<int, int, int, int, int, int>;

/*
{
  "責務": { "relative_file": "手番側の視点での筋（黒はそのまま、白は反転）を返す" },
  "引数": { "square": "升", "mover": "手番側" },
  "戻り値": { "file": "1..9 の筋" }
}
*/
int relative_file(Square square, Color mover) {
    return mover == Color::Black ? square.file : 10 - square.file;
}

/*
{
  "責務": { "relative_rank": "手番側の視点での段（黒はそのまま、白は反転）を返す" },
  "引数": { "square": "升", "mover": "手番側" },
  "戻り値": { "rank": "1..9 の段" }
}
*/
int relative_rank(Square square, Color mover) {
    return mover == Color::Black ? square.rank : 10 - square.rank;
}

/*
{
  "責務": { "is_major": "大駒（飛・角・龍・馬）かを判定する" },
  "引数": { "type": "駒種" },
  "戻り値": { "major": "大駒なら true" }
}
*/
bool is_major(PieceType type) {
    return type == PieceType::Rook || type == PieceType::Bishop || type == PieceType::Dragon ||
           type == PieceType::Horse;
}

/*
{
  "責務": { "move_key": "合法手の並びの鍵（同点の決定に使う。小さいほど優先）を、手番側の視点の座標で返す" },
  "処理": ["移動元（打つ手は 0,0）、移動先、打つ駒、成りの順に並べる。座標は先後反転に対して不変になるよう手番側の視点へ正規化する"],
  "引数": {
    "move": "合法手",
    "mover": "手番側"
  },
  "戻り値": { "key": "辞書順で比べる鍵" }
}
*/
MoveKey move_key(const Move& move, Color mover) {
    const int from_file = move.from ? relative_file(*move.from, mover) : 0;
    const int from_rank = move.from ? relative_rank(*move.from, mover) : 0;
    return MoveKey{from_file,
                   from_rank,
                   relative_file(move.to, mover),
                   relative_rank(move.to, mover),
                   static_cast<int>(move.drop_piece),
                   move.promote ? 1 : 0};
}

/*
{
  "責務": { "is_trivial_motif": "音程の3つ組が全て0（同音連打）かを判定する" },
  "引数": { "key": "3つの音程" },
  "戻り値": { "trivial": "全て0なら true（動機ではなく反復として扱う）" }
}
*/
bool is_trivial_motif(const std::array<int, 3>& key) {
    return key[0] == 0 && key[1] == 0 && key[2] == 0;
}

/*
{
  "責務": { "motif_of": "4つの連続する音高から、3つの連続する音程を作る" },
  "引数": { "p0": "1つ目の音高", "p1": "2つ目", "p2": "3つ目", "p3": "4つ目" },
  "戻り値": { "key": "音程の3つ組" }
}
*/
std::array<int, 3> motif_of(int p0, int p1, int p2, int p3) {
    return {p1 - p0, p2 - p1, p3 - p2};
}

} // namespace

MoveEvent make_move_event(const Position& before, const Move& move, int ply) {
    if (!move.to.valid()) {
        throw std::invalid_argument("move destination is outside the board");
    }
    MoveEvent event;
    event.ply = ply;
    event.mover = before.side_to_move();
    event.to = move.to;
    event.promote = move.promote;
    event.is_drop = move.is_drop();

    if (move.is_drop()) {
        if (move.drop_piece == PieceType::None) {
            throw std::invalid_argument("drop move has no piece");
        }
        event.piece = move.drop_piece;
    } else {
        const Square from = *move.from;
        if (!from.valid()) {
            throw std::invalid_argument("move source is outside the board");
        }
        const shogi::Piece& moving = before.at(from);
        if (moving.empty() || moving.color != event.mover) {
            throw std::invalid_argument("move source has no piece of the side to move");
        }
        event.piece = moving.type;
        event.from = from;
    }

    const shogi::Piece& target = before.at(move.to);
    if (!target.empty() && target.color != event.mover) {
        event.capture = true;
        event.captured = target.type;
    }

    // 王手は着手後の相手側について判定する（自玉の安全は合法手生成で保証済み）。
    const Position after = before.after_move(move);
    event.check = shogi::is_in_check(after, shogi::opposite(event.mover));
    return event;
}

NoteEvent sonify(const MoveEvent& event, int onset, const SonifierPreset& preset) {
    // 音高: 筋で音度、段で1オクターブ（3段ごと）を決める。手番側の視点で座標を正規化する。
    const int rel_file = relative_file(event.to, event.mover);
    const int rel_rank = relative_rank(event.to, event.mover);
    const int degree = (rel_file - 1) % 7;
    const int octave = (rel_rank - 1) / 3;
    int pitch = preset.base_pitch + 12 * octave + kMajorScale[static_cast<std::size_t>(degree)];
    if (event.capture) {
        pitch += preset.capture_pitch_shift;
    }
    if (event.check) {
        pitch += preset.check_pitch_shift;
    }
    if (is_major(event.piece)) {
        pitch += preset.major_register_shift;
    }

    // 長さ: 打つ手は短く、駒取り・成りは長くする。
    int duration = event.is_drop ? preset.drop_duration : preset.move_duration;
    if (event.capture) {
        duration += preset.capture_extra_duration;
    }
    if (event.promote) {
        duration += preset.promote_extra_duration;
    }

    // 音量: 王手・駒取り・成りで強くする。
    int velocity = preset.base_velocity;
    if (event.check) {
        velocity += preset.check_velocity;
    }
    if (event.capture) {
        velocity += preset.capture_velocity;
    }
    if (event.promote) {
        velocity += preset.promote_velocity;
    }

    NoteEvent note;
    note.onset = onset;
    note.pitch = std::clamp(pitch, 0, 127);
    note.duration = std::max(1, duration);
    note.velocity = std::clamp(velocity, 1, 127);
    note.channel = event.mover == Color::Black ? 0 : 1;
    note.tense = event.capture || event.check;
    return note;
}

MusicState::MusicState(std::size_t tail_size) : tail_size_(tail_size) {
    if (tail_size_ < kMinTailSize) {
        throw std::invalid_argument("music tail size is shorter than the minimum");
    }
}

void MusicState::append(const NoteEvent& note) {
    // 直近3音と新しい音から音程の3つ組を作り、出現数を増やす（追加済みの音だけを数える）。
    if (tail_.size() >= 3) {
        const std::size_t n = tail_.size();
        ++motif_counts_[motif_of(tail_[n - 3].pitch, tail_[n - 2].pitch, tail_[n - 1].pitch, note.pitch)];
    }
    tail_.push_back(note);
    if (tail_.size() > tail_size_) {
        tail_.erase(tail_.begin());
    }
    ++note_count_;
    next_onset_ = note.onset + note.duration;
}

MusicScore score_window(std::span<const NoteEvent> window, bool motif_recurs, const MusicWeights& weights) {
    MusicScore score;
    const std::size_t n = window.size();
    if (n >= 2) {
        std::size_t leap = 0;
        std::size_t step = 0;
        std::size_t repeat = 0;
        std::size_t release = 0;
        std::size_t novel = 0;
        for (std::size_t i = 1; i < n; ++i) {
            const int distance = std::abs(window[i].pitch - window[i - 1].pitch);
            if (distance > kLeapThreshold) {
                ++leap;
            } else if (distance >= 1 && distance <= kStepThreshold) {
                ++step;
            }
            if (distance == 0) {
                ++repeat;
            }
            if (window[i - 1].tense && !window[i].tense) {
                ++release;
            }
            // 新規性: この音の音高類が窓の中で初めて現れるか。
            bool seen = false;
            for (std::size_t j = 0; j < i; ++j) {
                if (window[j].pitch % 12 == window[i].pitch % 12) {
                    seen = true;
                    break;
                }
            }
            if (!seen) {
                ++novel;
            }
        }
        const double pairs = static_cast<double>(n - 1);
        score.components[Leap] = static_cast<double>(leap) / pairs;
        score.components[Step] = static_cast<double>(step) / pairs;
        score.components[Repeat] = static_cast<double>(repeat) / pairs;
        score.components[Novelty] = static_cast<double>(novel) / pairs;
        score.components[Release] = static_cast<double>(release) / pairs;
    }
    score.components[Motif] = motif_recurs ? 1.0 : 0.0;

    for (std::size_t k = 0; k < kComponentCount; ++k) {
        score.total += weights.values[k] * score.components[k];
    }
    return score;
}

MusicScore evaluate_candidate(const MusicState& state, const NoteEvent& candidate, const MusicWeights& weights) {
    // 窓は直近の (tail_size - 1) 音と候補の音。状態は変えない。
    const std::vector<NoteEvent>& tail = state.tail();
    const std::size_t keep = state.tail_size() - 1;
    const std::size_t start = tail.size() > keep ? tail.size() - keep : 0;
    std::vector<NoteEvent> window(tail.begin() + static_cast<std::ptrdiff_t>(start), tail.end());
    window.push_back(candidate);

    // 候補を続けたときの動機: 直近3音と候補の4音から作る3つ組が、それまでに出現した非自明な動機か。
    bool recurs = false;
    if (tail.size() >= 3) {
        const std::size_t n = tail.size();
        const std::array<int, 3> key =
            motif_of(tail[n - 3].pitch, tail[n - 2].pitch, tail[n - 1].pitch, candidate.pitch);
        if (!is_trivial_motif(key)) {
            const auto found = state.motif_counts().find(key);
            recurs = found != state.motif_counts().end() && found->second > 0;
        }
    }
    return score_window(window, recurs, weights);
}

MusicMachine::MusicMachine(MusicMachineOptions options) : options_(std::move(options)) {
    if (options_.tail_size < kMinTailSize) {
        throw std::invalid_argument("music tail size is shorter than the minimum");
    }
    for (const double value : options_.weights.values) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("music weights must be finite");
        }
    }
}

std::string MusicMachine::name() const {
    return std::string(kPureName);
}

namespace {

/*
{
  "責務": { "to_result": "楽曲評価の選択結果を Engine の SearchResult へ詰める" },
  "処理": [
    "合法手が無ければ投了を返す",
    "あれば選んだ手と、楽曲評価の要約（info）を詰める"
  ],
  "引数": { "choice": "選択結果" },
  "戻り値": { "result": "Engine の結果" }
}
*/
shogi::SearchResult to_result(const MusicChoice& choice) {
    shogi::SearchResult result;
    result.nodes = choice.candidates;
    result.depth = 1;
    if (choice.candidates == 0) {
        result.action = shogi::EngineAction::Resign;
        result.info = "no_legal_moves";
        return result;
    }
    result.best_move = choice.move;
    std::ostringstream info;
    info << "music_score=" << choice.score.total << " candidates=" << choice.candidates
         << " sonifier=" << kSonifierVersion;
    result.info = info.str();
    return result;
}

} // namespace

shogi::SearchResult MusicMachine::search(const Position& position, const shogi::SearchLimits&) {
    const MusicState state(options_.tail_size);
    return to_result(choose(position, state));
}

shogi::SearchResult MusicMachine::search(const shogi::SearchRequest& request) {
    const auto positions = request.history.positions;
    if (positions.empty()) {
        throw std::invalid_argument("search request history must not be empty");
    }
    if (!shogi::detail::same_position(positions.back(), request.position)) {
        throw std::invalid_argument("search request history does not end at the position");
    }

    // 履歴の隣り合う局面を、合法手を当てはめて手に戻し、音列を作り直す（決定論的）。
    MusicState state(options_.tail_size);
    for (std::size_t i = 0; i + 1 < positions.size(); ++i) {
        const Position& before = positions[i];
        const Position& after = positions[i + 1];
        std::optional<Move> found{};
        for (const Move& move : shogi::generate_legal_moves(before)) {
            if (shogi::detail::same_position(before.after_move(move), after)) {
                found = move;
                break;
            }
        }
        if (!found) {
            throw std::invalid_argument("history transition is not a legal move");
        }
        const MoveEvent event = make_move_event(before, *found, static_cast<int>(i) + 1);
        state.append(sonify(event, state.next_onset(), options_.sonifier));
    }
    return to_result(choose(request.position, state));
}

MusicChoice MusicMachine::choose(const Position& position, const MusicState& state) const {
    MusicChoice choice;
    // 終局していれば合法手を作らず、候補なしとして返す。
    if (shogi::adjudicate_terminal_position(position).status != shogi::TerminalPositionStatus::Ongoing) {
        return choice;
    }
    const std::vector<Move> moves = shogi::generate_legal_moves(position);
    choice.candidates = moves.size();
    if (moves.empty()) {
        return choice;
    }

    const int ply = static_cast<int>(state.note_count()) + 1;
    bool have_best = false;
    for (const Move& move : moves) {
        const MoveEvent event = make_move_event(position, move, ply);
        const NoteEvent note = sonify(event, state.next_onset(), options_.sonifier);
        const MusicScore score = evaluate_candidate(state, note, options_.weights);
        // 同点は手の鍵が小さい方を選ぶ（結果を決定論的にする）。
        if (!have_best || score.total > choice.score.total ||
            (score.total == choice.score.total &&
             move_key(move, position.side_to_move()) < move_key(choice.move, position.side_to_move()))) {
            choice.move = move;
            choice.score = score;
            have_best = true;
        }
    }
    return choice;
}

} // namespace kadoka::music_ai
