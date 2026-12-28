#include "kadoka/diffusearch/sequence.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace kadoka::shogi::diffusearch {

namespace {

/*
{
  "責務": { "same_move": "2 つの着手が出発・到達・打つ駒・成りで一致するかを返す" },
  "引数": { "lhs": "一方の着手", "rhs": "もう一方の着手" },
  "戻り値": { "same": "一致すれば true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "contains_move": "着手の一覧に指定の着手があるかを返す" },
  "引数": { "moves": "着手の一覧", "move": "探す着手" },
  "戻り値": { "found": "あれば true" }
}
*/
bool contains_move(const std::vector<Move>& moves, const Move& move) {
    return std::any_of(moves.begin(), moves.end(), [&](const Move& candidate) { return same_move(candidate, move); });
}

/*
{
  "責務": { "classify_illegal_move": "基本規則は満たすが合法手に無い着手の不整合の種類を決める" },
  "処理": [
    "着手後に自玉が王手に晒されていれば王手放置とする",
    "それ以外は、Core の合法判定が pseudo-legal から除く理由（王手放置と打ち歩詰め）の残りなので打ち歩詰めとする（legal.cpp の generate_legal_moves を参照）"
  ],
  "引数": { "root": "着手前の局面", "move": "不合法と判定された pseudo-legal な着手" },
  "戻り値": { "failure": "KingInCheck または PawnDropMate" }
}
*/
ReplayFailure classify_illegal_move(const Position& root, const Move& move) {
    const Color mover = root.side_to_move();
    if (is_in_check(root.after_move(move), mover)) {
        return ReplayFailure::KingInCheck;
    }
    return ReplayFailure::PawnDropMate;
}

/*
{
  "責務": { "is_promotion_zone": "段が敵陣（成りが可能な段）かを返す" },
  "引数": { "color": "手番側", "rank": "段（1 から 9）" },
  "戻り値": { "zone": "敵陣なら true" }
}
*/
bool is_promotion_zone(Color color, std::uint8_t rank) {
    return color == Color::Black ? rank <= 3 : rank >= 7;
}

/*
{
  "責務": { "is_promotable_type": "駒の種類が成れる種類かを返す（金・玉・成駒以外）" },
  "引数": { "type": "駒の種類" },
  "戻り値": { "promotable": "成れる種類なら true" }
}
*/
bool is_promotable_type(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::Lance:
    case PieceType::Knight:
    case PieceType::Silver:
    case PieceType::Bishop:
    case PieceType::Rook:
        return true;
    default:
        return false;
    }
}

/*
{
  "責務": { "classify_basic_rule_violation": "合法手に無く、疑似合法手にも無い着手について、基本規則のどの違反かを決める" },
  "処理": [
    "打つ着手は、持駒の有無、行き所のない駒、二歩の順に確かめる",
    "盤上の着手は、出発升が手番側の駒か、成りの条件（成れない駒の成り・成るべき駒の不成）を確かめる",
    "どれにも当たらなければ一般の基本規則違反（空き升・敵駒への打ちなど）とする"
  ],
  "引数": { "root": "着手前の局面", "move": "基本規則に反する着手" },
  "戻り値": { "failure": "個別の不整合の種類" },
  "補足": ["Core の疑似合法手の生成と同じ条件（drop_allowed・mandatory_promotion・can_promote）を用いる。Core の内部関数は使わない"]
}
*/
ReplayFailure classify_basic_rule_violation(const Position& root, const Move& move) {
    const Color mover = root.side_to_move();
    if (move.is_drop()) {
        const PieceType piece = move.drop_piece;
        if (root.hand_count(mover, piece) == 0) {
            return ReplayFailure::DropWithoutPiece;
        }
        const int last = mover == Color::Black ? 1 : 9;
        const int second_last = mover == Color::Black ? 2 : 8;
        const int rank = move.to.rank;
        if ((piece == PieceType::Pawn || piece == PieceType::Lance) && rank == last) {
            return ReplayFailure::DeadRankDrop;
        }
        if (piece == PieceType::Knight && (rank == last || rank == second_last)) {
            return ReplayFailure::DeadRankDrop;
        }
        if (piece == PieceType::Pawn) {
            for (std::uint8_t r = 1; r <= 9; ++r) {
                const Piece& own = root.at(Square{move.to.file, r});
                if (!own.empty() && own.color == mover && own.type == PieceType::Pawn) {
                    return ReplayFailure::NifuPawnDrop;
                }
            }
        }
        return ReplayFailure::NotPseudoLegal;
    }
    const Square from = *move.from;
    const Piece& piece = root.at(from);
    if (piece.empty() || piece.color != mover) {
        return ReplayFailure::NotPseudoLegal;
    }
    const int last = mover == Color::Black ? 1 : 9;
    const int second_last = mover == Color::Black ? 2 : 8;
    const bool must_promote =
        ((piece.type == PieceType::Pawn || piece.type == PieceType::Lance) && move.to.rank == last) ||
        (piece.type == PieceType::Knight && (move.to.rank == last || move.to.rank == second_last));
    const bool can_promote = is_promotable_type(piece.type) &&
                             (is_promotion_zone(mover, from.rank) || is_promotion_zone(mover, move.to.rank));
    if ((move.promote && !can_promote) || (!move.promote && must_promote)) {
        return ReplayFailure::IllegalPromotion;
    }
    return ReplayFailure::NotPseudoLegal;
}

