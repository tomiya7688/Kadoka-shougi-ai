#include "kadoka/mei/mei_decision.hpp"

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/mei/core_adapter.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::mei {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::Position;

/*
{
  "責務": { "DecisionUnit": "着手決定で1回に評価する単位（成り候補の組、または単独の手）を表す" },
  "フィールド": {
    "first_index": "合法手の中で最初に現れる位置（同点と順序の安定化に使う）",
    "candidate": "成り候補の組。単独の手なら empty",
    "move": "単独の手。成り候補なら使わない"
  }
}
*/
struct DecisionUnit {
    std::size_t first_index = 0;
    std::optional<PromotionCandidate> candidate{};
    Move move{};
};

/*
{
  "責務": { "UnitResult": "1単位の評価結果（選んだ手・値・trace）を表す" },
  "フィールド": {
    "move": "その単位で選んだ手",
    "entry": "trace に残す1候補の結果"
  }
}
*/
struct UnitResult {
    Move move{};
    double value = 0.0;
    MeiTraceEntry entry{};
};

/*
{
  "責務": {
    "mix": "seed と位置から、順序を決める擬似乱数の値を作る（splitmix64）"
  },
  "引数": {
    "x": "混ぜる値"
  },
  "戻り値": [
    "混ぜた64ビットの値"
  ],
  "処理": [
    "1: 加算定数を足す",
    "2: 上位と下位のビットを混ぜる固定の乗算を2回行う"
  ]
}
*/
std::uint64_t mix(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

/*
{
  "責務": {
    "make_units": "合法手を、成り候補の組と単独の手の単位に分ける"
  },
  "引数": {
    "legal": "合法手の一覧",
    "candidates": "成り候補の一覧"
  },
  "戻り値": [
    "評価単位の一覧（合法手の生成順）"
  ],
  "処理": [
    "1: 成る手は同じ移動元と移動先の候補を単位にする",
    "2: 候補の成らない手は候補の単位に含める",
    "3: それ以外は単独の手にする"
  ],
  "補足": [
    "成る手に対応する候補が無い場合は単独の手として扱う"
  ]
}
*/
std::vector<DecisionUnit> make_units(const std::vector<Move>& legal,
                                     const std::vector<PromotionCandidate>& candidates) {
    std::vector<DecisionUnit> units;
    for (std::size_t index = 0; index < legal.size(); ++index) {
        const Move& move = legal[index];
        if (!move.is_drop()) {
            const auto found =
                std::find_if(candidates.begin(), candidates.end(), [&](const PromotionCandidate& candidate) {
                    return candidate.from == *move.from && candidate.to == move.to;
                });
            if (move.promote && found != candidates.end()) {
                units.push_back(DecisionUnit{index, *found, move});
                continue;
            }
            // 成らない手で候補の組に含まれるものは、候補の単位で扱う
            if (!move.promote && found != candidates.end()) {
                continue;
            }
        }
        units.push_back(DecisionUnit{index, std::nullopt, move});
    }
    return units;
}

/*
{
  "責務": {
    "evaluate_move": "手を適用した後の局面の MeiValue を計算する"
  },
  "引数": {
    "position": "指す前の局面",
    "move": "適用する手",
    "terms": "PromotionUtility の各項",
    "wave_before": "指す前の成りの波の入力",
    "request": "評価器と重み"
  },
  "戻り値": [
    "MeiValue"
  ],
  "処理": [
    "1: 手を適用して手番側の局面を得る",
    "2: WinValue と致命的な危険を評価器から得て、波の増分を項に足す",
    "3: 効用を計算して MeiValue にする"
  ],
  "エラー": [
    "Core の例外や評価器の不正値（非有限）は呼び出し側へ送出"
  ]
}
*/
double evaluate_move(const Position& position, const Move& move, PromotionUtilityTerms terms,
                     const WaveFeatures& wave_before, const MeiDecisionRequest& request) {
    const Color mover = position.side_to_move();
    const Position next = position.after_move(move);
    const double win = request.win_value(next, mover);
    const double risk = request.catastrophic_risk(next, mover);
    // 波の重みが0（Pure参照など）のときは、着手後の探索を省く
    if (request.preference.wave_weight > 0.0) {
        terms.wave = promotion_wave_gain(wave_before, wave_of(after_move_for_mover(position, move), request.preference),
                                         request.preference);
    }
    return mei_value(win, promotion_utility(terms), risk, request.preference);
}

/*
{
  "責務": {
    "evaluate_unit": "1つの評価単位を評価し、選んだ手と trace を作る"
  },
  "引数": {
    "position": "指す前の局面",
    "unit": "評価単位",
    "candidates": "局面の全成り候補",
    "request": "固定条件の入力",
    "wave_before": "指す前の成りの波の入力",
    "counters": "identity の集計"
  },
  "戻り値": [
    "選んだ手・値・trace"
  ],
  "処理": [
    "1: 候補の単位は成る手と成らない手の値を作り choose_promotion で決める",
    "2: 単独の手は通常の着手として評価する",
    "3: 結果を trace にする"
  ],
  "補足": [
    "強制成りは mandatory として記録し、任意の決定の母数に入れない"
  ]
}
*/
UnitResult evaluate_unit(const Position& position, const DecisionUnit& unit,
                         const std::vector<PromotionCandidate>& candidates, const MeiDecisionRequest& request,
                         const WaveFeatures& wave_before, IdentityCounters& counters) {
    UnitResult result;
    if (!unit.candidate) {
        const PromotionUtilityTerms terms = plain_move_utility_terms(position, unit.move, request.preference);
        result.move = unit.move;
        result.value = evaluate_move(position, unit.move, terms, wave_before, request);
        result.entry.move = shogi::move_to_usi(unit.move);
        result.entry.value = result.value;
        result.entry.rule = PromotionRule::None;
        result.entry.decision = PromotionDecision::NonPromote;
        return result;
    }

    const PromotionCandidate& candidate = *unit.candidate;
    const PromotionUtilityTerms promote_terms =
        promotion_utility_terms(position, candidate, candidates, request.preference, true);
    const double value_promote = evaluate_move(position, candidate.promote_move, promote_terms, wave_before, request);
    double value_nonpromote = 0.0;
    if (candidate.nonpromote_move) {
        const PromotionUtilityTerms plain_terms =
            promotion_utility_terms(position, candidate, candidates, request.preference, false);
        value_nonpromote = evaluate_move(position, *candidate.nonpromote_move, plain_terms, wave_before, request);
    }

    const PromotionChoice choice =
        choose_promotion(PromotionChoiceInput{value_promote, value_nonpromote, candidate.rule}, request.preference);
    record_choice(counters, choice, true);

    const bool promoted = choice.decision == PromotionDecision::Promote;
    result.move = promoted ? candidate.promote_move : *candidate.nonpromote_move;
    result.value = promoted ? value_promote : value_nonpromote;
    result.entry.move = shogi::move_to_usi(result.move);
    result.entry.value = result.value;
    result.entry.rule = candidate.rule;
    result.entry.decision = choice.decision;
    result.entry.mandatory = choice.mandatory;
    result.entry.optional_decision = choice.optional_decision;
    return result;
}

/*
{
  "責務": {
    "config_hash": "構成の正規化文字列から sha256:接頭辞つきの構成ハッシュを作る"
  },
  "引数": {
    "canonical": "正規化した構成の文字列"
  },
  "戻り値": {
    "sha256": "接頭辞を含む構成ハッシュ"
  },
  "処理": [
    "1: SHA-256 の16進表記を得る",
    "2: 接頭辞を付ける"
  ]
}
*/
std::string config_hash(const std::string& canonical) {
    return "sha256:" + kadoka::dataset::sha256_hex(canonical);
}

/*
{
  "責務": {
    "canonical_preference": "重みと地平線を、登録用の固定の文字列にする"
  },
  "引数": {
    "preference": "重みと地平線"
  },
  "戻り値": [
    "キー順に並んだ文字列"
  ],
  "処理": [
    "1: 各項目を固定の名前で並べる",
    "2: 浮動小数点は有効桁17桁で書く"
  ]
}
*/
std::string canonical_preference(const PromotionPreference& preference) {
    std::ostringstream out;
    out.precision(17);
    out << "lambda=" << preference.lambda;
    for (std::size_t index = 0; index < kPromotedKindCount; ++index) {
        out << ";piece_weight" << index << "=" << preference.piece_weights[index];
    }
    out << ";potential_horizon=" << preference.potential_horizon;
    out << ";survival_horizon=" << preference.survival_horizon;
    out << ";potential_weight=" << preference.potential_weight;
    out << ";corridor_weight=" << preference.corridor_weight;
    out << ";activity_weight=" << preference.activity_weight;
    out << ";chain_weight=" << preference.chain_weight;
    out << ";pressure_weight=" << preference.pressure_weight;
    out << ";wave_weight=" << preference.wave_weight;
    out << ";overextension_weight=" << preference.overextension_weight;
    out << ";trap_weight=" << preference.trap_weight;
    out << ";epsilon_promotion=" << preference.epsilon_promotion;
    return out.str();
}

/*
{
  "責務": { "register_preference": "1つの重みを鳴の個体として登録する" },
  "処理": [
    "1: 種別と家系と版を入れる",
    "2: 構成のハッシュと再現可能な ID を作って登録する"
  ],
  "引数": { "registry": "登録先", "model_version": "版", "model_id": "個体名", "preference": "重みと地平線" },
  "戻り値": { "なし": "registry を更新する" },
  "エラー": { "invalid_argument": "Registry の検査に失敗した場合" }
}
*/
void register_preference(kadoka::best::ParticipantRegistry& registry, std::string_view model_version,
                         const std::string& model_id, const PromotionPreference& preference) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = "mei";
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = model_id;
    participant.model_version = std::string(model_version);
    participant.search_config_hash = config_hash(canonical_preference(preference));
    participant.orchestrator_config_hash = config_hash("mei:decide_fixed:v2");
    participant.time_control_config_hash = config_hash("mei:candidate_budget_per_decision");
    participant.id = kadoka::best::participant_id(participant);
    registry.register_participant(std::move(participant));
}

} // namespace

