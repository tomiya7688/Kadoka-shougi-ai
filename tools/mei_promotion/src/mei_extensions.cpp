#include "kadoka/mei/mei_extensions.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::mei {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

/*
{
  "責務": { "PromotionReach": "指定色が次の1手で成れる手の数・移動元・移動先をまとめる" },
  "フィールド": { "count": "成る手の数", "froms": "移動元", "tos": "移動先" }
}
*/
struct PromotionReach {
    std::size_t count = 0;
    std::set<int> froms;
    std::set<int> tos;
};

/*
{
  "責務": { "key_of": "マスを集合の鍵にする" },
  "引数": { "square": "マス" },
  "戻り値": { "key": "筋*10+段" }
}
*/
int key_of(Square square) {
    return square.file * 10 + square.rank;
}

/*
{
  "責務": { "promotion_reach": "指定色の擬似合法な成る手を集める（玉を取る手は除く）" },
  "引数": { "position": "局面", "color": "成る側" },
  "戻り値": { "reach": "成れる手の集計" }
}
*/
PromotionReach promotion_reach(const Position& position, Color color) {
    const Position view = with_side_to_move(position, color);
    PromotionReach reach;
    for (const Move& move : shogi::generate_pseudo_legal_moves(view)) {
        if (move.is_drop() || !move.promote || view.at(move.to).type == PieceType::King) {
            continue;
        }
        ++reach.count;
        reach.froms.insert(key_of(*move.from));
        reach.tos.insert(key_of(move.to));
    }
    return reach;
}

/*
{
  "責務": { "is_promoted": "成駒かどうかを返す" },
  "引数": { "type": "駒種" },
  "戻り値": { "promoted": "成駒なら true" }
}
*/
bool is_promoted(PieceType type) {
    switch (type) {
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
    case PieceType::Horse:
    case PieceType::Dragon:
        return true;
    default:
        return false;
    }
}

/*
{
  "責務": { "loose_promoted": "敵の利きがあり味方の守りが無い成駒のマスを集める" },
  "引数": { "position": "局面", "owner": "成駒の持ち主" },
  "戻り値": { "keys": "該当するマス" }
}
*/
std::set<int> loose_promoted(const Position& position, Color owner) {
    std::set<int> keys;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            const Piece& piece = position.at(square);
            if (!piece.empty() && piece.color == owner && is_promoted(piece.type) &&
                shogi::is_square_attacked(position, square, shogi::opposite(owner)) &&
                !shogi::is_square_attacked(position, square, owner)) {
                keys.insert(key_of(square));
            }
        }
    }
    return keys;
}

/*
{
  "責務": { "require_legal": "手が合法手であることを確かめる" },
  "引数": { "position": "局面", "move": "確かめる手" },
  "戻り値": { "なし": "合法なら何もしない" },
  "エラー": { "invalid_argument": "合法手でない場合" }
}
*/
void require_legal(const Position& position, const Move& move) {
    const std::string usi = shogi::move_to_usi(move);
    for (const Move& legal : shogi::generate_legal_moves(position)) {
        if (shogi::move_to_usi(legal) == usi) {
            return;
        }
    }
    throw std::invalid_argument("move is not legal: " + usi);
}