/*
{
  "責務": { "splitmix": "64bit の整数を混ぜて、再現できる擬似乱数の値を作る" },
  "引数": { "state": "更新される状態" },
  "戻り値": { "value": "次の乱数値" }
}
*/
std::uint64_t splitmix(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "is_ended_token": "着手の先頭トークンが終局・空きを表すかを返す" },
  "引数": { "token": "トークン" },
  "戻り値": { "ended": "TERM または PAD なら true" }
}
*/
bool is_ended_token(Token token) {
    return token == kTermToken || token == kPadToken;
}

/*
{
  "責務": { "teacher_pv": "教師の最善手を並べた読み筋を作る（指定した手だけ順位を変えられる）" },
  "引数": { "teacher": "教師", "root": "根局面", "plies": "手数", "alt_reply": "true なら 2 手目（相手の応答）を 2 位にする" },
  "戻り値": { "moves": "読み筋。終局で短くなることがある" }
}
*/
std::vector<Move> teacher_pv(const MoveTeacher& teacher, const Position& root, std::size_t plies, bool alt_reply) {
    std::vector<Move> moves;
    Position current = root;
    for (std::size_t ply = 0; ply < plies; ++ply) {
        if (adjudicate_terminal_position(current).status != TerminalPositionStatus::Ongoing) {
            break;
        }
        const std::size_t want = (alt_reply && ply == 1) ? 2 : 1;
        const std::vector<ScoredMove> ranked = teacher.rank_moves(current, want);
        if (ranked.empty()) {
            break;
        }
        const ScoredMove& chosen = ranked.size() >= want ? ranked[want - 1] : ranked.back();
        moves.push_back(chosen.move);
        current = current.after_move(chosen.move);
    }
    return moves;
}

} // namespace

/*
{
  "責務": { "encode_history": "局面の履歴を、直前の着手と出現回数のトークン列へ符号化する" },
  "引数": { "history": "古い順の局面。末尾が現在局面" },
  "戻り値": { "tokens": "履歴トークン" }
}
*/
HistoryTokens encode_history(std::span<const Position> history) {
    HistoryTokens tokens{};
    if (history.empty()) {
        return tokens;
    }
    const std::size_t repeats = static_cast<std::size_t>(std::count_if(
        history.begin(), history.end(), [&](const Position& p) { return detail::same_position(p, history.back()); }));
    tokens.back() = static_cast<Token>(kCountBase + std::min(repeats, kCountKinds - 1));
    for (std::size_t back = 0; back < kMaxHistoryMoves && back + 1 < history.size(); ++back) {
        const Position& previous = history[history.size() - 2 - back];
        const Position& next = history[history.size() - 1 - back];
        const std::vector<Move> legal = generate_legal_moves(previous);
        const auto found = std::find_if(legal.begin(), legal.end(), [&](const Move& move) {
            return detail::same_position(previous.after_move(move), next);
        });
        if (found == legal.end()) {
            break;
        }
        const std::array<Token, kMoveTokens> encoded = encode_move(*found);
        std::copy(encoded.begin(), encoded.end(), tokens.begin() + static_cast<std::ptrdiff_t>(back * kMoveTokens));
    }
    return tokens;
}

/*
{
  "責務": { "data_source_name": "出典を保存用の固定名にする" },
  "引数": { "source": "出典" },
  "戻り値": { "name": "固定名" }
}
*/
const char* data_source_name(DataSource source) {
    switch (source) {
    case DataSource::ObservedGame:
        return "observed_game";
    case DataSource::TeacherPv:
        return "teacher_pv";
    case DataSource::SelfPlay:
        return "self_play";
    case DataSource::OtherAiGame:
        return "other_ai_game";
    case DataSource::RareMemo:
        return "rare_memo";
    case DataSource::CounterFailure:
        return "counter_failure";
    }
    return "unknown";
}

