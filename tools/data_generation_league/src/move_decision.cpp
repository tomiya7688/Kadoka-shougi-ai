#include "kadoka/datagen/move_decision.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace kadoka::datagen {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;

/* {
  "責務": "閾値定数: 危険判定・劣勢優勢判定・犠牲補償の仮値（#500）を保持する",
  "補足": "すべて仮値 #500。pilot の結果で確定する"
} */
constexpr double kDangerLoss = 3.0;            // 仮値 #500
constexpr double kAdvantage = 3.0;             // 仮値 #500
constexpr double kCompensationPerAttack = 2.0; // 仮値 #500

/* {
  "責務": "mix64: seed と値を混ぜて再現可能な64bit値を作る",
  "引数": "value: 入力",
  "戻り値": "splitmix64 の出力",
  "処理": "定数を足して攪拌する"
} */
std::uint64_t mix64(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

/* {
  "責務": "position_key: 手数を除いた局面の文字列を返す",
  "引数": "position: 局面",
  "戻り値": "盤面・手番・持駒の SFEN",
  "処理": "末尾の手数欄を落とす"
} */
std::string position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

/* {
  "責務": "contact_count: 敵の利きに当たっている両側の駒の数を数える",
  "引数": "position: 局面",
  "戻り値": "接触している駒の数（玉を除く）",
  "処理": "各駒の升への相手の利きを調べる"
} */
double contact_count(const Position& position) {
    double count = 0.0;
    for (std::uint8_t file = 1; file <= 9; ++file)
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{file, rank};
            const auto& piece = position.at(square);
            if (!piece.empty() && piece.type != PieceType::King &&
                shogi::is_square_attacked(position, square, shogi::opposite(piece.color)))
                count += 1.0;
        }
    return count;
}

/* {
  "責務": "ReplyCheck: 1候補の相手応手1plyの検査結果を保持する",
  "フィールド": {
    "risk": "安全状態",
    "checked": "評価した応手数",
    "worst": "最悪の応手後の手番側の駒差（取り返し込み）。未検査は nullopt",
    "good_replies": "最悪値から1歩以内の相手の応手数"
  }
} */
struct ReplyCheck {
    RiskStatus risk = RiskStatus::unchecked;
    std::size_t checked = 0;
    std::optional<double> worst;
    std::size_t good_replies = 0;
};

/* {
  "責務": "check_replies: 着手後の相手の応手を1ply調べ、安全状態を決める",
  "引数": "after: 着手後の局面 / mover: 着手側 / before_material: 着手前の駒差 / budget: 残りの応手予算（減らす）",
  "戻り値": "検査結果。予算が尽きて調べ切れない場合は unchecked",
  "処理": "各応手の後の駒差に、取り返せる駒の価値を足して最小値を取る。自玉が詰む応手があれば proven_loss",
  "補足": "守りのある升の取り返しは加点しない（浅い推定）"
} */
ReplyCheck check_replies(const Position& after, Color mover, double before_material, std::size_t& budget) {
    ReplyCheck result;
    const Color opponent = shogi::opposite(mover);
    std::vector<double> values;
    const auto replies = shogi::generate_legal_moves(after);
    // 相手に合法手が無い手は、王手でなくても将棋では勝ちになる
    if (replies.empty()) {
        result.risk = RiskStatus::proven_win;
        return result;
    }
    for (const auto& reply : replies) {
        if (budget == 0)
            break;
        --budget;
        ++result.checked;
        const Position next = after.after_move(reply);
        if (shogi::is_in_check(next, mover) && shogi::generate_legal_moves(next).empty()) {
            result.risk = RiskStatus::proven_loss;
            result.worst = -std::numeric_limits<double>::max();
            return result;
        }
        double value = material_balance(next, mover);
        if (shogi::is_square_attacked(next, reply.to, mover) && !shogi::is_square_attacked(next, reply.to, opponent))
            value += piece_points(next.at(reply.to).type);
        values.push_back(value);
    }
    if (values.empty())
        return result;
    const double worst = *std::min_element(values.begin(), values.end());
    result.worst = worst;
    result.good_replies = static_cast<std::size_t>(
        std::count_if(values.begin(), values.end(), [&](double v) { return v <= worst + 1.0; }));
    if (result.checked == replies.size())
        result.risk = before_material - worst >= kDangerLoss ? RiskStatus::dangerous : RiskStatus::safe_checked;
    else if (before_material - worst >= kDangerLoss)
        result.risk = RiskStatus::dangerous;
    return result;
}

