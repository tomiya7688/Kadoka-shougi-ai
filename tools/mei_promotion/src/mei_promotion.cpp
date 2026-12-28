#include "kadoka/mei/mei_promotion.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::mei {

namespace {

/*
{
  "責務": {
    "require_finite": "値が有限かを確認し、非有限なら invalid_argument を投げる"
  },
  "処理": [
    "1: std::isfinite で確認する",
    "2: 失敗なら項目名を含む例外を投げる"
  ],
  "引数": {
    "value": "確認する値",
    "name": "項目名（エラー文に使う）"
  },
  "戻り値": [
    "なし"
  ]
}
*/
void require_finite(const double value, const char* name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(std::string(name) + " は有限の値である必要があります");
}

/*
{
  "責務": {
    "require_non_negative": "値が有限かつ0以上かを確認する"
  },
  "処理": [
    "1: 有限かを確認する",
    "2: 0未満なら例外を投げる"
  ],
  "引数": {
    "value": "確認する値",
    "name": "項目名"
  },
  "戻り値": [
    "なし"
  ]
}
*/
void require_non_negative(const double value, const char* name) {
    require_finite(value, name);
    if (value < 0.0)
        throw std::invalid_argument(std::string(name) + " は0以上である必要があります");
}

/*
{
  "責務": {
    "require_count": "件数が0以上かを確認する"
  },
  "処理": [
    "1: 0未満なら例外を投げる"
  ],
  "引数": {
    "value": "件数",
    "name": "項目名"
  },
  "戻り値": [
    "なし"
  ]
}
*/
void require_count(const int value, const char* name) {
    if (value < 0)
        throw std::invalid_argument(std::string(name) + " は0以上の件数である必要があります");
}

/*
{
  "責務": {
    "clamp01": "値を0以上1以下に丸める（有限であることは呼び出し側で確認済みとする）"
  },
  "処理": [
    "1: 0未満を0に、1超を1にする"
  ],
  "引数": {
    "value": "丸める値"
  },
  "戻り値": {
    "double": "[0,1] の値"
  }
}
*/
double clamp01(const double value) {
    return std::clamp(value, 0.0, 1.0);
}

/*
{
  "責務": {
    "require_probability": "値が有限かつ[0,1]の範囲かを確認する"
  },
  "処理": [
    "1: 有限かを確認する",
    "2: 0〜1の範囲かを確認する"
  ],
  "引数": {
    "value": "確認する確率",
    "name": "項目名"
  },
  "戻り値": [
    "なし"
  ]
}
*/
void require_probability(const double value, const char* name) {
    require_finite(value, name);
    if (value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " は0以上1以下である必要があります");
}

/*
{
  "責務": {
    "piece_index": "成駒種別を配列の添字に変換する"
  },
  "処理": [
    "1: 範囲外なら例外を投げる",
    "2: 添字を返す"
  ],
  "引数": {
    "kind": "成駒の種類"
  },
  "戻り値": {
    "std": ":size_t: piece_weights の添字"
  },
  "エラー": [
    "範囲外の種類は invalid_argument"
  ]
}
*/
std::size_t piece_index(const PromotedKind kind) {
    const auto index = static_cast<std::size_t>(kind);
    if (index >= kPromotedKindCount)
        throw std::invalid_argument("未知の成駒種別です");
    return index;
}

/*
{
  "責務": {
    "standard_piece_weights": "標準の成駒種別の重みを返す（と金・成香・成桂・成銀・竜・馬の順）"
  },
  "引数": [
    "なし"
  ],
  "戻り値": {
    "std": ":array<double, kPromotedKindCount>: 標準の重み"
  }
}
*/
std::array<double, kPromotedKindCount> standard_piece_weights() {
    // 竜と馬は、成りの価値が大きいので重く見る。成銀は銀の利きを失うので軽めにする
    return {1.0, 0.9, 0.9, 1.1, 3.0, 2.4};
}

} // namespace