/*
{
  "責務": { "replay_future": "生成した未来系列を根局面から Core で再生し、不整合を診断する" },
  "引数": { "root": "根局面", "history": "根までの履歴", "future": "未来系列", "layout": "配置" },
  "戻り値": { "replay": "診断結果" },
  "エラー": { "std::invalid_argument": "future の長さが layout と一致しない" }
}
*/
FutureReplay replay_future(const Position& root, std::span<const Position> history, std::span<const Token> future,
                           const FutureLayout& layout) {
    if (future.size() != layout.slot_count()) {
        throw std::invalid_argument("diffusearch future length does not match the layout");
    }
    FutureReplay replay;
    std::vector<Position> path(history.begin(), history.end());
    if (path.empty()) {
        path.push_back(root);
    }
    Position current = root;
    ReplayFailure pending_end = ReplayFailure::None;
    for (std::size_t ply = 0; ply < layout.horizon; ++ply) {
        const std::span<const Token> slice = future.subspan(layout.action_offset(ply), kMoveTokens);
        // 生成側が終局（または空き）を宣言した着手スロットは、不整合ではなく系列の終わりとして扱う
        if (is_ended_token(slice[0])) {
            replay.terminated_by_token = true;
            break;
        }
        const std::optional<Move> decoded = decode_move(slice);
        if (!decoded) {
            replay.failure = ReplayFailure::Malformed;
            replay.failure_ply = ply;
            break;
        }
        // 直前までに終局・千日手が確定しているのに手が続く場合は不整合にする
        if (pending_end != ReplayFailure::None) {
            replay.failure = pending_end;
            replay.failure_ply = ply;
            break;
        }
        const std::vector<Move> legal = generate_legal_moves(current);
        if (!contains_move(legal, *decoded)) {
            replay.failure = contains_move(generate_pseudo_legal_moves(current), *decoded)
                                 ? classify_illegal_move(current, *decoded)
                                 : classify_basic_rule_violation(current, *decoded);
            replay.failure_ply = ply;
            break;
        }
        current = current.after_move(*decoded);
        path.push_back(current);
        replay.moves.push_back(*decoded);
        ++replay.legal_prefix;
        if (adjudicate_terminal_position(current).status != TerminalPositionStatus::Ongoing) {
            pending_end = ReplayFailure::Ended;
        } else if (adjudicate_repetition(path).status != RepetitionStatus::None) {
            pending_end = ReplayFailure::RepetitionDecided;
        }
        // 盤面トークンを持つ構成では、生成盤面と再生盤面の一致を数える
        if (layout.variant != SequenceVariant::ActionOnly && ply + 1 < layout.horizon) {
            const std::array<Token, kStateTokens> expected = encode_state(current);
            const std::span<const Token> generated = future.subspan(layout.state_offset(ply + 1), kStateTokens);
            for (std::size_t index = 0; index < kStateTokens; ++index) {
                ++replay.state_compared;
                if (generated[index] != expected[index]) {
                    ++replay.state_mismatch;
                }
            }
        }
    }
    return replay;
}