/*
{
  "責務": { "find_candidate": "着手と同じ移動元と移動先の成り候補を返す" },
  "引数": { "candidates": "成り候補", "move": "着手" },
  "戻り値": { "candidate": "一致する候補。無ければ nullptr" }
}
*/
const PromotionCandidate* find_candidate(const std::vector<PromotionCandidate>& candidates, const Move& move) {
    if (move.is_drop()) {
        return nullptr;
    }
    for (const PromotionCandidate& candidate : candidates) {
        if (candidate.from == *move.from && candidate.to == move.to) {
            return &candidate;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "preference_fields": "設定のキーと値の参照を固定順に並べる（書き出しと読み込みで共有する）" },
  "引数": { "preference": "設定", "visit": "キーと値の参照を受ける関数" },
  "戻り値": { "なし": "visit を順に呼ぶ" }
}
*/
template <typename Preference, typename Visit> void preference_fields(Preference& preference, Visit visit) {
    visit("lambda", preference.lambda);
    for (std::size_t index = 0; index < kPromotedKindCount; ++index) {
        visit("piece_weight" + std::to_string(index), preference.piece_weights[index]);
    }
    visit("potential_horizon", preference.potential_horizon);
    visit("survival_horizon", preference.survival_horizon);
    visit("potential_weight", preference.potential_weight);
    visit("corridor_weight", preference.corridor_weight);
    visit("activity_weight", preference.activity_weight);
    visit("chain_weight", preference.chain_weight);
    visit("pressure_weight", preference.pressure_weight);
    visit("wave_weight", preference.wave_weight);
    visit("overextension_weight", preference.overextension_weight);
    visit("trap_weight", preference.trap_weight);
    visit("epsilon_promotion", preference.epsilon_promotion);
}

} // namespace

AntiPromotionReplyFeatures anti_promotion_reply_features(const Position& position, const Move& reply) {
    const Color replier = position.side_to_move();
    const Color mei = shogi::opposite(replier);
    const PromotionReach before = promotion_reach(position, mei);
    const Position after = position.after_move(reply);
    const bool capture = !position.at(reply.to).empty();
    const bool on_entry = before.tos.contains(key_of(reply.to));

    AntiPromotionReplyFeatures features;
    features.blockade = on_entry && !capture;
    features.interception = on_entry && shogi::is_square_attacked(after, reply.to, mei);
    features.exchange_before_promotion = capture && before.froms.contains(key_of(reply.to));
    const std::set<int> loose_before = loose_promoted(position, mei);
    const std::set<int> loose_after = loose_promoted(after, mei);
    features.traps_promoted_piece =
        std::any_of(loose_after.begin(), loose_after.end(), [&](int key) { return !loose_before.contains(key); });
    features.king_counterattack = shogi::is_in_check(after, mei);
    features.closes_corridor = promotion_reach(after, mei).count < before.count;
    return features;
}

std::optional<Move> select_anti_mei_move(const Position& position,
                                         const std::function<double(const Position&, Color)>& base_value) {
    std::optional<Move> best;
    double best_score = 0.0;
    for (const Move& move : shogi::generate_legal_moves(position)) {
        double score = anti_promotion_score(anti_promotion_reply_features(position, move));
        if (base_value) {
            score += base_value(position.after_move(move), position.side_to_move());
        }
        if (!best || score > best_score) {
            best = move;
            best_score = score;
        }
    }
    return best;
}

double promotion_preference_bonus(const Position& position, const Move& move, const PromotionPreference& preference) {
    validate_preference(preference);
    require_legal(position, move);
    PromotionUtilityTerms terms;
    if (move.promote) {
        const auto candidates = promotion_candidates(position);
        terms = promotion_utility_terms(position, *find_candidate(candidates, move), candidates, preference, true);
    } else {
        terms = plain_move_utility_terms(position, move, preference);
    }
    return preference.lambda * promotion_utility(terms);
}

std::string format_preference_component(const PromotionPreference& preference) {
    std::ostringstream out;
    out.precision(17);
    const char* separator = "";
    preference_fields(preference, [&](const std::string& key, const auto& value) {
        out << separator << key << '=' << value;
        separator = ";";
    });
    return out.str();
}

