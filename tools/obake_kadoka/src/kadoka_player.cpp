#include "kadoka/obake_kadoka/kadoka_player.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::obake_kadoka {

namespace {

// 理由コードの文字列（Thought Trace と表示変換の安定した識別子）
constexpr const char* kReasonSelectedHere = "selected_here";
constexpr const char* kReasonCanCapture = "can_capture";
constexpr const char* kReasonManyPlaces = "many_places";
constexpr const char* kReasonLegalFallback = "legal_fallback";
constexpr const char* kReasonNoCandidate = "no_candidate";
constexpr const char* kReasonRetryExhausted = "retry_exhausted";

// 気散らし率の上限（0 から 1 の範囲）と、気散らしの理由コード。設定の値は手で決め、league の結果で自動的には変えない
constexpr double kDistractionRateMax = 1.0;
constexpr const char* kDistractionCodes[] = {"mikan", "window", "sound"};
constexpr std::size_t kDistractionCodeCount = 3;

// 気散らし専用の乱数列を手の選択の列と分けるための seed の混ぜ物（#216 の仮の値ではなく固定の定数）
constexpr std::uint64_t kDistractionSeedSalt = 0x9E3779B97F4A7C15ULL;

// {
//   責務: [Dir: 駒の粗い移動方向 1 本を表す（黒から見た向き。dr が負なら前）]
//   フィールド: [
//     df: 筋の増分,
//     dr: 段の増分,
//     slide: 飛び駒として止まるまで進むか
//   ]
// }
struct Dir {
    int df;
    int dr;
    bool slide;
};

// {
//   責務: [directions_for: 駒種ごとの粗い移動方向の表を返す]
//   引数: [
//     type: 駒種
//   ]
//   戻り値: [
//     黒から見た移動方向の列
//   ]
//   副作用: なし
//   エラー: なし
// }
std::vector<Dir> directions_for(PieceType type) {
    // 金の動き（成駒の共通形）
    const std::vector<Dir> gold{{0, -1, false}, {-1, -1, false}, {1, -1, false},
                                {-1, 0, false}, {1, 0, false},   {0, 1, false}};
    const std::vector<Dir> silver{{0, -1, false}, {-1, -1, false}, {1, -1, false}, {-1, 1, false}, {1, 1, false}};
    const std::vector<Dir> diagonal{{-1, -1, true}, {1, -1, true}, {-1, 1, true}, {1, 1, true}};
    const std::vector<Dir> orthogonal{{0, -1, true}, {0, 1, true}, {-1, 0, true}, {1, 0, true}};
    const std::vector<Dir> king{{0, -1, false},  {0, 1, false},  {-1, 0, false}, {1, 0, false},
                                {-1, -1, false}, {1, -1, false}, {-1, 1, false}, {1, 1, false}};

    switch (type) {
    case PieceType::Pawn:
        return {{0, -1, false}};
    case PieceType::Lance:
        return {{0, -1, true}};
    case PieceType::Knight:
        return {{-1, -2, false}, {1, -2, false}};
    case PieceType::Silver:
        return silver;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return gold;
    case PieceType::Bishop:
        return diagonal;
    case PieceType::Rook:
        return orthogonal;
    case PieceType::Horse: {
        std::vector<Dir> dirs = diagonal;
        dirs.push_back({0, -1, false});
        dirs.push_back({0, 1, false});
        dirs.push_back({-1, 0, false});
        dirs.push_back({1, 0, false});
        return dirs;
    }
    case PieceType::Dragon: {
        std::vector<Dir> dirs = orthogonal;
        dirs.push_back({-1, -1, false});
        dirs.push_back({1, -1, false});
        dirs.push_back({-1, 1, false});
        dirs.push_back({1, 1, false});
        return dirs;
    }
    case PieceType::King:
        return king;
    case PieceType::None:
        return {};
    }
    return {};
}

// {
//   責務: [uniform01: seed 付き乱数から [0, 1) の値を作る。処理系の分布実装に依らず決定的にする]
//   引数: [
//     rng: 乱数生成器（呼ぶたびに内部状態が進む）
//   ]
//   戻り値: [
//     0 以上 1 未満の値
//   ]
//   副作用: rng の内部状態を 1 つ進める
//   エラー: なし
// }
double uniform01(std::mt19937_64& rng) {
    // 上位 53 ビットを使い、倍精度で表せる一様な値にする
    return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0);
}