/*
{
  "責務": { "build_record_from_moves": "根局面と着手列から、正解の未来系列を持つ学習系列を作る" },
  "引数": { "root": "現在局面", "moves": "着手列", "layout": "配置", "meta": "出典など" },
  "戻り値": { "record": "学習系列" },
  "エラー": { "std::invalid_argument": "着手列が空、または不合法な着手を含む" }
}
*/
SequenceRecord build_record_from_moves(const Position& root, std::span<const Move> moves, const FutureLayout& layout,
                                       const SequenceRecord& meta) {
    if (moves.empty()) {
        throw std::invalid_argument("diffusearch record needs at least one move");
    }
    SequenceRecord record = meta;
    record.root = encode_state(root);
    record.root_move = moves.front();
    record.future.assign(layout.slot_count(), kPadToken);
    const std::size_t used = std::min<std::size_t>(moves.size(), layout.horizon);
    Position current = root;
    for (std::size_t ply = 0; ply < layout.horizon; ++ply) {
        const std::size_t action = layout.action_offset(ply);
        if (ply < used) {
            if (!contains_move(generate_legal_moves(current), moves[ply])) {
                throw std::invalid_argument("diffusearch record has an illegal move");
            }
            const std::array<Token, kMoveTokens> tokens = encode_move(moves[ply]);
            std::copy(tokens.begin(), tokens.end(), record.future.begin() + static_cast<std::ptrdiff_t>(action));
            current = current.after_move(moves[ply]);
        } else {
            // 最初の空き着手スロットを TERM、以降を PAD にする
            const Token fill = ply == used ? kTermToken : kPadToken;
            std::fill_n(record.future.begin() + static_cast<std::ptrdiff_t>(action), kMoveTokens, fill);
        }
        if (layout.variant != SequenceVariant::ActionOnly && ply + 1 < layout.horizon) {
            const std::size_t state = layout.state_offset(ply + 1);
            if (ply < used) {
                const std::array<Token, kStateTokens> tokens = encode_state(current);
                std::copy(tokens.begin(), tokens.end(), record.future.begin() + static_cast<std::ptrdiff_t>(state));
            } else {
                const Token fill = ply == used ? kTermToken : kPadToken;
                std::fill_n(record.future.begin() + static_cast<std::ptrdiff_t>(state), kStateTokens, fill);
            }
        }
    }
    if (layout.has_value_slot()) {
        record.future.back() = quantize_value(meta.teacher_score_cp);
    }
    return record;
}

/*
{
  "責務": { "MaterialTeacher::MaterialTeacher": "探索深さとノード上限を受けて教師を作る" },
  "引数": { "child_depth": "候補手の後の探索深さ", "node_limit": "1 候補あたりのノード上限" },
  "エラー": { "std::invalid_argument": "引数が 1 未満" }
}
*/
MaterialTeacher::MaterialTeacher(int child_depth, std::int64_t node_limit)
    : child_depth_(child_depth), node_limit_(node_limit) {
    if (child_depth_ < 1 || node_limit_ < 1) {
        throw std::invalid_argument("material teacher depth and node limit must be at least 1");
    }
}

/*
{
  "責務": { "MaterialTeacher::rank_moves": "合法手を αβ 評価の高い順に並べて上位を返す" },
  "処理": ["各合法手の後の局面が終局なら詰みの評価値にする", "そうでなければ固定の駒価値の αβ 探索の符号を反転した値にする", "同点は列挙順を保つ安定整列"],
  "引数": { "position": "局面", "max_count": "返す最大数" },
  "戻り値": { "ranked": "降順の候補" }
}
*/
std::vector<ScoredMove> MaterialTeacher::rank_moves(const Position& position, std::size_t max_count) const {
    std::vector<ScoredMove> ranked;
    const alpha_beta::MaterialEvaluator evaluator;
    const alpha_beta::AlphaBetaSearch searcher(evaluator);
    alpha_beta::SearchOptions options;
    options.max_depth = child_depth_;
    options.node_limit = node_limit_;
    for (const Move& move : generate_legal_moves(position)) {
        const Position child = position.after_move(move);
        ScoredMove scored;
        scored.move = move;
        if (adjudicate_terminal_position(child).status != TerminalPositionStatus::Ongoing) {
            scored.score_cp = 30000;
        } else {
            scored.score_cp = -searcher.search(child, options).score;
        }
        ranked.push_back(scored);
    }
    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const ScoredMove& a, const ScoredMove& b) { return a.score_cp > b.score_cp; });
    if (ranked.size() > max_count) {
        ranked.resize(max_count);
    }
    return ranked;
}

/*
{
  "責務": { "MaterialTeacher::id": "教師の識別子を返す" },
  "戻り値": { "id": "material_alpha_beta" }
}
*/
std::string MaterialTeacher::id() const {
    return "material_alpha_beta";
}

/*
{
  "責務": { "MaterialTeacher::budget": "教師の探索予算を文字列で返す" },
  "戻り値": { "budget": "child_depth と node_limit の記録" }
}
*/
std::string MaterialTeacher::budget() const {
    return "child_depth=" + std::to_string(child_depth_) + ";node_limit=" + std::to_string(node_limit_);
}