/*
{
  "責務": {
    "decide_fixed": "固定条件（局面・予算・seed・version）で鳴の着手を1つ決める"
  },
  "処理": [
    "1: 入力を検査する",
    "2: 終局・合法手なしを先に判定する",
    "3: 合法手を単位に分け、seed の順に並べる",
    "4: 予算と取消の範囲で順に評価し、最大の値を選ぶ"
  ],
  "引数": {
    "position": "指す側の局面",
    "request": "固定条件の入力"
  },
  "戻り値": {
    "MeiDecision": "着手・停止理由・trace・identity の集計"
  },
  "エラー": [
    "preference が不正、評価器が空、candidate_budget が0の場合は invalid_argument"
  ],
  "補足": [
    "同点は先に評価された単位を残す。評価順は seed で決まる"
  ]
}
*/
MeiDecision decide_fixed(const Position& position, const MeiDecisionRequest& request) {
    validate_preference(request.preference);
    if (!request.win_value || !request.catastrophic_risk) {
        throw std::invalid_argument("win_value and catastrophic_risk must be set");
    }
    if (request.candidate_budget == 0) {
        throw std::invalid_argument("candidate_budget must be at least 1");
    }

    MeiDecision decision;
    decision.version = request.version;

    const auto terminal = shogi::adjudicate_terminal_position(position);
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        decision.stop_reason = MeiStopReason::Terminal;
        return decision;
    }
    const std::vector<Move> legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        decision.stop_reason = MeiStopReason::NoCandidates;
        return decision;
    }

    const std::vector<PromotionCandidate> candidates = promotion_candidates(position);
    std::vector<DecisionUnit> units = make_units(legal, candidates);
    // 評価順は seed と位置から決める。同じ入力なら同じ順になる
    std::stable_sort(units.begin(), units.end(), [&](const DecisionUnit& lhs, const DecisionUnit& rhs) {
        return mix(request.seed ^ mix(lhs.first_index + 1)) < mix(request.seed ^ mix(rhs.first_index + 1));
    });

    const WaveFeatures wave_before =
        request.preference.wave_weight > 0.0 ? wave_of(position, request.preference) : WaveFeatures{};

    std::optional<double> best_value;
    std::size_t evaluated = 0;
    for (const DecisionUnit& unit : units) {
        if (request.is_cancelled && request.is_cancelled()) {
            decision.stop_reason = MeiStopReason::Cancelled;
            break;
        }
        if (evaluated >= request.candidate_budget) {
            decision.stop_reason = MeiStopReason::BudgetExhausted;
            break;
        }
        ++evaluated;
        UnitResult result = evaluate_unit(position, unit, candidates, request, wave_before, decision.counters);
        decision.trace.push_back(result.entry);
        // 同点は先に評価した単位を残すため、厳密な大小で比べる
        if (!best_value || result.value > *best_value) {
            best_value = result.value;
            decision.move = result.move;
        }
    }
    return decision;
}

