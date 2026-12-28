/* {"責務": "obake_maru の実装。自前の移動知識での候補生成、局所採点、果物の思考による予算消費、再試行除外、発話文の変換を提供する", "依存": ["obake_maru.hpp"]} */

#include "kadoka/obake_maru/obake_maru.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::obake_maru {

namespace {

using shogi::Piece;
using shogi::PieceType;

// 採点1件あたりの予算。仮の値ではなく、予算の単位の定義（#203）。
constexpr int kScoreCost = 1;

// 特徴の寄与の固定値（v1の形）。係数は MaruWeights で調整する（#203）。
constexpr int kKingPressureRadius = 2;
constexpr int kAbundanceThreshold = 3;
constexpr int kAbundanceCap = 9;

// 果物の思考の予算消費（#203 の例に従う）。
constexpr int kAppleCost = 14;
constexpr int kPearCost = 17;
constexpr int kCompareCost = 11;

// 駒種ごとの自前の移動知識。dr は前方を正とした相対の段の差。
struct Offset {
    int df;
    int dr;
};

constexpr std::array<Offset, 1> kPawnSteps{{{0, 1}}};
constexpr std::array<Offset, 2> kKnightSteps{{{-1, 2}, {1, 2}}};
constexpr std::array<Offset, 5> kSilverSteps{{{0, 1}, {-1, 1}, {1, 1}, {-1, -1}, {1, -1}}};
constexpr std::array<Offset, 6> kGoldSteps{{{0, 1}, {-1, 1}, {1, 1}, {-1, 0}, {1, 0}, {0, -1}}};
constexpr std::array<Offset, 8> kKingSteps{{{0, 1}, {-1, 1}, {1, 1}, {-1, 0}, {1, 0}, {0, -1}, {-1, -1}, {1, -1}}};
constexpr std::array<Offset, 4> kOrthogonal{{{0, 1}, {0, -1}, {1, 0}, {-1, 0}}};
constexpr std::array<Offset, 4> kDiagonal{{{1, 1}, {-1, 1}, {1, -1}, {-1, -1}}};
constexpr std::array<Offset, 1> kForward{{{0, 1}}};

// 駒の歩き方。steps は1マス、slides は滑り。promotable は成れる駒か。
struct MovePattern {
    std::span<const Offset> steps{};
    std::span<const Offset> slides{};
    bool promotable = false;
};

/* {"責務": "pattern_of: 駒種の自前の移動知識を返す", "処理": ["1: 駒種ごとに歩き方と成れるかを返す（知らない駒は動かない）"], "引数": {"type": "駒種"}, "戻り値": {"pattern": "移動パターン"}, "副作用": "なし", "エラー": "なし"} */
MovePattern pattern_of(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return {kPawnSteps, {}, true};
    case PieceType::Lance:
        return {{}, kForward, true};
    case PieceType::Knight:
        return {kKnightSteps, {}, true};
    case PieceType::Silver:
        return {kSilverSteps, {}, true};
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return {kGoldSteps, {}, false};
    case PieceType::King:
        return {kKingSteps, {}, false};
    case PieceType::Bishop:
        return {{}, kDiagonal, true};
    case PieceType::Rook:
        return {{}, kOrthogonal, true};
    case PieceType::Horse:
        return {kOrthogonal, kDiagonal, false};
    case PieceType::Dragon:
        return {kDiagonal, kOrthogonal, false};
    case PieceType::None:
        break;
    }
    return {};
}