PromotionPreference parse_preference_component(std::string_view text) {
    std::vector<std::pair<std::string, std::string>> entries;
    std::istringstream in{std::string(text)};
    for (std::string entry; std::getline(in, entry, ';');) {
        const auto equal = entry.find('=');
        if (equal == std::string::npos) {
            throw std::invalid_argument("component entry has no '=': " + entry);
        }
        entries.emplace_back(entry.substr(0, equal), entry.substr(equal + 1));
    }

    PromotionPreference preference;
    std::size_t used = 0;
    preference_fields(preference, [&](const std::string& key, auto& value) {
        const auto matches = [&](const auto& entry) { return entry.first == key; };
        if (std::count_if(entries.begin(), entries.end(), matches) != 1) {
            throw std::invalid_argument("component key must appear once: " + key);
        }
        std::istringstream number(std::find_if(entries.begin(), entries.end(), matches)->second);
        if (!(number >> value) || number.peek() != std::char_traits<char>::eof()) {
            throw std::invalid_argument("component value is not a number: " + key);
        }
        ++used;
    });
    if (used != entries.size()) {
        throw std::invalid_argument("component has unknown keys");
    }
    validate_preference(preference);
    return preference;
}

std::vector<PromotionAdvice> advise_promotions(const Position& position, const PromotionPreference& preference) {
    validate_preference(preference);
    const auto candidates = promotion_candidates(position);
    std::vector<PromotionAdvice> out;
    for (const PromotionCandidate& candidate : candidates) {
        PromotionAdvice advice;
        advice.candidate = candidate;
        advice.promote_bonus =
            preference.lambda *
            promotion_utility(promotion_utility_terms(position, candidate, candidates, preference, true));
        if (candidate.nonpromote_move) {
            advice.nonpromote_bonus =
                preference.lambda *
                promotion_utility(promotion_utility_terms(position, candidate, candidates, preference, false));
        }
        advice.recommendation = choose_promotion(
            PromotionChoiceInput{advice.promote_bonus, advice.nonpromote_bonus, candidate.rule}, preference);
        advice.delta = promotion_delta(promotion_delta_features(position, candidate));
        advice.safe_entry_points =
            promotion_corridor_features(position, candidate.from, preference.potential_horizon).safe_entry_points;
        out.push_back(advice);
    }
    return out;
}

std::string position_detail_json(const Position& position, const PromotionPreference& preference,
                                 const IdentityCounters& counters) {
    const auto candidates = promotion_candidates(position);
    const auto advice = advise_promotions(position, preference);
    const double rate = optional_promotion_rate(counters);
    std::ostringstream out;
    out << "{\"sfen\":\"" << position.to_sfen() << "\",\"promoted_pieces\":[";
    const char* separator = "";
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (!piece.empty() && piece.color == position.side_to_move() && is_promoted(piece.type)) {
                out << separator << "{\"file\":" << int{file} << ",\"rank\":" << int{rank}
                    << ",\"type\":" << static_cast<int>(piece.type) << '}';
                separator = ",";
            }
        }
    }
    out << "],\"candidates\":[";
    separator = "";
    for (const PromotionAdvice& item : advice) {
        const PromotionCandidate& candidate = item.candidate;
        const CorridorFeatures corridor =
            promotion_corridor_features(position, candidate.from, preference.potential_horizon);
        const PromotionUtilityTerms terms = promotion_utility_terms(position, candidate, candidates, preference, true);
        MeiDetailReport report = build_detail_report(
            terms, promotion_corridor(corridor, preference),
            promotion_pressure(promotion_pressure_features(position, candidate, corridor, candidates.size()),
                               preference),
            terms.wave, rate);
        report.potential = promotion_potential(promotion_potential_probability(corridor), preference);
        out << separator << "{\"move\":\"" << shogi::move_to_usi(candidate.promote_move)
            << "\",\"mandatory\":" << (candidate.rule == PromotionRule::Mandatory ? "true" : "false")
            << ",\"recommend_promote\":"
            << (item.recommendation.decision == PromotionDecision::Promote ? "true" : "false")
            << ",\"promote_value\":" << item.promote_bonus << ",\"nonpromote_value\":" << item.nonpromote_bonus
            << ",\"delta\":" << item.delta << ",\"p_within_k\":" << promotion_potential_probability(corridor)
            << ",\"report\":" << detail_report_json(report) << '}';
        separator = ",";
    }
    out << "],\"optional_promotion_rate\":" << rate << '}';
    return out.str();
}