/*
{
  "責務": {
    "make_preset": "指定したプリセットの PromotionPreference を返す（LIGHT・STANDARD・OBSESSED）"
  },
  "処理": [
    "1: プリセットごとの重みと地平線を選ぶ",
    "2: validate_preference で検査して返す"
  ],
  "引数": {
    "preset": "選ぶプリセット"
  },
  "戻り値": {
    "PromotionPreference": "検査済みの重み"
  },
  "エラー": [
    "不明なプリセット値は invalid_argument"
  ]
}
*/
PromotionPreference make_preset(const Preset preset) {
    PromotionPreference preference;
    preference.piece_weights = standard_piece_weights();
    preference.survival_horizon = 3;
    preference.activity_weight = 0.5;
    preference.pressure_weight = 0.4;
    preference.wave_weight = 0.6;
    preference.corridor_weight = 0.5;
    preference.chain_weight = 0.8;
    preference.overextension_weight = 0.8;
    preference.trap_weight = 1.0;

    switch (preset) {
    case Preset::Light:
        // 成りを軽く見る。成りの嗜好が通常評価を大きく崩さない
        preference.lambda = 0.3;
        preference.potential_horizon = 3;
        preference.potential_weight = 0.4;
        preference.epsilon_promotion = 0.02;
        preference.activity_weight = 0.3;
        preference.corridor_weight = 0.3;
        preference.chain_weight = 0.4;
        preference.pressure_weight = 0.2;
        preference.wave_weight = 0.3;
        preference.overextension_weight = 0.5;
        preference.trap_weight = 0.6;
        break;
    case Preset::Standard:
        // 公式の既定。成りを強く評価しつつ、重大な危険は別の項で引く
        preference.lambda = 1.0;
        preference.potential_horizon = 4;
        preference.potential_weight = 0.6;
        preference.epsilon_promotion = 0.05;
        break;
    case Preset::Obsessed:
        // 成りを最優先する。境界の強さを測るための設定
        preference.lambda = 2.0;
        preference.piece_weights = {1.2, 1.1, 1.1, 1.3, 3.5, 3.0};
        preference.potential_horizon = 5;
        preference.potential_weight = 0.8;
        preference.epsilon_promotion = 0.10;
        preference.chain_weight = 1.2;
        preference.wave_weight = 0.9;
        preference.corridor_weight = 0.8;
        preference.activity_weight = 0.7;
        preference.pressure_weight = 0.6;
        preference.overextension_weight = 0.6;
        preference.trap_weight = 0.8;
        break;
    default:
        throw std::invalid_argument("未知のプリセットです");
    }
    validate_preference(preference);
    return preference;
}

/*
{
  "責務": {
    "make_pure_reference": "Pure参照実装の PromotionPreference を返す。指定した評価項だけ重みが1で他は0"
  },
  "処理": [
    "1: lambda=1 と標準の成駒重みで基礎を作り、他の評価項は0にする",
    "2: 参照名に対応する評価項の重みだけを1にする"
  ],
  "引数": {
    "reference": "Pure参照の名前"
  },
  "戻り値": {
    "PromotionPreference": "参照の重み"
  },
  "エラー": [
    "不明な参照名は invalid_argument"
  ]
}
*/
PromotionPreference make_pure_reference(const PureReference reference) {
    PromotionPreference preference;
    preference.lambda = 1.0;
    preference.piece_weights = standard_piece_weights();
    preference.potential_horizon = 4;
    preference.survival_horizon = 3;
    preference.epsilon_promotion = 0.05;

    switch (reference) {
    case PureReference::PromotionPreferenceV1:
        // 成りの嗜好そのもの（成駒の重みと許容差）だけを使う
        break;
    case PureReference::PromotionCorridorV1:
        preference.corridor_weight = 1.0;
        break;
    case PureReference::PromotionPotentialV1:
        preference.potential_weight = 1.0;
        break;
    case PureReference::PromotedActivityV1:
        preference.activity_weight = 1.0;
        break;
    case PureReference::PromotionChainV1:
        preference.chain_weight = 1.0;
        break;
    default:
        throw std::invalid_argument("未知のPure参照です");
    }
    validate_preference(preference);
    return preference;
}

/*
{
  "責務": {
    "validate_preference": "PromotionPreference の値が範囲内かを検査する"
  },
  "処理": [
    "1: lambda・epsilon・各重みが有限かつ0以上かを確認する",
    "2: 地平線が1以上かを確認する"
  ],
  "引数": {
    "preference": "検査する重み"
  },
  "戻り値": [
    "なし"
  ],
  "エラー": [
    "範囲外または非有限の値は invalid_argument"
  ]
}
*/
void validate_preference(const PromotionPreference& preference) {
    require_non_negative(preference.lambda, "lambda");
    require_non_negative(preference.epsilon_promotion, "epsilon_promotion");
    for (const double weight : preference.piece_weights)
        require_non_negative(weight, "piece_weights");
    require_non_negative(preference.potential_weight, "potential_weight");
    require_non_negative(preference.corridor_weight, "corridor_weight");
    require_non_negative(preference.activity_weight, "activity_weight");
    require_non_negative(preference.chain_weight, "chain_weight");
    require_non_negative(preference.pressure_weight, "pressure_weight");
    require_non_negative(preference.wave_weight, "wave_weight");
    require_non_negative(preference.overextension_weight, "overextension_weight");
    require_non_negative(preference.trap_weight, "trap_weight");
    if (preference.potential_horizon < 1 || preference.survival_horizon < 1)
        throw std::invalid_argument("地平線は1以上である必要があります");
}