/*
{
  "責務": { "register_mei_presets": "鳴の3プリセットを ParticipantRegistry に登録する" },
  "処理": ["1: プリセットごとに register_preference を呼ぶ"],
  "引数": { "registry": "登録先", "model_version": "鳴のバージョン表記" },
  "エラー": { "invalid_argument": "登録の検査に失敗した場合（Registry の例外）" },
  "補足": ["model_id は mei- と preset 名"]
}
*/
void register_mei_presets(kadoka::best::ParticipantRegistry& registry, std::string_view model_version) {
    for (const Preset preset : {Preset::Light, Preset::Standard, Preset::Obsessed}) {
        register_preference(registry, model_version, "mei-" + std::string(preset_name(preset)), make_preset(preset));
    }
}

/*
{
  "責務": { "register_mei_pure_references": "鳴のPure参照5種を ParticipantRegistry に登録する" },
  "処理": [
    "1: 参照ごとに個体を組み立てる",
    "2: 構成のハッシュから再現可能な ID を作って登録する"
  ],
  "引数": { "registry": "登録先", "model_version": "鳴のバージョン表記" },
  "戻り値": { "なし": "registry を更新する" },
  "エラー": { "invalid_argument": "同じ版の再登録など、Registry の検査に失敗した場合" }
}
*/
void register_mei_pure_references(kadoka::best::ParticipantRegistry& registry, std::string_view model_version) {
    for (const PureReference reference :
         {PureReference::PromotionPreferenceV1, PureReference::PromotionCorridorV1, PureReference::PromotionPotentialV1,
          PureReference::PromotedActivityV1, PureReference::PromotionChainV1}) {
        register_preference(registry, model_version, std::string(pure_reference_name(reference)),
                            make_pure_reference(reference));
    }
}

} // namespace kadoka::mei