/* {
  "責務": "weighted_pick: 重みに比例して1つの添字を seed で選ぶ",
  "引数": "weights: 非負の重み（総和は正） / seed: 再現用seed",
  "戻り値": "添字",
  "処理": "累積重みで抽出する"
} */
std::size_t weighted_pick(const std::vector<double>& weights, std::uint64_t seed) {
    const double total = std::accumulate(weights.begin(), weights.end(), 0.0);
    const double target = static_cast<double>(mix64(seed) >> 11) * (1.0 / 9007199254740992.0) * total;
    double cumulative = 0.0;
    std::size_t last = 0;
    for (std::size_t index = 0; index < weights.size(); ++index) {
        if (weights[index] <= 0.0)
            continue;
        last = index;
        cumulative += weights[index];
        if (target < cumulative)
            break;
    }
    return last;
}

/* {
  "責務": "rank_variances: 候補ごとに、family 間の正規化順位の分散を返す",
  "引数": "scores: family ごとの候補 score",
  "戻り値": "候補順の分散。全員一致なら0",
  "処理": "family ごとに自分より高い候補の割合を順位にし、候補ごとの分散を取る"
} */
std::vector<double> rank_variances(const std::vector<std::vector<double>>& scores) {
    const std::size_t count = scores.front().size();
    std::vector<double> result(count, 0.0);
    for (std::size_t c = 0; c < count; ++c) {
        std::vector<double> ranks;
        for (const auto& row : scores)
            ranks.push_back(
                static_cast<double>(std::count_if(row.begin(), row.end(), [&](double v) { return v > row[c]; })) /
                static_cast<double>(count));
        const double mean = std::accumulate(ranks.begin(), ranks.end(), 0.0) / static_cast<double>(ranks.size());
        for (const double rank : ranks)
            result[c] += (rank - mean) * (rank - mean) / static_cast<double>(ranks.size());
    }
    return result;
}

/* {
  "責務": "book_move_index: 定跡の特殊個体が今の局面で指す定跡手の合法手添字を返す",
  "引数": "position: 局面 / special: 特殊規則 / context: 定跡 / game_seed: 対局 seed / moves: 合法手 / deviate: 逸脱すべき時に true を返す",
  "戻り値": "定跡手の添字と系列。定跡外は nullopt",
  "処理": "seed で系列を選び、初期局面から再生して同じ局面があれば次の手を返す。opening_break は seed で決めた手数で逸脱する"
} */
std::optional<std::pair<std::size_t, const OpeningLine*>>
book_move_index(const Position& position, SpecialRule special, const DecisionContext& context, std::uint64_t game_seed,
                const std::vector<Move>& moves, bool& deviate) {
    deviate = false;
    if (context.openings.empty())
        return std::nullopt;
    const OpeningLine& line = context.openings[game_seed % context.openings.size()];
    if (line.moves.empty())
        return std::nullopt;
    const std::size_t branch = static_cast<std::size_t>(mix64(game_seed) % line.moves.size());
    Position replay = Position::startpos();
    const std::string key = position_key(position);
    for (std::size_t ply = 0; ply < line.moves.size(); ++ply) {
        const auto next = shogi::move_from_usi(replay, line.moves[ply]);
        if (!next)
            return std::nullopt;
        if (position_key(replay) == key) {
            for (std::size_t index = 0; index < moves.size(); ++index) {
                if (shogi::move_to_usi(moves[index]) == line.moves[ply]) {
                    deviate = special == SpecialRule::opening_break && ply == branch;
                    return std::make_pair(index, &line);
                }
            }
        }
        replay = replay.after_move(*next);
    }
    return std::nullopt;
}

} // namespace