/*
{
  "責務": {
    "preset_name": "プリセットの表示名を返す"
  },
  "引数": {
    "preset": "プリセット"
  },
  "戻り値": {
    "std": ":string_view: LIGHT・STANDARD・OBSESSED のいずれか"
  }
}
*/
std::string_view preset_name(const Preset preset) {
    switch (preset) {
    case Preset::Light:
        return "LIGHT";
    case Preset::Standard:
        return "STANDARD";
    case Preset::Obsessed:
        return "OBSESSED";
    default:
        throw std::invalid_argument("未知のプリセットです");
    }
}

/*
{
  "責務": {
    "pure_reference_name": "Pure参照の名前を返す"
  },
  "引数": {
    "reference": "Pure参照"
  },
  "戻り値": {
    "std": ":string_view: pure_promotion_preference_v1 などの名前"
  }
}
*/
std::string_view pure_reference_name(const PureReference reference) {
    switch (reference) {
    case PureReference::PromotionPreferenceV1:
        return "pure_promotion_preference_v1";
    case PureReference::PromotionCorridorV1:
        return "pure_promotion_corridor_v1";
    case PureReference::PromotionPotentialV1:
        return "pure_promotion_potential_v1";
    case PureReference::PromotedActivityV1:
        return "pure_promoted_activity_v1";
    case PureReference::PromotionChainV1:
        return "pure_promotion_chain_v1";
    default:
        throw std::invalid_argument("未知のPure参照です");
    }
}

/*
{
  "責務": {
    "promotion_delta": "成る前後の機能差（PromotionDelta）を計算する"
  },
  "処理": [
    "1: 入力が有限かを確認する",
    "2: 各増分の和から失う元の利きを引く"
  ],
  "引数": {
    "features": "機能差の入力"
  },
  "戻り値": {
    "double": "PromotionDelta"
  },
  "エラー": [
    "非有限の入力は invalid_argument"
  ]
}
*/
double promotion_delta(const PromotionDeltaFeatures& features) {
    require_finite(features.mobility_gain, "mobility_gain");
    require_finite(features.control_gain, "control_gain");
    require_finite(features.tactical_gain, "tactical_gain");
    require_finite(features.king_pressure_gain, "king_pressure_gain");
    require_finite(features.survival_gain, "survival_gain");
    require_finite(features.lost_native_movement, "lost_native_movement");
    return features.mobility_gain + features.control_gain + features.tactical_gain + features.king_pressure_gain +
           features.survival_gain - features.lost_native_movement;
}

/*
{
  "責務": {
    "realized_promotion_value": "成駒1枚の実現価値を、種別ごとの重みで返す（成駒は同価値ではない）"
  },
  "引数": {
    "kind": "成駒の種類",
    "preference": "重み"
  },
  "戻り値": {
    "double": "種別の重み"
  }
}
*/
double realized_promotion_value(const PromotedKind kind, const PromotionPreference& preference) {
    return preference.piece_weights[piece_index(kind)];
}

/*
{
  "責務": {
    "promotion_potential": "成り機会（k手以内に成れる確率）を重みつきで評価する"
  },
  "処理": [
    "1: 確率が有限かを確認する",
    "2: 0〜1に丸める",
    "3: potential_weight を掛ける"
  ],
  "引数": {
    "p_within_k": "k手以内に成れる確率",
    "preference": "重み"
  },
  "戻り値": {
    "double": "PromotionPotential"
  },
  "エラー": [
    "非有限の確率は invalid_argument"
  ]
}
*/
double promotion_potential(const double p_within_k, const PromotionPreference& preference) {
    require_finite(p_within_k, "p_within_k");
    return clamp01(p_within_k) * preference.potential_weight;
}

/*
{
  "責務": {
    "promotion_corridor": "成りへの道（侵入路）を評価する"
  },
  "処理": [
    "1: 件数が0以上かを確認する",
    "2: 安全な侵入と強制成りと守られたマスを加点し、遮断と犠牲を減点する",
    "3: 到達可能マス数で正規化し corridor_weight を掛ける"
  ],
  "引数": {
    "corridor": "侵入路の集計",
    "preference": "重み"
  },
  "戻り値": {
    "double": "PromotionCorridor の値"
  },
  "エラー": [
    "負の件数は invalid_argument"
  ]
}
*/
double promotion_corridor(const CorridorFeatures& corridor, const PromotionPreference& preference) {
    require_count(corridor.reachable_squares, "reachable_squares");
    require_count(corridor.defended_squares, "defended_squares");
    require_count(corridor.blocked_squares, "blocked_squares");
    require_count(corridor.sacrifice_required_squares, "sacrifice_required_squares");
    require_count(corridor.forced_promotion_squares, "forced_promotion_squares");
    require_count(corridor.safe_entry_points, "safe_entry_points");

    const double gain =
        corridor.safe_entry_points + corridor.forced_promotion_squares + 0.5 * corridor.defended_squares;
    const double loss = corridor.blocked_squares + 0.5 * corridor.sacrifice_required_squares;
    // 到達可能マスが0のときも割り算できるように1で下限を置く
    const double denominator = std::max(1, corridor.reachable_squares);
    return (gain - loss) / denominator * preference.corridor_weight;
}