/* {"責務": "on_board: 段と筋が盤内かを判定する", "処理": ["1: 1..9 の範囲か確かめる"], "引数": {"file": "筋", "rank": "段"}, "戻り値": {"inside": "盤内ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool on_board(int file, int rank) {
    return file >= 1 && file <= 9 && rank >= 1 && rank <= 9;
}

/* {"責務": "make_square: 筋と段から Square を作る", "処理": ["1: 盤内の座標を Square にする"], "引数": {"file": "筋", "rank": "段"}, "戻り値": {"square": "マス"}, "副作用": "なし", "エラー": "盤外なら呼び出し側の誤り（呼び出し前に on_board で確かめる）"} */
Square make_square(int file, int rank) {
    return Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

/* {"責務": "forward_step: 手番の色で前方向の段の増減を返す", "処理": ["1: 先手は段が減る向き、後手は増える向き"], "引数": {"color": "手番の色"}, "戻り値": {"sign": "+1 または -1"}, "副作用": "なし", "エラー": "なし"} */
int forward_step(Color color) {
    return color == Color::Black ? -1 : 1;
}

/* {"責務": "in_promotion_zone: 段が敵陣（成れる段）かを判定する", "処理": ["1: 先手は1〜3段、後手は7〜9段"], "引数": {"color": "手番の色", "rank": "段"}, "戻り値": {"in_zone": "敵陣ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool in_promotion_zone(Color color, int rank) {
    return color == Color::Black ? rank <= 3 : rank >= 7;
}

/* {"責務": "add_move_with_promotion: 移動を候補に加え、成れる場合は成りも加える（不成は常に加える）", "処理": ["1: 不成の候補を加える", "2: 成れる駒で敵陣に出入りするなら成りの候補も加える"], "引数": {"moves": "候補の一覧", "from": "移動元", "to": "移動先", "promotable": "成れる駒か", "side": "手番の色"}, "戻り値": {}, "副作用": "moves に追加する", "エラー": "なし"} */
void add_move_with_promotion(std::vector<Move>& moves, Square from, Square to, bool promotable, Color side) {
    Move plain{};
    plain.from = from;
    plain.to = to;
    moves.push_back(plain);
    if (promotable && (in_promotion_zone(side, from.rank) || in_promotion_zone(side, to.rank))) {
        Move promoted = plain;
        promoted.promote = true;
        moves.push_back(promoted);
    }
}

/* {"責務": "splitmix64: seed から安定した疑似乱数の元を作る", "処理": ["1: 64ビットの混合関数を適用する"], "引数": {"x": "入力"}, "戻り値": {"mixed": "混合した値"}, "副作用": "なし", "エラー": "なし"} */
std::uint64_t mix(std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

/* {"責務": "intuition_noise: 候補ごとの seed 由来の揺らぎを返す", "処理": ["1: seed・手数・候補の順番から混合値を作る", "2: 振幅の範囲に収める"], "引数": {"seed": "乱数seed", "ply": "手数", "index": "候補の生成順", "amplitude": "最大絶対値"}, "戻り値": {"noise": "揺らぎ（-amplitude 以上 amplitude 以下）"}, "副作用": "なし", "エラー": "なし"} */
int intuition_noise(std::uint64_t seed, std::uint32_t ply, std::size_t index, int amplitude) {
    if (amplitude <= 0) {
        return 0;
    }
    const std::uint64_t span = static_cast<std::uint64_t>(amplitude) * 2 + 1;
    const std::uint64_t value = mix(seed ^ mix(static_cast<std::uint64_t>(ply) * 1000003ULL + index));
    return static_cast<int>(value % span) - amplitude;
}

/* {"責務": "count_adjacent_enemies: マスの周囲8マスにある敵の駒数を数える", "処理": ["1: 盤内の隣接8マスを調べ、敵の駒を数える"], "引数": {"position": "局面", "square_file": "筋", "square_rank": "段", "enemy": "敵の色"}, "戻り値": {"count": "敵の駒数"}, "副作用": "なし", "エラー": "なし"} */
int count_adjacent_enemies(const Position& position, int square_file, int square_rank, Color enemy) {
    int count = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = square_file + df;
            const int rank = square_rank + dr;
            if (!on_board(file, rank)) {
                continue;
            }
            const Piece& piece = position.at(make_square(file, rank));
            if (!piece.empty() && piece.color == enemy) {
                ++count;
            }
        }
    }
    return count;
}

/* {"責務": "find_enemy_king: 敵玉の位置を探す", "処理": ["1: 盤上の敵の玉を探す"], "引数": {"position": "局面", "enemy": "敵の色"}, "戻り値": {"king": "敵玉の位置（無ければ空）"}, "副作用": "なし", "エラー": "なし"} */
std::optional<Square> find_enemy_king(const Position& position, Color enemy) {
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const Square square = make_square(file, rank);
            const Piece& piece = position.at(square);
            if (piece.type == PieceType::King && piece.color == enemy) {
                return square;
            }
        }
    }
    return std::nullopt;
}

// 持ち駒として扱える駒種（盤上の表記で持ち駒にある7種）。
constexpr std::array<PieceType, 7> kHandTypes{{
    PieceType::Pawn,
    PieceType::Lance,
    PieceType::Knight,
    PieceType::Silver,
    PieceType::Gold,
    PieceType::Bishop,
    PieceType::Rook,
}};

/* {"責務": "is_hand_type: 駒種が持ち駒になり得るかを判定する", "処理": ["1: 持ち駒の7種に含まれるか調べる"], "引数": {"type": "駒種"}, "戻り値": {"hand": "持ち駒になり得ればtrue"}, "副作用": "なし", "エラー": "なし"} */
bool is_hand_type(PieceType type) {
    return std::find(kHandTypes.begin(), kHandTypes.end(), type) != kHandTypes.end();
}

/* {"責務": "own_count: 手番側の駒種の見えている数（盤上と持ち駒）を数える", "処理": ["1: 盤上の自駒の同種を数える", "2: 持ち駒の数を足す（持ち駒にない駒種は0）"], "引数": {"position": "局面", "type": "駒種（持ち駒の種類は盤上の表記と同じ）"}, "戻り値": {"count": "見えている数"}, "副作用": "なし", "エラー": "なし"} */
int own_count(const Position& position, PieceType type) {
    const Color side = position.side_to_move();
    int count = 0;
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const Piece& piece = position.at(make_square(file, rank));
            if (piece.type == type && piece.color == side) {
                ++count;
            }
        }
    }
    if (is_hand_type(type)) {
        count += static_cast<int>(position.hand_count(side, type));
    }
    return count;
}