// {
//   責務: [square_in_board: 筋と段が盤内かを返す]
//   引数: [
//     file: 筋（1 から 9）,
//     rank: 段（1 から 9）
//   ]
//   戻り値: [
//     盤内なら true
//   ]
//   副作用: なし
//   エラー: なし
// }
bool square_in_board(int file, int rank) {
    return file >= 1 && file <= 9 && rank >= 1 && rank <= 9;
}

// {
//   責務: [to_usi: 移動元と移動先から USI 文字列を作る（成りは含まない）]
//   引数: [
//     from: 移動元
//     to: 移動先
//   ]
//   戻り値: [
//     USI 表記（例 7g7f）
//   ]
//   副作用: なし
//   エラー: なし
// }
std::string to_usi(Square from, Square to) {
    std::string usi;
    usi += static_cast<char>('0' + from.file);
    usi += static_cast<char>('a' + from.rank - 1);
    usi += static_cast<char>('0' + to.file);
    usi += static_cast<char>('a' + to.rank - 1);
    return usi;
}

// {
//   責務: [own_king_square: 手番側の玉の位置を探す]
//   引数: [
//     position: 局面
//     side: 手番側
//   ]
//   戻り値: [
//     玉の位置。無ければ空
//   ]
//   副作用: なし
//   エラー: なし
// }
std::optional<Square> own_king_square(const Position& position, Color side) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.type == PieceType::King && piece.color == side) {
                return Square{file, rank};
            }
        }
    }
    return std::nullopt;
}

// {
//   責務: [guards_around_king: 玉の隣に見える自分の玉以外の駒数を、指した後の盤面で数える]
//   引数: [
//     position: 指す前の局面
//     side: 手番側
//     king: 指した後の玉の位置
//     from: 移動元
//     to: 移動先
//     moved: 動かす駒
//   ]
//   戻り値: [
//     玉の隣の自駒数
//   ]
//   副作用: なし
//   エラー: なし
//   補足: 移動元は空、移動先は動かす駒として扱う。合法性は見ない
// }
std::uint32_t guards_around_king(const Position& position, Color side, Square king, Square from, Square to,
                                 const Piece& moved) {
    std::uint32_t count = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = king.file + df;
            const int rank = king.rank + dr;
            if (!square_in_board(file, rank)) {
                continue;
            }
            const Square sq{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            Piece piece = position.at(sq);
            if (sq == from) {
                piece = Piece{};
            }
            if (sq == to) {
                piece = moved;
            }
            if (!piece.empty() && piece.color == side && piece.type != PieceType::King) {
                ++count;
            }
        }
    }
    return count;
}

// {
//   責務: [choose_index: 候補の中から最大の総合点の位置を選ぶ。同点は乱数で決める]
//   引数: [
//     totals: 候補ごとの総合点（重み付き和と揺れの和）
//     rng: 同点の時に使う乱数生成器
//   ]
//   戻り値: [
//     選んだ候補の位置。空の列では 0 を返すが、呼び出し側は空を先に除く
//   ]
//   副作用: 同点が複数の時だけ rng の内部状態を進める
//   エラー: なし
// }
std::size_t choose_index(const std::vector<double>& totals, std::mt19937_64& rng) {
    if (totals.empty()) {
        return 0;
    }
    const double best = *std::max_element(totals.begin(), totals.end());
    std::vector<std::size_t> tied;
    for (std::size_t i = 0; i < totals.size(); ++i) {
        if (totals[i] == best) {
            tied.push_back(i);
        }
    }
    if (tied.size() == 1) {
        return tied.front();
    }
    return tied[static_cast<std::size_t>(rng() % tied.size())];
}

// {
//   責務: [hypothesis_key: 候補の手からルール仮説のキーを作る（駒種・相対方向と距離・取る有無）]
//   処理: [
//     1 移動の差を手番から見た向きに直す（白は盤の向きが逆なので符号を反転する）,
//     2 駒種、相対の筋と段の差、取る手かどうかを文字列にする
//   ]
//   引数: [
//     from: 移動元の升,
//     to: 移動先の升,
//     piece_type: 動かす駒の種類,
//     captures: 移動先に相手の駒があるか,
//     sign: 手番から見た向き（黒は 1、白は -1）
//   ]
//   戻り値: [
//     仮説のキー（例: 駒種番号:筋の差,段の差:取るなら x、取らないなら -）
//   ]
//   副作用: なし
//   エラー: なし
//   補足: 同じ型の手は同じキーになる。盤上の位置は含めない（局所の一般化のため）
// }
std::string hypothesis_key(Square from, Square to, PieceType piece_type, bool captures, int sign) {
    const int dfile = (static_cast<int>(to.file) - static_cast<int>(from.file)) * sign;
    const int drank = (static_cast<int>(to.rank) - static_cast<int>(from.rank)) * sign;
    return std::to_string(static_cast<int>(piece_type)) + ":" + std::to_string(dfile) + "," + std::to_string(drank) +
           ":" + (captures ? "x" : "-");
}