/*
{
  "責務": {
    "promotion_pressure": "相手に侵入阻止・駒交換・守備後退を強いる圧力（PromotionThreatValue）を評価する"
  },
  "処理": [
    "1: 入力が有限かを確認する",
    "2: 信憑性・守備コスト・支配・別の脅しを加算する",
    "3: pressure_weight を掛ける"
  ],
  "引数": {
    "pressure": "圧力の入力",
    "preference": "重み"
  },
  "戻り値": {
    "double": "PromotionThreatValue"
  },
  "エラー": [
    "非有限の入力や負の値は invalid_argument"
  ]
}
*/
double promotion_pressure(const PressureFeatures& pressure, const PromotionPreference& preference) {
    require_probability(pressure.threat_credibility, "threat_credibility");
    require_non_negative(pressure.opponent_defense_cost, "opponent_defense_cost");
    require_non_negative(pressure.territory_gain, "territory_gain");
    require_non_negative(pressure.alternative_threats, "alternative_threats");
    const double sum = pressure.threat_credibility + pressure.opponent_defense_cost + pressure.territory_gain +
                       pressure.alternative_threats;
    return sum * preference.pressure_weight;
}

/*
{
  "責務": {
    "promoted_activity": "成った後の活動（成っただけで満足しない評価）を計算する"
  },
  "処理": [
    "1: 入力が0以上かを確認する",
    "2: 5つの活動項を加算する",
    "3: activity_weight を掛ける"
  ],
  "引数": {
    "activity": "活動の入力",
    "preference": "重み"
  },
  "戻り値": {
    "double": "PromotedActivity"
  },
  "エラー": [
    "負または非有限の入力は invalid_argument"
  ]
}
*/
double promoted_activity(const ActivityFeatures& activity, const PromotionPreference& preference) {
    require_non_negative(activity.mobility, "mobility");
    require_non_negative(activity.enemy_camp_control, "enemy_camp_control");
    require_non_negative(activity.king_pressure, "king_pressure");
    require_non_negative(activity.capture_potential, "capture_potential");
    require_non_negative(activity.support_connectivity, "support_connectivity");
    const double sum = activity.mobility + activity.enemy_camp_control + activity.king_pressure +
                       activity.capture_potential + activity.support_connectivity;
    return sum * preference.activity_weight;
}

/*
{
  "責務": {
    "promotion_survival": "成駒が k 手後も残る確率を 0〜1 に丸める"
  },
  "引数": {
    "p_survive_k": "生存確率"
  },
  "戻り値": {
    "double": "0〜1 に丸めた生存確率"
  },
  "エラー": [
    "非有限の確率は invalid_argument"
  ]
}
*/
double promotion_survival(const double p_survive_k) {
    require_finite(p_survive_k, "p_survive_k");
    return clamp01(p_survive_k);
}

/*
{
  "責務": {
    "promotion_chain": "現在の成りが次の成りを助ける期待数を重みつきで評価する"
  },
  "処理": [
    "1: 期待数が有限かを確認する",
    "2: 負の期待数は0に丸める",
    "3: chain_weight を掛ける"
  ],
  "引数": {
    "expected_future_promotions": "期待される次の成りの数",
    "preference": "重み"
  },
  "戻り値": {
    "double": "PromotionChain"
  },
  "エラー": [
    "非有限の期待数は invalid_argument"
  ]
}
*/
double promotion_chain(const double expected_future_promotions, const PromotionPreference& preference) {
    require_finite(expected_future_promotions, "expected_future_promotions");
    return std::max(0.0, expected_future_promotions) * preference.chain_weight;
}

/*
{
  "責務": {
    "promotion_overextension": "敵陣で動けない成駒を作る過伸びの罰を計算する"
  },
  "処理": [
    "1: 動けない成駒の数が0以上かを確認する",
    "2: overextension_weight を掛ける"
  ],
  "引数": {
    "immobile_promoted": "敵陣で動けない成駒の数",
    "preference": "重み"
  },
  "戻り値": {
    "double": "罰の大きさ（正）"
  },
  "エラー": [
    "負の数は invalid_argument"
  ]
}
*/
double promotion_overextension(const int immobile_promoted, const PromotionPreference& preference) {
    require_count(immobile_promoted, "immobile_promoted");
    return static_cast<double>(immobile_promoted) * preference.overextension_weight;
}