/* {"責務": "fruit_cost: 果物の思考の予算を返す", "処理": ["1: 種類ごとの固定値を返す"], "引数": {"kind": "果物の思考の種類"}, "戻り値": {"cost": "予算"}, "副作用": "なし", "エラー": "なし"} */
int fruit_cost(ThoughtKind kind) {
    switch (kind) {
    case ThoughtKind::Apple:
        return kAppleCost;
    case ThoughtKind::Pear:
        return kPearCost;
    case ThoughtKind::Compare:
        return kCompareCost;
    }
    return 0;
}

/* {"責務": "score_candidate: 1候補の局所特徴を計算し、寄与の一覧と合計を返す", "処理": ["1: 取る・成る・前進・隣接・取られそう・玉への圧力・見えている数を特徴にする", "2: seed 由来の揺らぎを加える", "3: 寄与の合計を返す"], "引数": {"position": "局面", "move": "候補手", "index": "生成順の添字", "config": "設定", "enemy_king": "敵玉の位置（無ければ空）"}, "戻り値": {"features": "寄与の一覧", "total": "合計"}, "副作用": "なし", "エラー": "なし"} */
std::pair<std::vector<FeatureContribution>, int> score_candidate(const Position& position, const Move& move,
                                                                 std::size_t index, const MaruConfig& config,
                                                                 std::optional<Square> enemy_king) {
    const Color side = position.side_to_move();
    const Color enemy = shogi::opposite(side);
    const MaruWeights& weights = config.weights;
    const Piece& target = position.at(move.to);
    const bool capture = !target.empty();
    const bool drop = move.is_drop();

    PieceType moved_type = move.drop_piece;
    if (!drop) {
        moved_type = position.at(*move.from).type;
    }

    std::vector<FeatureContribution> features;
    features.push_back({FeatureKind::CaptureBonus, capture ? weights.capture : 0});
    features.push_back({FeatureKind::PromotionBonus, move.promote ? weights.promotion : 0});

    int progress = 0;
    if (!drop) {
        progress = (side == Color::Black) ? static_cast<int>(move.from->rank) - static_cast<int>(move.to.rank)
                                          : static_cast<int>(move.to.rank) - static_cast<int>(move.from->rank);
    }
    features.push_back({FeatureKind::ForwardBonus, progress > 0 ? weights.forward : 0});

    const int adjacent = count_adjacent_enemies(position, move.to.file, move.to.rank, enemy);
    features.push_back({FeatureKind::AttackBonus, adjacent > 0 ? weights.attack : 0});
    features.push_back({FeatureKind::SelfLossPenalty, (adjacent > 0 && !capture) ? weights.self_loss : 0});

    int pressure = 0;
    if (enemy_king && moved_type != PieceType::King) {
        const int distance = std::max(std::abs(static_cast<int>(move.to.file) - static_cast<int>(enemy_king->file)),
                                      std::abs(static_cast<int>(move.to.rank) - static_cast<int>(enemy_king->rank)));
        if (distance <= kKingPressureRadius) {
            pressure = weights.king_pressure;
        }
    }
    features.push_back({FeatureKind::KingPressureBonus, pressure});

    // 駒種の価値ではなく、見えている数だけで喜ぶ（希少性は駒価値ではない）。
    const int count = own_count(position, moved_type);
    int abundance = 0;
    int scarcity = 0;
    if (count >= kAbundanceThreshold) {
        abundance = weights.abundance_step * std::min(count, kAbundanceCap);
    } else if (count == 1) {
        scarcity = weights.scarcity;
    }
    features.push_back({FeatureKind::AbundanceBias, abundance});
    features.push_back({FeatureKind::ScarcityBias, scarcity});
    features.push_back(
        {FeatureKind::MaruIntuition, intuition_noise(config.seed, position.ply(), index, config.noise_amplitude)});

    int total = 0;
    for (const FeatureContribution& feature : features) {
        total += feature.value;
    }
    return {features, total};
}

/* {"責務": "dominant_feature: 寄与の絶対値が最大の特徴を選ぶ（同点は一覧の先）", "処理": ["1: 寄与が0でない特徴の中で絶対値が最大のものを選ぶ"], "引数": {"features": "寄与の一覧"}, "戻り値": {"kind": "最大寄与の特徴（無ければ空）"}, "副作用": "なし", "エラー": "なし"} */
std::optional<FeatureKind> dominant_feature(const std::vector<FeatureContribution>& features) {
    std::optional<FeatureKind> best;
    int best_abs = 0;
    for (const FeatureContribution& feature : features) {
        const int magnitude = std::abs(feature.value);
        if (magnitude > best_abs) {
            best_abs = magnitude;
            best = feature.kind;
        }
    }
    return best;
}

} // namespace

