#include "kadoka/attack.hpp"
#include "kadoka/bad_move/learned_bad_move_model.hpp"
#include "kadoka/blame/collapse_from_bad_move.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::bad_move {
namespace {

using shogi::PieceType;

// {
//   責務: [piece_weight: 特徴量用の駒の目安価値を返す],
//   引数: [type: 駒の種類],
//   戻り値: [value: [0, 1] に正規化した価値（龍が 1）]
// }
double piece_weight(const PieceType type) noexcept {
    constexpr std::array<double, 15> values{0, 1, 3, 3, 5, 5, 8, 10, 0, 5, 5, 5, 5, 10, 12};
    return values[static_cast<std::size_t>(type)] / 12.0;
}

// {
//   責務: [near: 2 つのマスが隣接（同じマスを含む）かを判定する],
//   引数: [a: マス] [b: マス],
//   戻り値: [near: 縦横の差がともに 1 以下なら true]
// }
bool near(const shogi::Square a, const shogi::Square b) noexcept {
    return std::abs(a.file - b.file) <= 1 && std::abs(a.rank - b.rank) <= 1;
}

// {
//   責務: [find_king: 指定した側の玉のマスを探す],
//   引数: [position: 局面] [color: 手番の色],
//   戻り値: [square: 玉のマス。無ければ nullopt]
// }
std::optional<shogi::Square> find_king(const shogi::Position& position, const shogi::Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file)
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{file, rank};
            const shogi::Piece& piece = position.at(square);
            if (piece.type == PieceType::King && piece.color == color)
                return square;
        }
    return std::nullopt;
}

} // namespace

// {
//   責務: [make_features: 局面と合法手から決定的な特徴量を作る],
//   処理: [1: 手の種類と駒の価値を入れる] [2: 着手後の相手の合法手から駒損・取り・玉周辺の攻めを数える]
//         [3: 自玉周辺の味方の駒を数える],
//   引数: [position: 着手前の局面] [move: 合法手],
//   戻り値: [features: 各要素が [0, 1] の特徴量]
// }
FeatureVector make_features(const shogi::Position& position, const Move& move) {
    const shogi::Color mover = position.side_to_move();
    const PieceType moved = move.is_drop() ? move.drop_piece : position.at(*move.from).type;
    const PieceType captured = position.at(move.to).type;
    const shogi::Position after = position.after_move(move);
    const std::optional<shogi::Square> king = find_king(after, mover);

    double loss = 0.0;
    std::size_t captures = 0;
    std::size_t king_zone_replies = 0;
    for (const Move& reply : shogi::generate_legal_moves(after)) {
        const shogi::Piece& target = after.at(reply.to);
        if (!target.empty() && target.color == mover) {
            ++captures;
            loss = std::max(loss, piece_weight(target.type));
        }
        if (king && near(reply.to, *king))
            ++king_zone_replies;
    }

    std::size_t defenders = 0;
    if (king)
        for (std::uint8_t file = 1; file <= 9; ++file)
            for (std::uint8_t rank = 1; rank <= 9; ++rank) {
                const shogi::Square square{file, rank};
                const shogi::Piece& piece = after.at(square);
                if (!piece.empty() && piece.color == mover && piece.type != PieceType::King && near(square, *king))
                    ++defenders;
            }

    const auto ratio = [](const std::size_t count, const double scale) {
        return std::min(1.0, static_cast<double>(count) / scale);
    };
    return {
        move.is_drop() ? 1.0 : 0.0,
        move.promote ? 1.0 : 0.0,
        piece_weight(captured),
        piece_weight(moved),
        moved == PieceType::King ? 1.0 : 0.0,
        loss,
        ratio(captures, 4.0),
        ratio(king_zone_replies, 8.0),
        ratio(defenders, 8.0),
        shogi::is_in_check(after, shogi::opposite(mover)) ? 1.0 : 0.0,
        shogi::is_in_check(position, mover) ? 1.0 : 0.0,
        std::min(1.0, static_cast<double>(position.ply()) / 200.0),
    };
}