/*
{
  "責務": {
    "promotion_wave": "複数駒を順に敵陣へ送る成りの波を評価する"
  },
  "処理": [
    "1: 件数と過負荷が0以上かを確認する",
    "2: 候補・重なり・過負荷・相乗効果を加算する",
    "3: wave_weight を掛ける"
  ],
  "引数": {
    "wave": "波の入力",
    "preference": "重み"
  },
  "戻り値": {
    "double": "PromotionWaveValue"
  },
  "エラー": [
    "負または非有限の入力は invalid_argument"
  ]
}
*/
double promotion_wave(const WaveFeatures& wave, const PromotionPreference& preference) {
    require_count(wave.viable_candidates, "viable_candidates");
    require_count(wave.corridor_overlap, "corridor_overlap");
    require_count(wave.defender_overload, "defender_overload");
    require_non_negative(wave.chain_synergy, "chain_synergy");
    const double sum = wave.viable_candidates + wave.corridor_overlap + wave.defender_overload + wave.chain_synergy;
    return sum * preference.wave_weight;
}

/*
{
  "責務": { "promotion_wave_gain": "着手で増えた成りの波を、敵陣のマス数で正規化して評価する" },
  "処理": [
    "1: 前後の入力を検査して、正規化した大きさを作る",
    "2: 増分を0以上に切り詰めて wave_weight を掛ける"
  ],
  "引数": { "before": "着手前の波の入力", "after": "着手後の波の入力", "preference": "wave_weight を使う" },
  "戻り値": { "gain": "0以上の増分の評価" },
  "エラー": { "invalid_argument": "入力の数が負、または chain_synergy が非有限の場合" }
}
*/
double promotion_wave_gain(const WaveFeatures& before, const WaveFeatures& after,
                           const PromotionPreference& preference) {
    const auto size = [](const WaveFeatures& wave) {
        require_count(wave.viable_candidates, "viable_candidates");
        require_count(wave.corridor_overlap, "corridor_overlap");
        require_count(wave.defender_overload, "defender_overload");
        require_non_negative(wave.chain_synergy, "chain_synergy");
        // 敵陣は9筋×3段の27マス。マス数の項が候補駒数を圧倒しないように割る
        constexpr double kZoneSquares = 27.0;
        return wave.viable_candidates +
               (wave.corridor_overlap + wave.defender_overload + wave.chain_synergy) / kZoneSquares;
    };
    return std::max(0.0, size(after) - size(before)) * preference.wave_weight;
}

/*
{
  "責務": { "record_census": "成駒・侵入の数を identity metrics へ1手分加える" },
  "処理": ["1: 侵入の有無と2枚以上の鎖の有無を数える"],
  "引数": { "counters": "加える先の集計", "census": "局面の数" },
  "戻り値": { "なし": "counters を更新する" }
}
*/
void record_census(IdentityCounters& counters, const PromotionCensus& census) {
    if (census.zone_pieces > 0)
        ++counters.zone_occupancy_plies;
    if (census.longest_chain >= 2)
        ++counters.promotion_chains;
}

/*
{
  "責務": {
    "promotion_utility": "PromotionUtility を各項の和と罰の差として計算する"
  },
  "処理": [
    "0: wave（着手で増えた成りの波）は他の利得と同じく足す",
    "1: 各項が有限かを確認し、生存確率が0〜1かを確認する",
    "2: 実現・機会・活動・生存（実現価値に掛ける）・連鎖を加算する",
    "3: 過伸びと罠の罰を引く"
  ],
  "引数": {
    "terms": "各項の値"
  },
  "戻り値": {
    "double": "PromotionUtility"
  },
  "エラー": [
    "非有限の項や範囲外の生存確率は invalid_argument"
  ]
}
*/
double promotion_utility(const PromotionUtilityTerms& terms) {
    require_finite(terms.realized, "realized");
    require_finite(terms.potential, "potential");
    require_finite(terms.activity, "activity");
    require_probability(terms.survival_probability, "survival_probability");
    require_finite(terms.chain, "chain");
    require_non_negative(terms.overextension, "overextension");
    require_non_negative(terms.trap_risk, "trap_risk");
    require_non_negative(terms.wave, "wave");
    // 残った成駒は、その実現価値の分だけ確定した利得として数える
    const double surviving_realized = terms.survival_probability * terms.realized;
    return terms.realized + terms.potential + terms.activity + surviving_realized + terms.chain + terms.wave -
           terms.overextension - terms.trap_risk;
}