/* {
  "責務": "frequency_key: 局面と指し手から頻度 snapshot のキーを作る",
  "引数": "position: 着手前の局面 / usi_move: 指し手",
  "戻り値": "キー",
  "処理": "手数を除く局面に指し手を付ける"
} */
std::string frequency_key(const Position& position, const std::string& usi_move) {
    return position_key(position) + "|" + usi_move;
}

/* {
  "責務": "cell_descriptor: 局面を粗い cell に離散化する",
  "引数": "position: 局面",
  "戻り値": "cell のキー",
  "処理": "進行度・駒差・持駒数・王手を刻んで連結する"
} */
std::string cell_descriptor(const Position& position) {
    int held = 0;
    for (const auto count : position.hands().black)
        held += count;
    for (const auto count : position.hands().white)
        held += count;
    const Color side = position.side_to_move();
    return "p" + std::to_string(position.ply() / 20) + "m" +
           std::to_string(static_cast<int>(std::floor(material_balance(position, side) / 5.0))) + "h" +
           std::to_string(held / 3) + "c" + (shogi::is_in_check(position, side) ? "1" : "0");
}

/* {
  "責務": "mixed_weights: dg_weight_mix の重みを対局 seed から作る",
  "引数": "game_seed: 対局開始時の seed",
  "戻り値": "制約付きの重み",
  "処理": "0.5〜4の対数一様で抽出し、material と king_safety は下限1にする"
} */
std::array<double, kEvalFeatureCount> mixed_weights(std::uint64_t game_seed) {
    std::array<double, kEvalFeatureCount> weights{};
    for (std::size_t index = 0; index < kEvalFeatureCount; ++index) {
        const double unit = static_cast<double>(mix64(game_seed * 31 + index) >> 11) * (1.0 / 9007199254740992.0);
        weights[index] = 0.5 * std::pow(8.0, unit); // 仮値 #500
    }
    for (const auto feature : {EvalFeature::material, EvalFeature::king_safety}) {
        auto& weight = weights[static_cast<std::size_t>(feature)];
        weight = std::max(weight, 1.0);
    }
    return weights;
}