// {
//   責務: [observe_from_relabel: 着手前後の再評価記録を観測へ変換する],
//   処理: [1: 同じ評価器の完了結果を対にする] [2: 着手後の score の符号を反転して急落を判定する] [3: 一致・不一致をまとめる],
//   引数: [before: 着手前の記録] [after: 着手後の記録] [config: 判定条件],
//   戻り値: [observation: 観測]
// }
RelabelObservation observe_from_relabel(const relabel::RelabelRecord& before, const relabel::RelabelRecord& after,
                                        const RelabelObservationConfig& config) {
    if (!std::isfinite(config.collapse_drop_cp) || config.collapse_drop_cp <= 0.0 || config.min_evaluators == 0)
        throw std::invalid_argument("invalid relabel observation config");

    const auto completed = [](const relabel::RelabelEvaluation& evaluation) {
        return evaluation.status == relabel::RelabelEvaluationStatus::completed && evaluation.search_result.has_value();
    };
    std::size_t pairs = 0;
    std::size_t collapsed = 0;
    double before_sum = 0.0;
    double after_sum = 0.0;
    for (const auto& first : before.evaluations) {
        if (!completed(first))
            continue;
        for (const auto& second : after.evaluations) {
            if (!completed(second) || !(first.participant == second.participant) ||
                first.model_version != second.model_version || first.config_hash != second.config_hash)
                continue;
            const double value_before = first.search_result->score_cp;
            const double value_after = -static_cast<double>(second.search_result->score_cp);
            before_sum += value_before;
            after_sum += value_after;
            collapsed += value_before - value_after >= config.collapse_drop_cp ? 1 : 0;
            ++pairs;
            break;
        }
    }

    RelabelObservation observation;
    if (pairs == 0)
        return observation;
    observation.eval_before_cp = before_sum / static_cast<double>(pairs);
    observation.eval_after_cp = after_sum / static_cast<double>(pairs);
    observation.confidence = std::min(1.0, static_cast<double>(pairs) / static_cast<double>(before.evaluations.size()));
    observation.teacher_disagreement = collapsed != 0 && collapsed != pairs;
    if (!observation.teacher_disagreement && pairs >= config.min_evaluators)
        observation.observed_collapse = collapsed == pairs;
    return observation;
}