// {
//   責務: [check_config: 設定の重みと上限が有効かを検査する]
//   引数: [
//     config: 検査する設定
//   ]
//   戻り値: [なし]
//   副作用: なし
//   エラー: 重みが負または非有限、上限が 0 の場合 std::invalid_argument
// }
void check_config(const KadokaConfig& config) {
    const double weights[] = {config.material_weight, config.king_guard_weight, config.mobility_weight,
                              config.noise_weight};
    for (double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0) {
            throw std::invalid_argument("KadokaConfig の重みは 0 以上の有限値である必要があります");
        }
    }
    if (config.max_attempts_per_turn == 0) {
        throw std::invalid_argument("max_attempts_per_turn は 1 以上である必要があります");
    }
    const double memory_and_rates[] = {config.memory_weight, config.hypothesis_weight, config.distraction_rate,
                                       config.distraction_budget_drop};
    for (double value : memory_and_rates) {
        if (!std::isfinite(value) || value < 0.0) {
            throw std::invalid_argument("KadokaConfig の記憶と気散らしの値は 0 以上の有限値である必要があります");
        }
    }
    if (config.distraction_rate > kDistractionRateMax || config.distraction_budget_drop > 1.0) {
        throw std::invalid_argument(
            "distraction_rate と distraction_budget_drop は 0 から 1 の範囲である必要があります");
    }
}

} // namespace

std::uint32_t material_value(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 1;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3;
    case PieceType::Silver:
        return 5;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6;
    case PieceType::Bishop:
    case PieceType::Horse:
        return 8;
    case PieceType::Rook:
        return 10;
    case PieceType::Dragon:
        return 12;
    case PieceType::King:
    case PieceType::None:
        return 0;
    }
    return 0;
}

std::vector<KadokaCandidate> generate_candidates(const Position& position, const KadokaConfig& config) {
    const Color side = position.side_to_move();
    // 白は盤を 180 度回した向きで見るため、方向の符号を反転する
    const int sign = side == Color::Black ? 1 : -1;
    const std::optional<Square> king = own_king_square(position, side);

    std::vector<KadokaCandidate> candidates;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square from{file, rank};
            const Piece& piece = position.at(from);
            if (piece.empty() || piece.color != side) {
                continue;
            }

            // 1 駒分の移動先を粗く集める（飛び駒は最初の駒で止まる）
            std::vector<Square> targets;
            for (const Dir& dir : directions_for(piece.type)) {
                const int df = dir.df * sign;
                const int dr = dir.dr * sign;
                int file_step = file + df;
                int rank_step = rank + dr;
                while (square_in_board(file_step, rank_step)) {
                    const Square to{static_cast<std::uint8_t>(file_step), static_cast<std::uint8_t>(rank_step)};
                    const Piece& occupant = position.at(to);
                    if (occupant.empty()) {
                        targets.push_back(to);
                    } else if (occupant.color != side) {
                        targets.push_back(to);
                        break;
                    } else {
                        break;
                    }
                    if (!dir.slide) {
                        break;
                    }
                    file_step += df;
                    rank_step += dr;
                }
            }

            const auto mobility = static_cast<std::uint32_t>(targets.size());
            for (const Square& to : targets) {
                const Piece& occupant = position.at(to);
                const std::uint32_t captured = occupant.empty() ? 0 : material_value(occupant.type);
                std::uint32_t guards = 0;
                if (king.has_value()) {
                    const Square king_after = piece.type == PieceType::King ? to : *king;
                    guards = guards_around_king(position, side, king_after, from, to, piece);
                }

                KadokaCandidate candidate;
                candidate.usi = to_usi(from, to);
                candidate.move = Move{from, to, PieceType::None, false};
                candidate.moved_piece = piece.type;
                candidate.captured_value = captured;
                candidate.guard_count = guards;
                candidate.rough_mobility = mobility;
                candidate.score = config.material_weight * captured + config.king_guard_weight * guards +
                                  config.mobility_weight * mobility;
                candidate.hypothesis = hypothesis_key(from, to, piece.type, !occupant.empty(), sign);
                candidates.push_back(std::move(candidate));
            }
        }
    }

    // 順序を USI の昇順に固定し、同じ局面から同じ列を作る
    std::sort(candidates.begin(), candidates.end(),
              [](const KadokaCandidate& lhs, const KadokaCandidate& rhs) { return lhs.usi < rhs.usi; });
    return candidates;
}