/* {"責務": "generate_candidates の実装: 自駒の移動と持ち駒の打ちを、まるの移動知識だけで作る", "処理": ["1: 段→筋の順に自駒を見る", "2: 歩き方と滑り方で移動先を作る（自駒の上は除く）", "3: 成りの候補を加える", "4: 持ち駒は空きマスへ打つ候補を作る"], "引数": {"position": "観測局面"}, "戻り値": {"moves": "生成順の候補"}, "副作用": "なし", "エラー": "なし"} */
std::vector<Move> generate_candidates(const Position& position) {
    const Color side = position.side_to_move();
    std::vector<Move> moves;

    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const Square from = make_square(file, rank);
            const Piece& piece = position.at(from);
            if (piece.empty() || piece.color != side) {
                continue;
            }
            const MovePattern pattern = pattern_of(piece.type);
            const int sign = forward_step(side);

            for (const Offset& step : pattern.steps) {
                const int to_file = file + step.df;
                const int to_rank = rank + sign * step.dr;
                if (!on_board(to_file, to_rank)) {
                    continue;
                }
                const Square to = make_square(to_file, to_rank);
                const Piece& target = position.at(to);
                if (!target.empty() && target.color == side) {
                    continue;
                }
                add_move_with_promotion(moves, from, to, pattern.promotable, side);
            }

            for (const Offset& slide : pattern.slides) {
                for (int distance = 1; distance <= 8; ++distance) {
                    const int to_file = file + slide.df * distance;
                    const int to_rank = rank + sign * slide.dr * distance;
                    if (!on_board(to_file, to_rank)) {
                        break;
                    }
                    const Square to = make_square(to_file, to_rank);
                    const Piece& target = position.at(to);
                    if (!target.empty() && target.color == side) {
                        break;
                    }
                    add_move_with_promotion(moves, from, to, pattern.promotable, side);
                    if (!target.empty()) {
                        break;
                    }
                }
            }
        }
    }

    for (const PieceType type : kHandTypes) {
        if (position.hand_count(side, type) == 0) {
            continue;
        }
        for (int rank = 1; rank <= 9; ++rank) {
            for (int file = 1; file <= 9; ++file) {
                const Square to = make_square(file, rank);
                if (!position.at(to).empty()) {
                    continue;
                }
                Move drop{};
                drop.to = to;
                drop.drop_piece = type;
                moves.push_back(drop);
            }
        }
    }
    return moves;
}

/* {"責務": "MaruRetryState::record_rejection の実装: 局面が変わっていれば記録を空にして候補を追加する", "処理": ["1: 局面の SFEN が記録中と違えば記録を空にする", "2: 候補を追加する"], "引数": {"position": "拒否された局面", "move": "拒否された候補"}, "戻り値": {}, "副作用": "内部の記録を変更する", "エラー": "なし"} */
void MaruRetryState::record_rejection(const Position& position, const Move& move) {
    const std::string key = position.to_sfen();
    if (key != key_) {
        key_ = key;
        rejected_.clear();
    }
    rejected_.push_back(move);
}

/* {"責務": "MaruRetryState::is_rejected の実装: 同じ局面で同じ候補が拒否済みかを比べる", "処理": ["1: 局面の SFEN を比べる", "2: 候補の移動元・移動先・打つ駒・成りを比べる"], "引数": {"position": "判定する局面", "move": "判定する候補"}, "戻り値": {"rejected": "拒否済みならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool MaruRetryState::is_rejected(const Position& position, const Move& move) const {
    if (rejected_.empty() || position.to_sfen() != key_) {
        return false;
    }
    return std::any_of(rejected_.begin(), rejected_.end(), [&move](const Move& other) {
        return other.from == move.from && other.to == move.to && other.drop_piece == move.drop_piece &&
               other.promote == move.promote;
    });
}

/* {"責務": "MaruRetryState::clear の実装: 記録を破棄する", "処理": ["1: 局面と拒否候補を空にする"], "引数": {}, "戻り値": {}, "副作用": "内部の記録を破棄する", "エラー": "なし"} */
void MaruRetryState::clear() {
    key_.clear();
    rejected_.clear();
}

/* {"責務": "MaruRetryState::rejected_count の実装: 拒否候補の数を返す", "処理": ["1: 一覧の大きさを返す"], "引数": {}, "戻り値": {"count": "拒否候補の数"}, "副作用": "なし", "エラー": "なし"} */
std::size_t MaruRetryState::rejected_count() const noexcept {
    return rejected_.size();
}