/* {
  "責務": "decide_move: 参加者設定に従って1手を決める",
  "引数": "position: 局面 / config: 参加者設定 / context: 尺度・予算・snapshot / game_seed: 対局の seed",
  "戻り値": "判断の結果。合法手が無ければ std::nullopt",
  "処理": "静的評価、応手検査、固有規則、安全状態の優先集合、選択の順",
  "エラー": "不明な family や未校正尺度での R1〜R3 は std::invalid_argument"
} */
std::optional<Decision> decide_move(const Position& position, const LeagueParticipantConfig& config,
                                    const DecisionContext& context, std::uint64_t game_seed) {
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return std::nullopt;
    const Color mover = position.side_to_move();
    const Color opponent = shogi::opposite(mover);
    const auto special = config.special;
    const auto weights = special == SpecialRule::weight_mix ? mixed_weights(game_seed) : family_weights(config.family);
    const double before_material = material_balance(position, mover);
    const double threat_before = hanging_value(position, opponent);
    const std::uint64_t move_seed = mix64(game_seed ^ (static_cast<std::uint64_t>(position.ply()) << 32));

    Decision decision;
    decision.candidates.resize(moves.size());
    std::vector<FeatureVector> features(moves.size());
    std::vector<Position> afters;
    afters.reserve(moves.size());
    for (std::size_t index = 0; index < moves.size(); ++index) {
        afters.push_back(position.after_move(moves[index]));
        features[index] = move_features(position, moves[index], context.scales);
        auto& candidate = decision.candidates[index];
        candidate.move = shogi::move_to_usi(moves[index]);
        candidate.static_score = weighted_score(features[index], weights);
        // 守備 family は静的な玉の構造に加え、取られる駒の脅威の減少を重視する
        if (config.family == "dg_defense")
            candidate.static_score += threat_before - hanging_value(afters[index], opponent);
        candidate.selector_score = candidate.static_score;
    }

    // 検査の対象: 静的評価の上位と、上位外の駒取り・王手
    std::vector<std::size_t> order(moves.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return decision.candidates[a].static_score > decision.candidates[b].static_score;
    });
    std::size_t extra = 0;
    std::vector<std::size_t> targets;
    for (std::size_t rank = 0; rank < order.size(); ++rank) {
        const std::size_t index = order[rank];
        if (rank < context.checked_candidates) {
            targets.push_back(index);
        } else if (extra < context.extra_checked_candidates &&
                   ((!moves[index].is_drop() && !position.at(moves[index].to).empty()) ||
                    shogi::is_in_check(afters[index], opponent))) {
            targets.push_back(index);
            ++extra;
        }
    }
    std::size_t budget = context.max_reply_evaluations;
    std::vector<ReplyCheck> checks(moves.size());
    for (std::size_t index = 0; index < moves.size(); ++index) {
        // 王手で相手に合法手が無くなる手は、予算と無関係に勝ちが証明できる
        if (shogi::is_in_check(afters[index], opponent) && shogi::generate_legal_moves(afters[index]).empty())
            checks[index].risk = RiskStatus::proven_win;
    }
    for (const std::size_t index : targets)
        if (checks[index].risk != RiskStatus::proven_win)
            checks[index] = check_replies(afters[index], mover, before_material, budget);
    for (std::size_t index = 0; index < moves.size(); ++index) {
        auto& candidate = decision.candidates[index];
        candidate.risk = checks[index].risk;
        candidate.checked_reply_count = checks[index].checked;
        candidate.worst_observed_reply = checks[index].worst;
    }

    // 固有規則: 検査済みの候補の score を調整する
    const auto attack_index = static_cast<std::size_t>(EvalFeature::attack);
    if (special) {
        const double contacts_before = contact_count(position);
        const double my_threat_before = hanging_value(position, mover);
        for (const std::size_t index : targets) {
            auto& candidate = decision.candidates[index];
            if (!candidate.worst_observed_reply || candidate.risk == RiskStatus::proven_loss)
                continue;
            const double loss = before_material - *candidate.worst_observed_reply;
            const double attack_gain = features[index][attack_index];
            const bool capture = !moves[index].is_drop() && !position.at(moves[index].to).empty();
            const double captured = capture ? piece_points(position.at(moves[index].to).type) : 0.0;
            switch (*special) {
            case SpecialRule::sacrifice:
                // 攻撃の補償がある駒損だけを危険扱いから外す
                if (loss > 0.0 && attack_gain > 0.0 && loss <= kCompensationPerAttack * attack_gain) {
                    candidate.risk = RiskStatus::safe_checked;
                    candidate.selector_score += loss + attack_gain;
                }
                break;
            case SpecialRule::counterattack: {
                const double defended = threat_before - hanging_value(afters[index], opponent);
                const double countered = hanging_value(afters[index], mover) - my_threat_before;
                if (defended > 0.0 && countered > 0.0)
                    candidate.selector_score += defended + countered;
                break;
            }
            case SpecialRule::exchange:
                if (capture && loss <= 0.0)
                    candidate.selector_score += 1.0 + captured;
                break;
            case SpecialRule::contact_avoid:
                candidate.selector_score += 0.5 * (contacts_before - contact_count(afters[index]));
                if (capture && !shogi::is_square_attacked(afters[index], moves[index].to, opponent))
                    candidate.selector_score += captured;
                break;
            case SpecialRule::comeback:
                if (before_material <= -kAdvantage)
                    candidate.selector_score -= 0.2 * static_cast<double>(checks[index].good_replies);
                break;
            case SpecialRule::conversion:
                if (before_material >= kAdvantage)
                    candidate.selector_score += -loss + 0.5 * attack_gain +
                                                0.5 * features[index][static_cast<std::size_t>(EvalFeature::endgame)];
                break;
            default:
                break;
            }
        }
    }

    std::vector<double> disagreement;
    if (special == SpecialRule::disagreement) {
        for (const auto& other : league_configs()) {
            if (other.special || other.selector != SelectorLevel::r0)
                continue;
            const auto family = family_weights(other.family);
            std::vector<double> row;
            for (const auto& value : features)
                row.push_back(weighted_score(value, family));
            decision.family_scores.push_back(std::move(row));
        }
        disagreement = rank_variances(decision.family_scores);
    }

    const auto eligible = eligible_candidate_indices(decision.candidates);
    std::vector<double> scores;
    for (const std::size_t index : eligible)
        scores.push_back(decision.candidates[index].selector_score);
    const auto params = selector_params(config.selector);
    std::vector<double> probabilities = selection_probabilities(scores, params, context.scales.calibrated);
    std::optional<std::size_t> picked;

    // 重みで抽出する固有規則は、softmax の確率を置き換える
    std::vector<double> custom;
    if (special == SpecialRule::rare_move) {
        for (const std::size_t index : eligible) {
            const auto found = context.move_frequency.find(frequency_key(position, decision.candidates[index].move));
            custom.push_back(
                1.0 / (1.0 + (found == context.move_frequency.end() ? 0.0 : static_cast<double>(found->second))));
        }
    } else if (special == SpecialRule::frontier) {
        std::vector<std::uint64_t> visits;
        for (const std::size_t index : eligible) {
            const auto found = context.cell_visits.find(cell_descriptor(afters[index]));
            visits.push_back(found == context.cell_visits.end() ? 0 : found->second);
        }
        const bool has_new = std::count(visits.begin(), visits.end(), 0U) > 0;
        for (const auto count : visits)
            custom.push_back(has_new && count > 0 ? 0.0 : 1.0 / (1.0 + static_cast<double>(count)));
    } else if (special == SpecialRule::disagreement) {
        for (const std::size_t index : eligible)
            custom.push_back(disagreement[index]);
        // 全員一致（分散0）の時は balanced の選択に従う
        if (std::accumulate(custom.begin(), custom.end(), 0.0) <= 0.0)
            custom.clear();
    }
    if (!custom.empty()) {
        const double total = std::accumulate(custom.begin(), custom.end(), 0.0);
        probabilities = custom;
        for (auto& probability : probabilities)
            probability /= total;
        picked = weighted_pick(custom, move_seed);
    }

    if (special == SpecialRule::opening_mix || special == SpecialRule::opening_break) {
        bool deviate = false;
        const auto book = book_move_index(position, *special, context, game_seed, moves, deviate);
        if (book) {
            const auto at = std::find(eligible.begin(), eligible.end(), book->first);
            if (deviate) {
                // 定跡手を除いた集合から選び直す
                std::vector<double> others = probabilities;
                if (at != eligible.end())
                    others[static_cast<std::size_t>(at - eligible.begin())] = 0.0;
                const double total = std::accumulate(others.begin(), others.end(), 0.0);
                if (total > 0.0) {
                    probabilities = others;
                    for (auto& probability : probabilities)
                        probability /= total;
                    picked = weighted_pick(others, move_seed);
                }
            } else {
                // 定跡手は安全状態の集合の外でも指す。証明済みの負けだけは除く
                if (decision.candidates[book->first].risk != RiskStatus::proven_loss) {
                    decision.chosen_index = book->first;
                    decision.candidates[book->first].selection_probability = 1.0;
                    decision.opening_source_id = book->second->source_id;
                }
            }
        }
    }

    if (decision.opening_source_id.empty()) {
        if (!picked)
            picked = select_move_index(scores, params, context.scales.calibrated, move_seed);
        decision.chosen_index = eligible[*picked];
        for (std::size_t position_index = 0; position_index < eligible.size(); ++position_index)
            decision.candidates[eligible[position_index]].selection_probability = probabilities[position_index];
    }

    const auto& chosen = decision.candidates[decision.chosen_index];
    decision.move = moves[decision.chosen_index];
    decision.record.chosen_move = chosen.move;
    decision.record.candidate_count = moves.size();
    decision.record.checked_candidate_count = targets.size();
    decision.record.chosen_risk = chosen.risk;
    decision.record.selection_probability = chosen.selection_probability;
    return decision;
}

} // namespace kadoka::datagen