void KadokaEpisodeMemory::record_rejection(const std::string& usi, const std::string& hypothesis) {
    ++rejected_[usi];
    if (!hypothesis.empty()) {
        ++hypotheses_[hypothesis].rejected;
    }
}

void KadokaEpisodeMemory::record_acceptance(const std::string& usi, const std::string& hypothesis) {
    (void)usi;
    ++accepted_count_;
    if (!hypothesis.empty()) {
        ++hypotheses_[hypothesis].accepted;
    }
}

void KadokaEpisodeMemory::reset() {
    rejected_.clear();
    accepted_count_ = 0;
    hypotheses_.clear();
}

double KadokaEpisodeMemory::hypothesis_score(const std::string& hypothesis) const {
    const auto found = hypotheses_.find(hypothesis);
    if (found == hypotheses_.end()) {
        return 0.0;
    }
    const double accepted = static_cast<double>(found->second.accepted);
    const double rejected = static_cast<double>(found->second.rejected);
    return (accepted - rejected) / (1.0 + accepted + rejected);
}

double KadokaEpisodeMemory::penalty(const std::string& usi, double weight) const {
    const auto found = rejected_.find(usi);
    if (found == rejected_.end()) {
        return 0.0;
    }
    return weight * static_cast<double>(found->second);
}

std::uint32_t KadokaEpisodeMemory::accepted_count() const {
    return accepted_count_;
}

KadokaDistraction::KadokaDistraction(std::uint64_t seed) : rng_(seed) {}

KadokaDistractionEvent KadokaDistraction::roll(const KadokaConfig& config) {
    if (!std::isfinite(config.distraction_rate) || config.distraction_rate < 0.0 ||
        config.distraction_rate > kDistractionRateMax || !std::isfinite(config.distraction_budget_drop) ||
        config.distraction_budget_drop < 0.0 || config.distraction_budget_drop > 1.0) {
        throw std::invalid_argument("気散らしの率と予算の減少量は範囲内の有限値である必要があります");
    }
    // 乱数の消費を固定するため、発生の有無に関わらず必ず 2 個引く
    const double occurs = uniform01(rng_);
    const double pick = uniform01(rng_);

    KadokaDistractionEvent event;
    if (occurs >= config.distraction_rate) {
        return event;
    }
    const auto index = static_cast<std::size_t>(pick * static_cast<double>(kDistractionCodeCount));
    event.active = true;
    event.code = kDistractionCodes[std::min(index, kDistractionCodeCount - 1)];
    event.budget_scale = 1.0 - config.distraction_budget_drop;
    return event;
}

KadokaRetryState::KadokaRetryState(std::uint32_t max_attempts) : max_attempts_(max_attempts) {
    if (max_attempts == 0) {
        throw std::invalid_argument("max_attempts は 1 以上である必要があります");
    }
}

void KadokaRetryState::record_rejection(const std::string& usi) {
    ++rejection_count_;
    last_rejected_ = usi;
}

void KadokaRetryState::reset() {
    rejection_count_ = 0;
    last_rejected_.clear();
}

bool KadokaRetryState::exhausted() const {
    return rejection_count_ >= max_attempts_;
}

const std::string& KadokaRetryState::last_rejected_usi() const {
    return last_rejected_;
}

std::uint32_t KadokaRetryState::rejection_count() const {
    return rejection_count_;
}

KadokaPlayer::KadokaPlayer(KadokaConfig config, std::uint64_t seed)
    : config_(config), rng_(seed), retry_(config.max_attempts_per_turn), distraction_(seed ^ kDistractionSeedSalt) {
    check_config(config_);
}