/*
{
  "責務": { "generate_teacher_dataset": "教師同士の対局から、局面ごとの教師 PV 系列を作る" },
  "引数": { "teacher": "教師", "options": "生成の設定" },
  "戻り値": { "records": "TeacherPv 出典・synthetic 印の系列" },
  "エラー": { "std::invalid_argument": "pick_top が 0" }
}
*/
std::vector<SequenceRecord> generate_teacher_dataset(const MoveTeacher& teacher, const TeacherDatasetOptions& options) {
    if (options.pick_top == 0) {
        throw std::invalid_argument("diffusearch pick_top must be at least 1");
    }
    std::vector<SequenceRecord> records;
    for (std::uint32_t game = 0; game < options.games; ++game) {
        std::uint64_t rng = options.seed * 1000003ULL + game;
        Position position = Position::startpos();
        std::vector<Position> path{position};
        const std::string game_id =
            options.game_prefix + "-" + std::to_string(options.seed) + "-" + std::to_string(game);
        for (std::uint32_t ply = 0; ply < options.plies_per_game; ++ply) {
            if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
                break;
            }
            const std::vector<ScoredMove> ranked = teacher.rank_moves(position, options.pick_top);
            if (ranked.empty()) {
                break;
            }
            SequenceRecord meta;
            meta.game_id = game_id;
            meta.ply = ply;
            meta.history = encode_history(path);
            meta.source = DataSource::TeacherPv;
            meta.teacher_id = teacher.id();
            meta.teacher_budget = teacher.budget();
            meta.synthetic = true;
            meta.teacher_score_cp = ranked.front().score_cp;
            meta.variant_label = "main";
            const std::vector<Move> pv = teacher_pv(teacher, position, options.layout.horizon, false);
            records.push_back(build_record_from_moves(position, pv, options.layout, meta));
            if (options.diversify_reply && options.layout.horizon >= 2) {
                const std::vector<Move> alt = teacher_pv(teacher, position, options.layout.horizon, true);
                if (alt.size() >= 2 && !same_move(alt[1], pv.size() >= 2 ? pv[1] : alt[1])) {
                    meta.variant_label = "alt_reply";
                    records.push_back(build_record_from_moves(position, alt, options.layout, meta));
                }
            }
            // 局面を進める手は上位から seed 付き乱数で選ぶ
            const std::size_t pick = static_cast<std::size_t>(splitmix(rng) % ranked.size());
            position = position.after_move(ranked[pick].move);
            path.push_back(position);
        }
    }
    return records;
}

/*
{
  "責務": { "split_by_game": "対局 ID の hash で系列を学習・検証・保留へ分ける" },
  "引数": { "records": "系列", "validation_percent": "検証の割合", "holdout_percent": "保留の割合", "seed": "seed" },
  "戻り値": { "split": "添字の分割" },
  "エラー": { "std::invalid_argument": "割合の合計が 100 を超える" }
}
*/
DatasetSplit split_by_game(std::span<const SequenceRecord> records, unsigned validation_percent,
                           unsigned holdout_percent, std::uint64_t seed) {
    if (validation_percent + holdout_percent > 100) {
        throw std::invalid_argument("diffusearch split percentages exceed 100");
    }
    DatasetSplit split;
    for (std::size_t index = 0; index < records.size(); ++index) {
        // 対局 ID の FNV-1a と seed を混ぜ、同じ対局は必ず同じ側へ入れる
        std::uint64_t hash = 1469598103934665603ULL;
        for (const char ch : records[index].game_id) {
            hash = (hash ^ static_cast<unsigned char>(ch)) * 1099511628211ULL;
        }
        std::uint64_t state = hash ^ seed;
        const unsigned bucket = static_cast<unsigned>(splitmix(state) % 100);
        if (bucket < holdout_percent) {
            split.holdout.push_back(index);
        } else if (bucket < holdout_percent + validation_percent) {
            split.validation.push_back(index);
        } else {
            split.train.push_back(index);
        }
    }
    return split;
}

/*
{
  "責務": { "splits_share_game": "分割のうち異なる側に同じ対局 ID が現れるかを返す" },
  "引数": { "records": "系列", "split": "分割" },
  "戻り値": { "shared": "漏洩があれば true" }
}
*/
bool splits_share_game(std::span<const SequenceRecord> records, const DatasetSplit& split) {
    const auto ids = [&](const std::vector<std::size_t>& part) {
        std::set<std::string> result;
        for (const std::size_t index : part) {
            result.insert(records[index].game_id);
        }
        return result;
    };
    const std::set<std::string> train = ids(split.train);
    const std::set<std::string> validation = ids(split.validation);
    const std::set<std::string> holdout = ids(split.holdout);
    const auto overlaps = [](const std::set<std::string>& a, const std::set<std::string>& b) {
        return std::any_of(a.begin(), a.end(), [&](const std::string& id) { return b.count(id) != 0; });
    };
    return overlaps(train, validation) || overlaps(train, holdout) || overlaps(validation, holdout);
}

} // namespace kadoka::shogi::diffusearch