/* {"責務": "MaruEngine のコンストラクタ: 設定を検査して保持する", "処理": ["1: 予算・確率・揺らぎの範囲を確かめる", "2: 設定を保持する"], "引数": {"config": "まるの設定"}, "戻り値": {}, "副作用": "なし", "エラー": "範囲外なら std::invalid_argument"} */
MaruEngine::MaruEngine(MaruConfig config) : config_(config) {
    if (config_.thought_budget < 0) {
        throw std::invalid_argument("thought_budget must be non-negative");
    }
    if (config_.distraction_percent < 0 || config_.distraction_percent > 100) {
        throw std::invalid_argument("distraction_percent must be in [0, 100]");
    }
    if (config_.noise_amplitude < 0) {
        throw std::invalid_argument("noise_amplitude must be non-negative");
    }
}

/* {"責務": "MaruEngine::name の実装: 版付きの名前を返す", "処理": ["1: 版の文字列を返す"], "引数": {}, "戻り値": {"name": "版付きの名前"}, "副作用": "なし", "エラー": "なし"} */
std::string MaruEngine::name() const {
    return std::string(kAlgorithmVersion);
}

/* {"責務": "MaruEngine::search の実装: decide の結果を SearchResult にする", "処理": ["1: decide を呼ぶ", "2: 選んだ手を best_move にする。無ければ投了", "3: 理由と状態を info に入れる"], "引数": {"position": "観測局面", "limits": "探索の制限"}, "戻り値": {"result": "探索結果"}, "副作用": "last_trace_ を更新する", "エラー": "なし"} */
SearchResult MaruEngine::search(const Position& position, const SearchLimits& limits) {
    last_trace_ = decide(position, limits);
    last_key_ = position.to_sfen();

    SearchResult result{};
    std::uint64_t evaluated = 0;
    for (const CandidateTrace& candidate : last_trace_.candidates) {
        evaluated += candidate.evaluated ? 1 : 0;
    }
    result.nodes = evaluated;
    result.depth = 0;

    const std::string_view status = last_trace_.status == DecisionStatus::Complete  ? "complete"
                                    : last_trace_.status == DecisionStatus::Partial ? "partial"
                                                                                    : "no_candidate";
    const std::string_view reason = last_trace_.fallback   ? "fallback"
                                    : last_trace_.dominant ? feature_name(*last_trace_.dominant)
                                                           : "none";
    result.info = std::string(kAlgorithmVersion) + " status=" + std::string(status) + " reason=" + std::string(reason);

    if (last_trace_.selected_move) {
        result.best_move = *last_trace_.selected_move;
        result.action = shogi::EngineAction::Move;
        for (const CandidateTrace& candidate : last_trace_.candidates) {
            if (candidate.selected) {
                result.score_cp = candidate.total;
            }
        }
    } else {
        // 候補が1つも無い（駒も持ち駒も無い）ときだけ投了する。違法手の拒否では投了しない。
        result.action = shogi::EngineAction::Resign;
    }
    return result;
}