std::optional<KadokaChoice> KadokaPlayer::propose(const runtime::PlayerObservation& observation,
                                                  const std::vector<std::string>* legal_fallback) {
    const Position position = Position::from_sfen(observation.sfen);
    if (position.side_to_move() != observation.side_to_move) {
        throw std::invalid_argument("観測の手番と sfen の手番が一致しません");
    }
    // 手番の玉が無い局面は終局として扱い、提案しない
    if (!own_king_square(position, position.side_to_move()).has_value()) {
        return std::nullopt;
    }

    // 気散らしは手の選択と別の乱数で決め、理由と予算の倍率だけを付ける
    const KadokaDistractionEvent event = distraction_.roll(config_);
    const auto finish = [&event](KadokaChoice choice) {
        choice.distraction = event.code;
        choice.budget_scale = event.budget_scale;
        return choice;
    };

    const std::string& rejected = retry_.last_rejected_usi();

    // 上限到達時は、呼び出し側が渡した合法手から直前拒否候補を除いて選ぶ
    if (retry_.exhausted()) {
        if (legal_fallback == nullptr) {
            KadokaChoice choice;
            choice.action = runtime::PlayerAction::resign_action();
            choice.reasons.push_back(kReasonRetryExhausted);
            return finish(std::move(choice));
        }
        std::vector<std::string> pool;
        for (const std::string& usi : *legal_fallback) {
            if (usi != rejected) {
                pool.push_back(usi);
            }
        }
        std::sort(pool.begin(), pool.end());
        if (pool.empty()) {
            KadokaChoice choice;
            choice.action = runtime::PlayerAction::resign_action();
            choice.reasons.push_back(kReasonNoCandidate);
            return finish(std::move(choice));
        }
        const std::string usi = pool[static_cast<std::size_t>(rng_() % pool.size())];
        KadokaChoice choice;
        choice.action = runtime::PlayerAction::move_action(runtime::move_from_usi(usi));
        choice.usi = usi;
        choice.reasons = {kReasonSelectedHere, kReasonLegalFallback};
        return finish(std::move(choice));
    }

    // 候補ごとに揺れを足し、一局の拒否の記憶で減点する。揺れは候補数だけ必ず引き、列の長さを局面だけで決める
    std::vector<KadokaCandidate> all = generate_candidates(position, config_);
    std::vector<KadokaCandidate> pool;
    std::vector<double> totals;
    for (KadokaCandidate& candidate : all) {
        const double noise = config_.noise_weight * uniform01(rng_);
        if (candidate.usi == rejected) {
            continue;
        }
        const double memory_penalty = memory_.penalty(candidate.usi, config_.memory_weight);
        const double hypothesis_term = config_.hypothesis_weight * memory_.hypothesis_score(candidate.hypothesis);
        totals.push_back(candidate.score + noise - memory_penalty + hypothesis_term);
        pool.push_back(std::move(candidate));
    }

    if (pool.empty()) {
        KadokaChoice choice;
        choice.action = runtime::PlayerAction::resign_action();
        choice.reasons.push_back(kReasonNoCandidate);
        return finish(std::move(choice));
    }

    const KadokaCandidate& chosen = pool[choose_index(totals, rng_)];
    KadokaChoice choice;
    choice.action = runtime::PlayerAction::move_action(chosen.move);
    choice.usi = chosen.usi;
    choice.hypothesis = chosen.hypothesis;
    choice.reasons.push_back(kReasonSelectedHere);
    if (chosen.captured_value > 0) {
        choice.reasons.push_back(kReasonCanCapture);
    }
    if (chosen.rough_mobility >= config_.many_places_threshold) {
        choice.reasons.push_back(kReasonManyPlaces);
    }
    return finish(std::move(choice));
}

void KadokaPlayer::report(const KadokaChoice& proposed, const runtime::ActionResult& result) {
    // 投了や空の提案は Core の拒否対象ではないので、状態を変えない
    if (proposed.usi.empty()) {
        return;
    }
    if (result.status == runtime::ActionResultStatus::Illegal) {
        retry_.record_rejection(proposed.usi);
        memory_.record_rejection(proposed.usi, proposed.hypothesis);
    } else {
        retry_.reset();
        memory_.record_acceptance(proposed.usi, proposed.hypothesis);
    }
}

void KadokaPlayer::reset_episode() {
    memory_.reset();
    retry_.reset();
}

const KadokaEpisodeMemory& KadokaPlayer::episode_memory() const {
    return memory_;
}

const KadokaRetryState& KadokaPlayer::retry_state() const {
    return retry_;
}

} // namespace kadoka::obake_kadoka