/*
{
  "責務": {
    "mei_value": "鳴の評価 MeiValue = WinValue + lambda * PromotionUtility - CatastrophicRisk を計算する"
  },
  "処理": [
    "1: 入力が有限かを確認する",
    "2: lambda 倍の PromotionUtility を加える",
    "3: 致命的な危険を引く"
  ],
  "引数": {
    "win_value": "通常の勝利評価",
    "utility": "PromotionUtility",
    "catastrophic_risk": "致命的な危険（0以上）",
    "preference": "lambda を含む重み"
  },
  "戻り値": {
    "double": "MeiValue"
  },
  "エラー": [
    "非有限の入力や負の危険は invalid_argument"
  ]
}
*/
double mei_value(const double win_value, const double utility, const double catastrophic_risk,
                 const PromotionPreference& preference) {
    require_finite(win_value, "win_value");
    require_finite(utility, "utility");
    require_non_negative(catastrophic_risk, "catastrophic_risk");
    require_non_negative(preference.lambda, "lambda");
    return win_value + preference.lambda * utility - catastrophic_risk;
}

/*
{
  "責務": {
    "choose_promotion": "成り/不成を比較し、鳴の許容差つきで決める"
  },
  "処理": [
    "1: 評価値が有限かを確認する",
    "2: None なら不成",
    "3: Mandatory なら強制成り（任意の決定ではない）",
    "4: Optional なら Value(promote) >= Value(nonpromote) - epsilon で成る"
  ],
  "引数": {
    "input": "比較の入力",
    "preference": "epsilon を含む重み"
  },
  "戻り値": {
    "PromotionChoice": "決定と区分"
  },
  "エラー": [
    "非有限の評価値は invalid_argument"
  ]
}
*/
PromotionChoice choose_promotion(const PromotionChoiceInput& input, const PromotionPreference& preference) {
    require_finite(input.value_promote, "value_promote");
    require_finite(input.value_nonpromote, "value_nonpromote");
    require_non_negative(preference.epsilon_promotion, "epsilon_promotion");

    PromotionChoice choice;
    switch (input.rule) {
    case PromotionRule::None:
        choice.decision = PromotionDecision::NonPromote;
        break;
    case PromotionRule::Mandatory:
        // 強制成りは鳴が選んだ判断ではないので、任意の母数に入れない
        choice.decision = PromotionDecision::Promote;
        choice.mandatory = true;
        break;
    case PromotionRule::Optional:
        choice.optional_decision = true;
        choice.decision = input.value_promote >= input.value_nonpromote - preference.epsilon_promotion
                              ? PromotionDecision::Promote
                              : PromotionDecision::NonPromote;
        break;
    default:
        throw std::invalid_argument("未知の成り区分です");
    }
    return choice;
}

/*
{
  "責務": {
    "tokin_roi": "歩から成るとき（と金）の投資対効果を計算する"
  },
  "処理": [
    "1: 入力が有限かを確認する",
    "2: 活動・守備駒の押し出し・捕獲圧力を加える",
    "3: 侵入コストと犠牲の危険を引く"
  ],
  "引数": {
    "activity_after": "成った後の活動",
    "defender_displacement": "守備駒の押し出し",
    "capture_pressure": "捕獲圧力",
    "entry_cost": "侵入コスト",
    "sacrifice_risk": "犠牲の危険"
  },
  "戻り値": {
    "double": "TokinROI"
  },
  "エラー": [
    "非有限の入力は invalid_argument"
  ]
}
*/
double tokin_roi(const double activity_after, const double defender_displacement, const double capture_pressure,
                 const double entry_cost, const double sacrifice_risk) {
    require_finite(activity_after, "activity_after");
    require_finite(defender_displacement, "defender_displacement");
    require_finite(capture_pressure, "capture_pressure");
    require_finite(entry_cost, "entry_cost");
    require_finite(sacrifice_risk, "sacrifice_risk");
    return activity_after + defender_displacement + capture_pressure - entry_cost - sacrifice_risk;
}

/*
{
  "責務": {
    "major_promotion_value": "飛から竜・角から馬の価値を、危険な侵入の罰と合わせて計算する"
  },
  "処理": [
    "1: 入力が有限かを確認する",
    "2: 成りの機能差・安全な侵入・持続的圧力を加える",
    "3: 罠の危険を引く"
  ],
  "引数": {
    "promotion_delta_value": "PromotionDelta",
    "safe_enemy_camp_access": "安全な敵陣侵入",
    "persistent_pressure": "持続的圧力",
    "trap_risk": "罠の危険"
  },
  "戻り値": {
    "double": "MajorPromotionValue"
  },
  "エラー": [
    "非有限の入力は invalid_argument"
  ]
}
*/
double major_promotion_value(const double promotion_delta_value, const double safe_enemy_camp_access,
                             const double persistent_pressure, const double trap_risk) {
    require_finite(promotion_delta_value, "promotion_delta_value");
    require_finite(safe_enemy_camp_access, "safe_enemy_camp_access");
    require_finite(persistent_pressure, "persistent_pressure");
    require_finite(trap_risk, "trap_risk");
    return promotion_delta_value + safe_enemy_camp_access + persistent_pressure - trap_risk;
}