/* {"責務": "MaruEngine::decide の実装: 候補生成、拒否済みの印付け、果物の思考、予算内の採点、選択を行う", "処理": ["1: 候補を生成し、拒否済みに印を付ける", "2: 候補が無ければ NoCandidate を返す", "3: 全候補が拒否済みなら除外をリセットする", "4: seed で果物の思考を発火させ、予算を消費する（100%なら3種すべて）", "5: 残りの予算で未除外の候補を生成順に採点する", "6: 最大の合計を選ぶ。採点が1件も無ければ先頭の未除外候補をフォールバックとして選ぶ"], "引数": {"position": "観測局面", "limits": "探索の制限（node_limit は予算の上限）"}, "戻り値": {"trace": "決定の全記録"}, "副作用": "retry_ を除外リセットする場合がある", "エラー": "なし"} */
MaruTrace MaruEngine::decide(const Position& position, const SearchLimits& limits) {
    MaruTrace trace{};

    int budget = config_.thought_budget;
    if (limits.node_limit) {
        const auto cap = static_cast<std::uint64_t>(budget);
        if (*limits.node_limit < cap) {
            budget = static_cast<int>(*limits.node_limit);
        }
    }
    trace.budget_initial = budget;

    const std::vector<Move> moves = generate_candidates(position);
    for (const Move& move : moves) {
        CandidateTrace candidate{};
        candidate.move = move;
        candidate.excluded_by_retry = retry_.is_rejected(position, move);
        trace.candidates.push_back(candidate);
    }
    if (moves.empty()) {
        trace.status = DecisionStatus::NoCandidate;
        trace.budget_remaining = budget;
        return trace;
    }

    const bool all_excluded = std::all_of(trace.candidates.begin(), trace.candidates.end(),
                                          [](const CandidateTrace& candidate) { return candidate.excluded_by_retry; });
    if (all_excluded) {
        // 全候補が拒否済みなら、決定サイクルを開き直す。無限反復の上限は Runtime 側の安全上限が担う。
        retry_.clear();
        for (CandidateTrace& candidate : trace.candidates) {
            candidate.excluded_by_retry = false;
        }
        trace.retry_cycle_restarted = true;
    }

    // 果物の思考。seed と手数で発火を決め、発火したら3種を順に行う。予算が足りなければ途中で止まる。
    if (config_.distraction_enabled && config_.distraction_percent > 0) {
        const std::uint64_t draw = mix(config_.seed ^ mix(static_cast<std::uint64_t>(position.ply()) + 0xF12ULL)) % 100;
        if (static_cast<int>(draw) < config_.distraction_percent) {
            for (const ThoughtKind kind : {ThoughtKind::Apple, ThoughtKind::Pear, ThoughtKind::Compare}) {
                const int spent = std::min(fruit_cost(kind), budget);
                trace.thoughts.push_back(ThoughtRecord{kind, spent});
                budget -= spent;
            }
        }
    }

    const auto started = std::chrono::steady_clock::now();
    bool complete = true;
    std::optional<std::size_t> best;
    const std::optional<Square> enemy_king = find_enemy_king(position, shogi::opposite(position.side_to_move()));
    for (std::size_t index = 0; index < trace.candidates.size(); ++index) {
        CandidateTrace& candidate = trace.candidates[index];
        if (candidate.excluded_by_retry) {
            continue;
        }
        if (budget < kScoreCost) {
            complete = false;
            break;
        }
        // 時間制限は上限の確認としてだけ使う。超えた時だけ決定は時刻に依存する。
        if (limits.time_limit && std::chrono::steady_clock::now() - started >= *limits.time_limit) {
            trace.time_limit_hit = true;
            complete = false;
            break;
        }
        budget -= kScoreCost;
        auto [features, total] = score_candidate(position, candidate.move, index, config_, enemy_king);
        candidate.features = std::move(features);
        candidate.total = total;
        candidate.evaluated = true;
        candidate.reason = dominant_feature(candidate.features);
        if (!best || total > trace.candidates[*best].total) {
            best = index;
        }
    }
    trace.budget_remaining = budget;
    trace.status = complete ? DecisionStatus::Complete : DecisionStatus::Partial;

    if (best) {
        trace.candidates[*best].selected = true;
        trace.selected_move = trace.candidates[*best].move;
        trace.dominant = trace.candidates[*best].reason;
        return trace;
    }

    // 採点できなかった時は、除外されていない先頭の候補をフォールバックとして選ぶ。
    for (std::size_t index = 0; index < trace.candidates.size(); ++index) {
        if (!trace.candidates[index].excluded_by_retry) {
            trace.candidates[index].selected = true;
            trace.selected_move = trace.candidates[index].move;
            trace.fallback = true;
            trace.status = DecisionStatus::Partial;
            break;
        }
    }
    return trace;
}

/* {"責務": "MaruEngine::report_rejection の実装: 拒否された候補を再試行記録に入れる", "処理": ["1: retry_ に記録する"], "引数": {"position": "拒否された局面", "move": "拒否された候補"}, "戻り値": {}, "副作用": "retry_ と last_trace_ を変更する", "エラー": "なし"} */
void MaruEngine::report_rejection(const Position& position, const Move& move) {
    retry_.record_rejection(position, move);
    mark_submission(position, move, SubmissionStatus::Illegal);
}

/* {"責務": "MaruEngine::report_acceptance の実装: 受理を直前の記録へ残す", "処理": ["1: mark_submission に Accepted を渡す"], "引数": {"position": "提出した局面", "move": "受理された候補"}, "戻り値": {}, "副作用": "last_trace_ を変更する", "エラー": "なし"} */
void MaruEngine::report_acceptance(const Position& position, const Move& move) {
    mark_submission(position, move, SubmissionStatus::Accepted);
}

/* {"責務": "MaruEngine::mark_submission の実装: 同じ局面の記録の候補に結果を付ける", "処理": ["1: 局面の SFEN が違えば何もしない", "2: 同じ指し手の候補を更新する"], "引数": {"position": "提出した局面", "move": "提出した候補", "status": "提出結果"}, "戻り値": {}, "副作用": "last_trace_ を変更する", "エラー": "なし"} */
void MaruEngine::mark_submission(const Position& position, const Move& move, SubmissionStatus status) {
    if (last_key_.empty() || position.to_sfen() != last_key_) {
        return;
    }
    for (CandidateTrace& candidate : last_trace_.candidates) {
        const Move& other = candidate.move;
        if (other.from == move.from && other.to == move.to && other.drop_piece == move.drop_piece &&
            other.promote == move.promote) {
            candidate.submission = status;
        }
    }
}

