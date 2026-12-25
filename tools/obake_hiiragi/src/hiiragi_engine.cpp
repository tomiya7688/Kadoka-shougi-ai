#include "kadoka/obake_hiiragi/hiiragi_engine.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace kadoka::obake_hiiragi {

namespace {

using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// {
//   責務: [mix64: 同点の候補の順を seed で決めるための64ビット混合を行う],
//   引数: [value: 混合する値],
//   戻り値: [混合後の値],
//   処理: [1: splitmix64 の混合を適用する]
// }
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

// {
//   責務: [move_code: 指し手を一意な整数へ変換する（同点の順を決める鍵に使う）],
//   引数: [move: 変換する指し手],
//   戻り値: [元の升・先の升・打つ駒・成りを含む整数],
//   処理: [1: 打ちは元の升を0にする] [2: 駒種と成りを下位ビットへ入れる]
// }
std::uint64_t move_code(const Move& move) {
    const std::uint64_t from = move.from ? static_cast<std::uint64_t>(move.from->file * 10 + move.from->rank) : 0;
    const std::uint64_t to = static_cast<std::uint64_t>(move.to.file * 10 + move.to.rank);
    const std::uint64_t drop = static_cast<std::uint64_t>(move.drop_piece);
    return ((from * 100 + to) * 32 + drop) * 2 + (move.promote ? 1 : 0);
}

// {
//   責務: [same_move: 2つの指し手が元・先・打つ駒・成りの全てで一致するかを調べる],
//   引数: [lhs: 一方の指し手] [rhs: もう一方の指し手],
//   戻り値: [全て一致すれば true],
//   処理: [1: 4つの要素を比べる]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [capture_value: 駒種の簡易な価値を返す（素朴な印象の駒取りに使う。高度な駒価値表ではない）],
//   引数: [type: 取られる駒の種類],
//   戻り値: [0以上の簡易価値。玉と空は0],
//   処理: [1: 駒種ごとの固定値を返す]
// }
std::int64_t capture_value(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::ProPawn:
        return 1;
    case PieceType::Lance:
    case PieceType::Knight:
    case PieceType::ProLance:
    case PieceType::ProKnight:
        return 2;
    case PieceType::Silver:
    case PieceType::Gold:
    case PieceType::ProSilver:
        return 3;
    case PieceType::Bishop:
    case PieceType::Horse:
        return 4;
    case PieceType::Rook:
    case PieceType::Dragon:
        return 5;
    default:
        return 0;
    }
}

// {
//   責務: [impression: 候補手の盤面の素朴な印象（味方の囲み・見かけの駒取り・前進）を重み付きで数える],
//   引数: [position: 指す前の局面] [move: 候補手] [weights: 印象の重み],
//   戻り値: [評価値。手番側から見て大きいほど良い],
//   処理: [1: 着手先の周囲にある味方の駒を数える（元の升は除く）] [2: 着手先の敵の駒の簡易価値を数える]
//   [3: 盤上の着手なら手番側から見た前進の段数を数える] [4: 重みを掛けて合計する]
// }
std::int64_t impression(const Position& position, const Move& move, const ImpressionWeights& weights) {
    const shogi::Color color = position.side_to_move();
    std::int64_t occupancy = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = move.to.file + df;
            const int rank = move.to.rank + dr;
            if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            if (move.from && *move.from == square) {
                continue;
            }
            const shogi::Piece& piece = position.at(square);
            if (!piece.empty() && piece.color == color) {
                ++occupancy;
            }
        }
    }

    std::int64_t capture = 0;
    const shogi::Piece& target = position.at(move.to);
    if (!target.empty() && target.color != color) {
        capture = capture_value(target.type);
    }

    std::int64_t advance = 0;
    if (move.from) {
        // 先手は段が減る向きが前、後手は段が増える向きが前
        const int progress = color == shogi::Color::Black
                                 ? static_cast<int>(move.from->rank) - static_cast<int>(move.to.rank)
                                 : static_cast<int>(move.to.rank) - static_cast<int>(move.from->rank);
        advance = progress;
    }

    return occupancy * weights.occupancy + capture * weights.capture + advance * weights.advance;
}

// {
//   責務: [stop_reason_name: 停止理由を info 用の固定の名前へ変換する],
//   引数: [reason: 停止理由],
//   戻り値: [英小文字の名前],
//   処理: [1: 停止理由ごとの名前を返す]
// }
std::string stop_reason_name(HiiraginStopReason reason) {
    switch (reason) {
    case HiiraginStopReason::Accepted:
        return "accepted";
    case HiiraginStopReason::CandidatesExhausted:
        return "candidates_exhausted";
    case HiiraginStopReason::NoCandidates:
        return "no_candidates";
    case HiiraginStopReason::BudgetExhausted:
        return "budget_exhausted";
    case HiiraginStopReason::Cancelled:
        return "cancelled";
    }
    return "unknown";
}

// {
//   責務: [clamp_score: 64ビットの評価値を SearchResult の32ビット評価値へ収める],
//   引数: [score: 評価値],
//   戻り値: [32ビット範囲に収めた値],
//   処理: [1: 上限と下限で丸める]
// }
std::int32_t clamp_score(std::int64_t score) {
    constexpr std::int64_t kMax = std::numeric_limits<std::int32_t>::max();
    constexpr std::int64_t kMin = std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(std::clamp(score, kMin, kMax));
}

} // namespace