// {
//   責務: [build_teacher_dataset: 対局記録から head ごとの教師targetを作る],
//   処理: [1: 規則の候補・分割・不一致を作る] [2: 対局と手番側ごとに崩壊の責任を配る]
//         [3: 観測を優先して head ごとの教師を組み立てる],
//   引数: [plies: 対局の手の一覧] [config: 生成の設定],
//   戻り値: [dataset: 学習サンプルと集計]
// }
TeacherDataset build_teacher_dataset(std::span<const BadMovePly> plies, const TeacherPipelineConfig& config) {
    std::vector<shogi::training::BadMoveTeacherRecord> records;
    records.reserve(plies.size());
    for (const BadMovePly& ply : plies) {
        if (ply.observed_risk &&
            (!std::isfinite(*ply.observed_risk) || *ply.observed_risk < 0.0 || *ply.observed_risk > 1.0))
            throw std::invalid_argument("observed_risk must be within [0, 1]");
        records.push_back(ply.record);
        // 割れた教師は不一致収集にも使わない。
        if (ply.teacher_disagreement)
            records.back().observed_collapse.reset();
    }

    TeacherDataset dataset;
    dataset.teacher = shogi::training::build_bad_move_teacher(records, config.teacher);

    using Key = std::pair<std::string, std::uint64_t>;
    std::map<Key, const shogi::training::BadMoveTeacherRow*> candidates;
    for (const auto& row : dataset.teacher.rows)
        candidates.emplace(Key{row.game_id, row.ply}, &row);
    std::map<std::string, kadoka::dataset::SplitName> splits;
    for (const auto& assignment : dataset.teacher.split.assignments)
        splits.emplace(assignment.record_id, assignment.split);

    const double min_confidence = config.teacher.mistake_thresholds.min_confidence;
    const auto verified = [&](const BadMovePly& ply) {
        return !ply.teacher_disagreement && ply.record.observed_collapse.has_value() &&
               ply.record.observed_confidence >= min_confidence;
    };

    // 手番側（手数の偶奇）ごとに分け、相手の手には責任を配らない。
    std::map<std::pair<std::string, std::uint64_t>, std::map<std::uint64_t, const BadMovePly*>> sides;
    for (const BadMovePly& ply : plies)
        sides[{ply.record.game_id, ply.record.ply % 2}].emplace(ply.record.ply, &ply);

    std::map<Key, double> blamed;
    for (const auto& [side, moves_by_ply] : sides) {
        std::vector<blame::MoveRecord> moves;
        std::vector<blame::CollapseEvent> events;
        for (const auto& [number, ply] : moves_by_ply) {
            moves.push_back({static_cast<std::size_t>(number), std::to_string(number)});
            if (!verified(*ply) || !*ply->record.observed_collapse)
                continue;
            shogi::training::BadMoveLabel label;
            label.ply = number;
            const auto found = candidates.find(Key{side.first, number});
            label.severity = found == candidates.end() ? 1.0 : found->second->target_badness;
            blame::CollapseEvent event = blame::to_collapse_event(label);
            event.ply += 1; // 崩壊は指した直後に現れるので、原因の手自身も配分の対象にする。
            events.push_back(event);
        }
        for (const auto& share : blame::assign_blame(moves, events, config.blame).shares)
            blamed.emplace(Key{side.first, share.ply}, std::min(1.0, share.blame));
    }

    for (const BadMovePly& ply : plies) {
        const auto& record = ply.record;
        const Key key{record.game_id, record.ply};
        TrainingSample sample;
        sample.sample_id = record.game_id + "#" + std::to_string(record.ply);
        sample.game_id = record.game_id;
        sample.generator_id = ply.generator_id;
        sample.position_sfen = ply.position_sfen;
        sample.split = splits.at(sample.sample_id);
        sample.features = make_features(shogi::Position::from_sfen(ply.position_sfen), ply.move);

        if (ply.teacher_disagreement) {
            dataset.disagreement_ids.push_back(sample.sample_id);
            dataset.samples.push_back(std::move(sample));
            continue;
        }

        auto& badness = sample.targets[static_cast<std::size_t>(Head::badness)];
        auto& risk = sample.targets[static_cast<std::size_t>(Head::risk)];
        auto& collapse = sample.targets[static_cast<std::size_t>(Head::collapse)];
        const auto found = candidates.find(key);
        const bool observed = verified(ply);
        if (observed) {
            double value = 0.0; // 後続評価で安全なら、規則の候補でも悪手にしない。
            if (*record.observed_collapse)
                value = found == candidates.end() ? 1.0 : found->second->target_badness;
            badness = HeadTarget{value, record.observed_confidence};
        } else if (found != candidates.end() && found->second->confidence > 0.0) {
            badness = HeadTarget{found->second->target_badness, found->second->confidence};
        }
        const double weight = observed ? record.observed_confidence : record.confidence;
        if (ply.observed_risk && weight > 0.0)
            risk = HeadTarget{*ply.observed_risk, weight};
        const auto share = blamed.find(key);
        if (share != blamed.end() && weight > 0.0)
            collapse = HeadTarget{share->second, weight};
        else if (observed && !*record.observed_collapse)
            collapse = HeadTarget{0.0, record.observed_confidence};

        if (!badness && !risk && !collapse)
            ++dataset.unlabeled_count;
        dataset.samples.push_back(std::move(sample));
    }
    return dataset;
}

} // namespace kadoka::bad_move