/* {"責務": "MaruEngine::last_trace の実装: 直前の決定の記録を返す", "処理": ["1: last_trace_ を返す"], "引数": {}, "戻り値": {"trace": "直前の決定の記録"}, "副作用": "なし", "エラー": "なし"} */
const MaruTrace& MaruEngine::last_trace() const noexcept {
    return last_trace_;
}

/* {"責務": "own_piece_taken_event の実装: 移動先の駒が手番側の駒なら取られた出来事を返す", "処理": ["1: 打つ手は取らない", "2: 移動先の駒の色が maru_color なら OwnPieceTaken を返す"], "引数": {"before": "相手が指す前の局面", "opponent_move": "相手の指し手", "maru_color": "まるの色"}, "戻り値": {"event": "取られた時だけ値を持つ"}, "副作用": "なし", "エラー": "なし"} */
std::optional<CharacterEvent> own_piece_taken_event(const Position& before, const Move& opponent_move,
                                                    Color maru_color) {
    if (opponent_move.is_drop()) {
        return std::nullopt;
    }
    const Piece& target = before.at(opponent_move.to);
    if (!target.empty() && target.color == maru_color) {
        return CharacterEvent::OwnPieceTaken;
    }
    return std::nullopt;
}

/* {"責務": "character_line の実装: 出来事の発話文を返す", "処理": ["1: 発話が無効なら空", "2: 出来事ごとの文言を返す"], "引数": {"event": "出来事", "presentation_enabled": "発話を出すか"}, "戻り値": {"line": "発話文"}, "副作用": "なし", "エラー": "なし"} */
std::optional<std::string_view> character_line(CharacterEvent event, bool presentation_enabled) {
    if (!presentation_enabled) {
        return std::nullopt;
    }
    switch (event) {
    case CharacterEvent::Win:
        return std::string_view("勝ったのだ！まるつよいのだ！");
    case CharacterEvent::Loss:
        return std::string_view("負けたのだ！しょんぼりなのだ...");
    case CharacterEvent::OwnPieceTaken:
        return std::string_view("ひどいのだ！");
    }
    return std::nullopt;
}

/* {"責務": "phrase_for: 理由コードに対応する文言を対応表から選ぶ", "処理": ["1: 理由が無ければ other を返す", "2: 特徴ごとの欄を返す（前進などは other）"], "引数": {"reason": "理由コード", "phrases": "対応表"}, "戻り値": {"phrase": "対応表の中の文言"}, "副作用": "なし", "エラー": "なし"} */
namespace {
const std::string& phrase_for(std::optional<FeatureKind> reason, const MaruPhrases& phrases) {
    if (!reason) {
        return phrases.other;
    }
    switch (*reason) {
    case FeatureKind::CaptureBonus:
        return phrases.capture;
    case FeatureKind::PromotionBonus:
        return phrases.promotion;
    case FeatureKind::AttackBonus:
    case FeatureKind::MaruIntuition:
        return phrases.attack;
    case FeatureKind::SelfLossPenalty:
        return phrases.self_loss;
    case FeatureKind::KingPressureBonus:
        return phrases.king_pressure;
    case FeatureKind::AbundanceBias:
        return phrases.abundance;
    case FeatureKind::ScarcityBias:
        return phrases.scarcity;
    case FeatureKind::ForwardBonus:
        break;
    }
    return phrases.other;
}
} // namespace

/* {"責務": "reason_line の実装: 既定の対応表から理由コードの発話文を返す", "処理": ["1: 発話が無効なら空", "2: 既定の対応表を引く"], "引数": {"reason": "最大寄与の特徴", "presentation_enabled": "発話を出すか"}, "戻り値": {"line": "発話文"}, "副作用": "なし", "エラー": "なし"} */
std::optional<std::string_view> reason_line(std::optional<FeatureKind> reason, bool presentation_enabled) {
    if (!presentation_enabled) {
        return std::nullopt;
    }
    static const MaruPhrases defaults{};
    return std::string_view(phrase_for(reason, defaults));
}

/* {"責務": "thought_name の実装: 果物の思考の固定名を返す", "処理": ["1: 種類ごとの名前を返す"], "引数": {"kind": "果物の思考の種類"}, "戻り値": {"name": "安定した名前"}, "副作用": "なし", "エラー": "なし"} */
std::string_view thought_name(ThoughtKind kind) {
    switch (kind) {
    case ThoughtKind::Apple:
        return "fruit.apple";
    case ThoughtKind::Pear:
        return "fruit.pear";
    case ThoughtKind::Compare:
        return "fruit.compare";
    }
    return "fruit.unknown";
}