ObakeHiiragiEngine::ObakeHiiragiEngine(HiiragiOptions options) : options_(options) {
    if (options_.max_submissions == 0) {
        throw std::invalid_argument("max_submissions must be at least 1");
    }
}

std::string ObakeHiiragiEngine::name() const {
    return kObakeHiiragiId;
}

shogi::SearchResult ObakeHiiragiEngine::search(const Position& position, const shogi::SearchLimits& limits) {
    const HiiragiResult decided = choose(position, limits);

    shogi::SearchResult result;
    result.score_cp = clamp_score(decided.score);
    result.nodes = decided.submissions;
    result.depth = 0;
    result.info =
        "obake_hiiragi:" + stop_reason_name(decided.reason) + ":submissions=" + std::to_string(decided.submissions);
    if (decided.move) {
        result.best_move = *decided.move;
        result.action = shogi::EngineAction::Move;
    } else {
        // 受理された手が無い時は投了相当にする。正しい手を無断で選ばない
        result.action = shogi::EngineAction::Resign;
    }
    return result;
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "処理": ["常に true を返す"],
  "戻り値": { "aware": "履歴を読む実装なので true" },
  "副作用": {},
  "エラー": {}
}
*/
bool ObakeHiiragiEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を受け、履歴を検証してから局面の探索を行う" },
  "処理": [
    "基底の互換アダプタで履歴の空と末尾の一致を検証する",
    "検証が通れば search(position, limits) へ委譲する",
    "info に履歴の件数を追記する"
  ],
  "引数": { "request": "局面・制限・履歴をまとめた探索要求（変更しない）" },
  "戻り値": { "result": "局面の探索の結果。info に history 件数を含む" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が request.position と一致しない" }
}
*/
shogi::SearchResult ObakeHiiragiEngine::search(const shogi::SearchRequest& request) {
    // 履歴の検証は基底の互換アダプタに任せ、通れば局面の探索へ進む
    shogi::SearchResult result = shogi::Engine::search(request);
    result.info += ":history=" + std::to_string(request.history.positions.size());
    return result;
}

HiiragiResult ObakeHiiragiEngine::choose(const Position& position, const shogi::SearchLimits& limits,
                                         const CoreSubmitFn& core) const {
    HiiragiResult result;

    // 取消: 予算が0の時は1回も提出しない
    const bool node_cancel = limits.node_limit.has_value() && *limits.node_limit == 0;
    const bool time_cancel = limits.time_limit.has_value() && limits.time_limit->count() <= 0;
    if (node_cancel || time_cancel) {
        result.reason = HiiraginStopReason::Cancelled;
        return result;
    }

    // 本人の規則で候補を作り、盤面の印象の高い順・同点は seed の順に並べる
    struct Ranked {
        Move move;
        std::int64_t score;
        std::uint64_t key;
        std::uint64_t code;
    };
    std::vector<Ranked> ranked;
    for (const Move& move : generate_belief_candidates(position)) {
        ranked.push_back(Ranked{
            move,
            impression(position, move, options_.weights),
            mix64(options_.seed ^ move_code(move)),
            move_code(move),
        });
    }
    if (ranked.empty()) {
        result.reason = HiiraginStopReason::NoCandidates;
        return result;
    }
    // 評価の高い順。同点は seed から作った鍵の順、鍵も同じなら指し手の符号の順
    std::sort(ranked.begin(), ranked.end(), [](const Ranked& lhs, const Ranked& rhs) {
        return std::tie(rhs.score, lhs.key, lhs.code) < std::tie(lhs.score, rhs.key, rhs.code);
    });

    // 提出の判定。既定は Core の合法手の一覧で、この一覧は候補生成には使わない
    std::vector<Move> core_legal;
    CoreSubmitFn submit = core;
    if (!submit) {
        core_legal = shogi::generate_legal_moves(position);
        submit = [&core_legal](const Position&, const Move& move) {
            return std::any_of(core_legal.begin(), core_legal.end(),
                               [&](const Move& legal) { return same_move(legal, move); });
        };
    }

    // 予算は node_limit（無ければ max_submissions）。候補数が有限なので必ず止まる
    const std::uint64_t budget = limits.node_limit.value_or(options_.max_submissions);
    for (const Ranked& candidate : ranked) {
        if (result.submissions >= budget) {
            result.reason = HiiraginStopReason::BudgetExhausted;
            return result;
        }
        ++result.submissions;
        const bool accepted = submit(position, candidate.move);
        result.trace.push_back(HiiragiAttempt{candidate.move, candidate.score, accepted});
        if (accepted) {
            result.move = candidate.move;
            result.score = candidate.score;
            result.reason = HiiraginStopReason::Accepted;
            return result;
        }
    }
    result.reason = HiiraginStopReason::CandidatesExhausted;
    return result;
}

kadoka::best::Participant make_obake_hiiragi_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kObakeHiiragiId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kObakeHiiragiId;
    participant.model_version = kObakeHiiragiVersion;
    const HiiragiOptions defaults;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(defaults.seed)},
        {"max_submissions", std::to_string(defaults.max_submissions)},
        {"weight_occupancy", std::to_string(defaults.weights.occupancy)},
        {"weight_capture", std::to_string(defaults.weights.capture)},
        {"weight_advance", std::to_string(defaults.weights.advance)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({
        {"mode", "belief_candidates_core_retry"},
    });
    participant.time_control_config_hash = kadoka::best::compute_config_hash({
        {"time_limit", "not_used"},
    });
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::obake_hiiragi