/*
{
  "責務": {
    "anti_promotion_score": "相手の応手が成りを妨げる度合いを計算する（Anti-Promotion exploiter の評価）"
  },
  "処理": [
    "1: 6種の妨害を既定の重みで加算する",
    "2: 重み付きの和を返す"
  ],
  "引数": {
    "reply": "応手の妨害特徴"
  },
  "戻り値": {
    "double": "妨害の大きさ（大きいほど成りを妨げる）"
  }
}
*/
double anti_promotion_score(const AntiPromotionReplyFeatures& reply) {
    double score = 0.0;
    // 侵入路を閉じる・入口を塞ぐ妨害は、成りそのものを失わせるので重く見る
    if (reply.blockade)
        score += 1.0;
    if (reply.interception)
        score += 0.8;
    if (reply.exchange_before_promotion)
        score += 0.9;
    if (reply.traps_promoted_piece)
        score += 1.2;
    if (reply.king_counterattack)
        score += 0.6;
    if (reply.closes_corridor)
        score += 1.0;
    return score;
}

/*
{
  "責務": {
    "select_anti_promotion_reply": "成りを最も妨げる応手の添字を選ぶ（同点なら添字の小さい方）"
  },
  "処理": [
    "1: 応手が空なら何も返さない",
    "2: 各応手の anti_promotion_score を比べる",
    "3: 最大の添字を返す"
  ],
  "引数": {
    "replies": "相手の応手の妨害特徴の列"
  },
  "戻り値": {
    "std": ":optional<std::size_t>: 選んだ添字。応手が無ければ empty"
  },
  "副作用": [
    "なし"
  ]
}
*/
std::optional<std::size_t> select_anti_promotion_reply(std::span<const AntiPromotionReplyFeatures> replies) {
    if (replies.empty())
        return std::nullopt;
    std::size_t best = 0;
    double best_score = anti_promotion_score(replies[0]);
    for (std::size_t index = 1; index < replies.size(); ++index) {
        const double score = anti_promotion_score(replies[index]);
        // 厳密に大きいときだけ更新し、同点は先に見た添字を残す
        if (score > best_score) {
            best = index;
            best_score = score;
        }
    }
    return best;
}

/*
{
  "責務": {
    "classify_dataset_tags": "事実から学習データのタグを順に作る"
  },
  "処理": [
    "1: 事実ごとに該当するタグを DatasetTag の順に追加する"
  ],
  "引数": {
    "facts": "タグの事実"
  },
  "戻り値": {
    "std": ":vector<DatasetTag>: 付けるタグの列（DatasetTag の順）"
  }
}
*/
std::vector<DatasetTag> classify_dataset_tags(const TagFacts& facts) {
    std::vector<DatasetTag> tags;
    if (facts.opportunity)
        tags.push_back(DatasetTag::PromotionOpportunity);
    if (facts.promote_pair)
        tags.push_back(DatasetTag::PromotePair);
    if (facts.delta_present)
        tags.push_back(DatasetTag::PromotionDelta);
    if (facts.corridor_present)
        tags.push_back(DatasetTag::Corridor);
    if (facts.failed_entry)
        tags.push_back(DatasetTag::FailedEntry);
    if (facts.successful_entry)
        tags.push_back(DatasetTag::SuccessfulEntry);
    if (facts.immediate_recapture)
        tags.push_back(DatasetTag::ImmediateRecapture);
    if (facts.surviving_promotion)
        tags.push_back(DatasetTag::SurvivingPromotion);
    if (facts.promotion_chain)
        tags.push_back(DatasetTag::PromotionChain);
    if (facts.promotion_wave)
        tags.push_back(DatasetTag::PromotionWave);
    if (facts.anti_promotion_response)
        tags.push_back(DatasetTag::AntiPromotionResponse);
    return tags;
}

/*
{
  "責務": {
    "dataset_tag_name": "タグの表示名を返す（学習データ上の名前）"
  },
  "引数": {
    "tag": "タグ"
  },
  "戻り値": {
    "std": ":string_view: タグ名"
  }
}
*/
std::string_view dataset_tag_name(const DatasetTag tag) {
    switch (tag) {
    case DatasetTag::PromotionOpportunity:
        return "promotion_opportunity";
    case DatasetTag::PromotePair:
        return "promote_nonpromote_pair";
    case DatasetTag::PromotionDelta:
        return "promotion_delta";
    case DatasetTag::Corridor:
        return "corridor";
    case DatasetTag::FailedEntry:
        return "failed_entry";
    case DatasetTag::SuccessfulEntry:
        return "successful_entry";
    case DatasetTag::ImmediateRecapture:
        return "immediate_recapture";
    case DatasetTag::SurvivingPromotion:
        return "surviving_promotion";
    case DatasetTag::PromotionChain:
        return "promotion_chain";
    case DatasetTag::PromotionWave:
        return "promotion_wave";
    case DatasetTag::AntiPromotionResponse:
        return "anti_promotion_response";
    default:
        throw std::invalid_argument("未知のタグです");
    }
}