/* {"責務": "present_decision の実装: 記録を読むだけで発話文の列を作る", "処理": ["1: 無効なら空", "2: 消費があった果物の思考を文言にする", "3: 選んだ手があれば理由の文言を加える"], "引数": {"trace": "決定の記録", "phrases": "対応表", "presentation_enabled": "発話を出すか"}, "戻り値": {"lines": "発話文の列"}, "副作用": "なし", "エラー": "なし"} */
std::vector<std::string> present_decision(const MaruTrace& trace, const MaruPhrases& phrases,
                                          bool presentation_enabled) {
    std::vector<std::string> lines;
    if (!presentation_enabled) {
        return lines;
    }
    for (const ThoughtRecord& thought : trace.thoughts) {
        if (thought.consumed <= 0) {
            continue;
        }
        lines.push_back(thought.kind == ThoughtKind::Apple  ? phrases.apple
                        : thought.kind == ThoughtKind::Pear ? phrases.pear
                                                            : phrases.compare);
    }
    if (trace.selected_move) {
        lines.push_back(phrase_for(trace.dominant, phrases));
    }
    return lines;
}

/* {"責務": "game_end_event の実装: 勝者から勝敗の出来事を作る", "処理": ["1: 勝者が無ければ空", "2: まるの色と比べる"], "引数": {"winner": "勝者の色", "maru_color": "まるの色"}, "戻り値": {"event": "Win・Loss・空"}, "副作用": "なし", "エラー": "なし"} */
std::optional<CharacterEvent> game_end_event(std::optional<Color> winner, Color maru_color) {
    if (!winner) {
        return std::nullopt;
    }
    return *winner == maru_color ? CharacterEvent::Win : CharacterEvent::Loss;
}

/* {"責務": "replay_character_events の実装: 手を順に進めながら出来事を hook へ渡す", "処理": ["1: hook が空なら終える", "2: 相手の手で自駒の損失を判定して渡し、局面を進める", "3: 勝敗の出来事を渡す"], "引数": {"initial": "開始局面", "accepted_moves": "受理された手", "winner": "勝者", "maru_color": "まるの色", "hook": "受け口"}, "戻り値": {}, "副作用": "hook を呼ぶ", "エラー": "適用できない手は after_move の例外"} */
void replay_character_events(const Position& initial, const std::vector<Move>& accepted_moves,
                             std::optional<Color> winner, Color maru_color, const CharacterHook& hook) {
    if (!hook) {
        return;
    }
    Position position = initial;
    for (const Move& move : accepted_moves) {
        if (position.side_to_move() != maru_color) {
            if (const auto event = own_piece_taken_event(position, move, maru_color)) {
                hook(*event);
            }
        }
        position = position.after_move(move);
    }
    if (const auto event = game_end_event(winner, maru_color)) {
        hook(*event);
    }
}

/* {"責務": "feature_name の実装: 特徴の安定した名前を返す", "処理": ["1: 特徴ごとの固定名を返す"], "引数": {"kind": "特徴の種類"}, "戻り値": {"name": "安定した名前"}, "副作用": "なし", "エラー": "なし"} */
std::string_view feature_name(FeatureKind kind) {
    switch (kind) {
    case FeatureKind::CaptureBonus:
        return "capture_bonus";
    case FeatureKind::PromotionBonus:
        return "promotion_bonus";
    case FeatureKind::ForwardBonus:
        return "forward_bonus";
    case FeatureKind::AttackBonus:
        return "attack_bonus";
    case FeatureKind::SelfLossPenalty:
        return "self_loss_penalty";
    case FeatureKind::KingPressureBonus:
        return "king_pressure_bonus";
    case FeatureKind::AbundanceBias:
        return "abundance_bias";
    case FeatureKind::ScarcityBias:
        return "scarcity_bias";
    case FeatureKind::MaruIntuition:
        return "maru_intuition";
    }
    return "unknown";
}

/* {"責務": "config_hash の実装: 設定の全フィールドから FNV-1a の64ビット値を作る", "処理": ["1: 固定順に数値を文字列へ連結する", "2: FNV-1a を適用して16進数にする"], "引数": {"config": "設定"}, "戻り値": {"hash": "16進数の文字列"}, "副作用": "なし", "エラー": "なし"} */
std::string config_hash(const MaruConfig& config) {
    const std::string text =
        std::string(kAlgorithmVersion) + "|" + std::to_string(config.seed) + "|" +
        std::to_string(config.thought_budget) + "|" + (config.distraction_enabled ? "1" : "0") + "|" +
        std::to_string(config.distraction_percent) + "|" + std::to_string(config.noise_amplitude) + "|" +
        std::to_string(config.weights.capture) + "|" + std::to_string(config.weights.promotion) + "|" +
        std::to_string(config.weights.forward) + "|" + std::to_string(config.weights.attack) + "|" +
        std::to_string(config.weights.self_loss) + "|" + std::to_string(config.weights.king_pressure) + "|" +
        std::to_string(config.weights.abundance_step) + "|" + std::to_string(config.weights.scarcity);
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const unsigned char ch : text) {
        hash ^= ch;
        hash *= 0x100000001b3ULL;
    }
    char buffer[17];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(hash));
    return std::string(buffer);
}

} // namespace kadoka::obake_maru