TagFacts promotion_tag_facts(const Position& position, const Move& move, const PromotionPreference& preference,
                             const std::optional<Move>& reply) {
    validate_preference(preference);
    require_legal(position, move);
    const Color mover = position.side_to_move();
    const Color enemy = shogi::opposite(mover);
    const Position after = position.after_move(move);
    const auto candidates = promotion_candidates(position);
    const PromotionCandidate* candidate = find_candidate(candidates, move);

    TagFacts facts;
    facts.opportunity = !candidates.empty();
    facts.promote_pair = std::any_of(candidates.begin(), candidates.end(), [](const PromotionCandidate& item) {
        return item.rule == PromotionRule::Optional;
    });
    facts.delta_present = move.promote && candidate != nullptr;
    if (!move.is_drop()) {
        facts.corridor_present =
            promotion_corridor_features(position, *move.from, preference.potential_horizon).zone_squares > 0;
        const bool zone = mover == Color::Black ? move.to.rank <= 3 : move.to.rank >= 7;
        const bool attacked = shogi::is_square_attacked(after, move.to, enemy);
        const bool defended = shogi::is_square_attacked(after, move.to, mover);
        facts.failed_entry = zone && attacked && !defended;
        facts.successful_entry = zone && !facts.failed_entry;
    }
    if (facts.delta_present) {
        facts.promotion_chain = promotion_utility_terms(position, *candidate, candidates, preference, true).chain > 0.0;
    }
    facts.promotion_wave = promotion_wave_features(position, candidates, preference).viable_candidates >= 2;
    if (reply) {
        require_legal(after, *reply);
        const bool recaptured = reply->to == move.to;
        facts.immediate_recapture = move.promote && recaptured;
        facts.surviving_promotion = move.promote && !recaptured;
        facts.anti_promotion_response = anti_promotion_score(anti_promotion_reply_features(after, *reply)) > 0.0;
    }
    return facts;
}

std::string promotion_dataset_record(const Position& position, const Move& move, const PromotionPreference& preference,
                                     const std::optional<Move>& reply) {
    const TagFacts facts = promotion_tag_facts(position, move, preference, reply);
    const auto candidates = promotion_candidates(position);
    const PromotionCandidate* candidate = find_candidate(candidates, move);
    std::string pair = "null";
    if (candidate && candidate->nonpromote_move) {
        pair = '"' + shogi::move_to_usi(move.promote ? *candidate->nonpromote_move : candidate->promote_move) + '"';
    }
    std::string out = "{\"sfen\":\"" + position.to_sfen() + "\",\"move\":\"" + shogi::move_to_usi(move) +
                      "\",\"pair\":" + pair + ",\"tags\":[";
    const char* separator = "";
    for (const DatasetTag tag : classify_dataset_tags(facts)) {
        out += separator;
        out += '"' + std::string(dataset_tag_name(tag)) + '"';
        separator = ",";
    }
    return out + "]}";
}

void register_mei_pure_references(kadoka::best::ParticipantRegistry& registry, std::string_view model_version) {
    const auto hash = [](const std::string& text) { return "sha256:" + kadoka::dataset::sha256_hex(text); };
    for (const PureReference reference :
         {PureReference::PromotionPreferenceV1, PureReference::PromotionCorridorV1, PureReference::PromotionPotentialV1,
          PureReference::PromotedActivityV1, PureReference::PromotionChainV1}) {
        kadoka::best::Participant participant;
        participant.kind = kadoka::best::ParticipantKind::classical;
        participant.family = "mei";
        participant.layer = kadoka::best::LayerType::raw;
        participant.model_id = std::string(pure_reference_name(reference));
        participant.model_version = std::string(model_version);
        participant.search_config_hash = hash(format_preference_component(make_pure_reference(reference)));
        participant.orchestrator_config_hash = hash("mei:decide_fixed:v2");
        participant.time_control_config_hash = hash("mei:candidate_budget_per_decision");
        participant.id = kadoka::best::participant_id(participant);
        registry.register_participant(std::move(participant));
    }
}

} // namespace kadoka::mei