/*
{
  "責務": {
    "record_choice": "成り/不成の決定を identity metrics に記録する"
  },
  "処理": [
    "1: 機会があれば機会を数える",
    "2: 任意の判断なら任意の母数を数え、成っていれば成った数も数える"
  ],
  "引数": {
    "counters": "集計（更新される）",
    "choice": "決定",
    "opportunity": "成り機会があったか"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "counters を更新する"
  ]
}
*/
void record_choice(IdentityCounters& counters, const PromotionChoice& choice, const bool opportunity) {
    if (opportunity)
        ++counters.opportunities;
    // 強制成りは鳴の判断ではないので、任意の母数に入れない
    if (!choice.optional_decision)
        return;
    ++counters.optional_decisions;
    if (choice.decision == PromotionDecision::Promote)
        ++counters.optional_promotions;
}

/*
{
  "責務": {
    "optional_promotion_rate": "任意の成り判断に対して成った割合を返す（母数0なら0）"
  },
  "引数": {
    "counters": "集計"
  },
  "戻り値": {
    "double": "0〜1 の割合"
  }
}
*/
double optional_promotion_rate(const IdentityCounters& counters) {
    if (counters.optional_decisions == 0)
        return 0.0;
    return static_cast<double>(counters.optional_promotions) / static_cast<double>(counters.optional_decisions);
}

/*
{
  "責務": {
    "promotion_identity_cost": "一般的な基準棋力と鳴の差（PromotionIdentityCost）を返す"
  },
  "引数": {
    "general_rating": "一般基準のレーティング",
    "mei_rating": "鳴のレーティング"
  },
  "戻り値": {
    "double": "general_rating - mei_rating"
  },
  "エラー": [
    "非有限の値は invalid_argument"
  ]
}
*/
double promotion_identity_cost(const double general_rating, const double mei_rating) {
    require_finite(general_rating, "general_rating");
    require_finite(mei_rating, "mei_rating");
    return general_rating - mei_rating;
}

/*
{
  "責務": {
    "build_detail_report": "#323 の詳細表示に渡す値を各項から組み立てる"
  },
  "処理": [
    "1: 効用の各項を MeiDetailReport に写す",
    "2: 効用の合計を PromotionUtility として入れる",
    "3: 任意の成り率を入れる"
  ],
  "引数": {
    "terms": "効用の各項",
    "corridor": "侵入路",
    "pressure": "圧力",
    "wave": "波",
    "optional_rate": "任意の成り率"
  },
  "戻り値": {
    "MeiDetailReport": "表示用の値"
  }
}
*/
MeiDetailReport build_detail_report(const PromotionUtilityTerms& terms, const double corridor, const double pressure,
                                    const double wave, const double optional_rate) {
    MeiDetailReport report;
    report.promotion_utility = promotion_utility(terms);
    report.realized = terms.realized;
    report.potential = terms.potential;
    report.corridor = corridor;
    report.pressure = pressure;
    report.activity = terms.activity;
    report.survival_probability = terms.survival_probability;
    report.chain = terms.chain;
    report.wave = wave;
    report.overextension = terms.overextension;
    report.trap_risk = terms.trap_risk;
    report.optional_promotion_rate = optional_rate;
    return report;
}

/*
{
  "責務": {
    "detail_report_json": "詳細表示の値を、キーの固定した1行のJSON文字列にする"
  },
  "処理": [
    "1: 各項が有限かを確認する",
    "2: 固定のキー順で並べる",
    "3: 数値を小数点以下6桁で書く"
  ],
  "引数": {
    "report": "詳細表示の値"
  },
  "戻り値": {
    "std": ":string: JSON 文字列"
  },
  "エラー": [
    "非有限の値は invalid_argument"
  ]
}
*/
std::string detail_report_json(const MeiDetailReport& report) {
    const std::array<std::pair<const char*, double>, 12> fields = {{
        {"promotion_utility", report.promotion_utility},
        {"realized", report.realized},
        {"potential", report.potential},
        {"corridor", report.corridor},
        {"pressure", report.pressure},
        {"activity", report.activity},
        {"survival_probability", report.survival_probability},
        {"chain", report.chain},
        {"wave", report.wave},
        {"overextension", report.overextension},
        {"trap_risk", report.trap_risk},
        {"optional_promotion_rate", report.optional_promotion_rate},
    }};

    std::ostringstream out;
    out << std::fixed << std::setprecision(6) << '{';
    for (std::size_t index = 0; index < fields.size(); ++index) {
        require_finite(fields[index].second, fields[index].first);
        if (index > 0)
            out << ',';
        out << '"' << fields[index].first << "\":" << fields[index].second;
    }
    out << '}';
    return out.str();
}

} // namespace kadoka::mei
