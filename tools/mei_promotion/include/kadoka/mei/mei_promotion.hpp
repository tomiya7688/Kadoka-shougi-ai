#pragma once

/*
{
  "責務": {
    "mei_promotion": "鳴の成り特化評価（PromotionUtility・駒種別PromotionDelta・成り機会・生存・活動・連鎖・成りの波・成り/不成の選択・プリセット・データタグ・Pure参照）を、局面から抽出済みの特徴量を入力とする純粋関数として提供する"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "盤面・合法手の取得（Core adapter）は含まない。入力の特徴量は呼び出し側が Core から作る",
    "数値の重みは PromotionPreference に集約し、既定値はプリセットから取る"
  ]
}
*/

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::mei {

// 成駒の種類（と金・成香・成桂・成銀・竜・馬）
enum class PromotedKind : std::size_t {
    Tokin = 0,
    PromotedLance = 1,
    PromotedKnight = 2,
    PromotedSilver = 3,
    Dragon = 4,
    Horse = 5,
};

// 成駒の種類数
inline constexpr std::size_t kPromotedKindCount = 6;

/*
{
  "責務": { "PromotionRule": "rules engine が返す成りの区分（禁止・任意・強制）を表す" },
  "補足": [
    "None は成れない手、Optional は成るかを選べる手、Mandatory は成らなければ違法になる手",
    "鳴の評価は Optional にだけ作用する"
  ]
}
*/
enum class PromotionRule {
    None,
    Optional,
    Mandatory,
};

/*
{
  "責務": { "PromotionDecision": "成り/不成の決定を表す" }
}
*/
enum class PromotionDecision {
    Promote,
    NonPromote,
};

/*
{
  "責務": { "Preset": "鳴の人格プリセットを表す（LIGHT・STANDARD・OBSESSED）" }
}
*/
enum class Preset {
    Light,
    Standard,
    Obsessed,
};

/*
{
  "責務": { "PureReference": "Pure参照実装の名前を表す。各参照は1つの評価項だけを有効にする" }
}
*/
enum class PureReference {
    PromotionPreferenceV1,
    PromotionCorridorV1,
    PromotionPotentialV1,
    PromotedActivityV1,
    PromotionChainV1,
};

/*
{
  "責務": { "PromotionPreference": "鳴の成り評価の重みと地平線を保持する。AI作成ツールの再利用単位でもある" },
  "フィールド": {
    "lambda": "PromotionUtility の重み（MeiValue への係数）",
    "piece_weights": "成駒種別ごとの実現価値の重み（PromotedKind の添字順）",
    "potential_horizon": "成り機会を評価する手数の地平線（k手以内）",
    "survival_horizon": "成駒の生存を評価する手数の地平線（k手以内）",
    "potential_weight": "成り機会（PromotionPotential）の重み",
    "corridor_weight": "成りへの道（PromotionCorridor）の重み",
    "activity_weight": "成駒の活動（PromotedActivity）の重み",
    "chain_weight": "成りの連鎖（PromotionChain）の重み",
    "pressure_weight": "成りの圧力（PromotionPressure）の重み",
    "wave_weight": "成りの波（PromotionWave）の重み",
    "overextension_weight": "動けない成駒を作る過伸び（PromotionOverextension）の罰の重み",
    "trap_weight": "成駒が捕獲される罠（PromotionTrapRisk）の罰の重み",
    "epsilon_promotion": "成りを優先する許容差。Value(promote) >= Value(nonpromote) - epsilon なら成る"
  },
  "補足": ["lambda と epsilon は 0 以上の有限値であること", "horizon は 1 以上であること"]
}
*/
struct PromotionPreference {
    double lambda = 0.0;
    std::array<double, kPromotedKindCount> piece_weights{};
    int potential_horizon = 1;
    int survival_horizon = 1;
    double potential_weight = 0.0;
    double corridor_weight = 0.0;
    double activity_weight = 0.0;
    double chain_weight = 0.0;
    double pressure_weight = 0.0;
    double wave_weight = 0.0;
    double overextension_weight = 0.0;
    double trap_weight = 0.0;
    double epsilon_promotion = 0.0;
};

/*
{
  "責務": { "PromotionDeltaFeatures": "成る前後の機能差（PromotionDelta）の入力を表す" },
  "フィールド": {
    "mobility_gain": "利きの増加（機動力の増分）",
    "control_gain": "支配マスの増加",
    "tactical_gain": "戦術的な利得（両取り・詰めの補助など）",
    "king_pressure_gain": "玉への圧力の増分",
    "survival_gain": "生存の増分",
    "lost_native_movement": "成ることで失う元の駒の利き（銀の斜め利きなど）。正の値で入れて減点に使う"
  },
  "補足": ["全て有限値であること"]
}
*/
struct PromotionDeltaFeatures {
    double mobility_gain = 0.0;
    double control_gain = 0.0;
    double tactical_gain = 0.0;
    double king_pressure_gain = 0.0;
    double survival_gain = 0.0;
    double lost_native_movement = 0.0;
};

/*
{
  "責務": { "CorridorFeatures": "成駒の侵入路（PromotionCorridor）の集計を表す" },
  "フィールド": {
    "reachable_squares": "到達可能なマス数",
    "defended_squares": "味方の利きで守られたマス数",
    "blocked_squares": "遮られたマス数",
    "sacrifice_required_squares": "犠牲が必要なマス数",
    "forced_promotion_squares": "強制的に成りに至るマス数",
    "safe_entry_points": "安全な侵入点の数",
    "zone_squares": "敵陣（成れる段）へ到達できるマス数。threat_credibility の分母に使う"
  },
  "補足": ["全て0以上であること", "safe_entry_points と forced_promotion_squares は zone_squares 以下であること"]
}
*/
struct CorridorFeatures {
    int reachable_squares = 0;
    int defended_squares = 0;
    int blocked_squares = 0;
    int sacrifice_required_squares = 0;
    int forced_promotion_squares = 0;
    int safe_entry_points = 0;
    int zone_squares = 0;
};

/*
{
  "責務": { "PressureFeatures": "成りの圧力（PromotionPressure）の入力を表す" },
  "フィールド": {
    "threat_credibility": "脅しの信憑性（0〜1）",
    "opponent_defense_cost": "相手の守備コスト（0以上）",
    "territory_gain": "敵陣の支配の増分（0以上）",
    "alternative_threats": "別の脅しの数（0以上）"
  }
}
*/
struct PressureFeatures {
    double threat_credibility = 0.0;
    double opponent_defense_cost = 0.0;
    double territory_gain = 0.0;
    double alternative_threats = 0.0;
};

/*
{
  "責務": { "ActivityFeatures": "成駒の活動（PromotedActivity）の入力を表す" },
  "フィールド": {
    "mobility": "機動力（移動可能マス数）",
    "enemy_camp_control": "敵陣の支配度",
    "king_pressure": "玉への圧力",
    "capture_potential": "捕獲の可能性",
    "support_connectivity": "味方駒との連結度"
  },
  "補足": ["全て0以上であること"]
}
*/
struct ActivityFeatures {
    double mobility = 0.0;
    double enemy_camp_control = 0.0;
    double king_pressure = 0.0;
    double capture_potential = 0.0;
    double support_connectivity = 0.0;
};

/*
{
  "責務": { "WaveFeatures": "成りの波（PromotionWave）の入力を表す" },
  "フィールド": {
    "viable_candidates": "成り得る候補駒の数",
    "corridor_overlap": "侵入路の重なり数",
    "defender_overload": "守備駒の過負荷の度合い",
    "chain_synergy": "連鎖の相乗効果"
  }
}
*/
struct WaveFeatures {
    int viable_candidates = 0;
    int corridor_overlap = 0;
    int defender_overload = 0;
    double chain_synergy = 0.0;
};

/*
{
  "責務": { "PromotionCensus": "1つの局面の片側について、成駒・敵陣侵入・成駒連鎖の数を表す" },
  "フィールド": {
    "promoted_pieces": "盤上の成駒の数",
    "zone_pieces": "敵陣にいる駒の数（玉を含む）",
    "promoted_zone_pieces": "敵陣にいる成駒の数",
    "support_links": "成駒が別の成駒を支える組の数（向きあり）",
    "longest_chain": "支えでつながる成駒の最大の塊の大きさ（成駒が無ければ0、孤立だけなら1）"
  }
}
*/
struct PromotionCensus {
    int promoted_pieces = 0;
    int zone_pieces = 0;
    int promoted_zone_pieces = 0;
    int support_links = 0;
    int longest_chain = 0;
};

/*
{
  "責務": { "PromotionUtilityTerms": "PromotionUtility の各項を表す。呼び出し側が各関数の結果を入れる" },
  "フィールド": {
    "realized": "現在盤上の成駒の実現価値（RealizedPromotionValue）",
    "potential": "成り機会（PromotionPotential）",
    "activity": "成駒の活動（PromotedActivity）",
    "survival_probability": "成駒が k 手後も残る確率（0〜1）",
    "chain": "成りの連鎖（PromotionChain）",
    "overextension": "過伸びの罰（PromotionOverextension）。正の値で入れる",
    "trap_risk": "罠の罰（PromotionTrapRisk）。正の値で入れる",
    "wave": "着手で増えた成りの波の評価（promotion_wave_gain）。0以上"
  }
}
*/
struct PromotionUtilityTerms {
    double realized = 0.0;
    double potential = 0.0;
    double activity = 0.0;
    double survival_probability = 0.0;
    double chain = 0.0;
    double overextension = 0.0;
    double trap_risk = 0.0;
    double wave = 0.0;
};

/*
{
  "責務": { "PromotionChoiceInput": "成り/不成の比較入力を表す" },
  "フィールド": {
    "value_promote": "成った場合の評価値（鳴の評価）",
    "value_nonpromote": "成らない場合の評価値（鳴の評価）",
    "rule": "rules engine が返す成りの区分"
  }
}
*/
struct PromotionChoiceInput {
    double value_promote = 0.0;
    double value_nonpromote = 0.0;
    PromotionRule rule = PromotionRule::None;
};

/*
{
  "責務": { "PromotionChoice": "成り/不成の決定と、その決定が任意の選択だったかを表す" },
  "フィールド": {
    "decision": "成るか不成か",
    "mandatory": "強制成りだったかどうか。metrics では任意の決定と混同しない",
    "optional_decision": "鳴が選んだ任意の成り判断かどうか（identity metrics の母数）"
  }
}
*/
struct PromotionChoice {
    PromotionDecision decision = PromotionDecision::NonPromote;
    bool mandatory = false;
    bool optional_decision = false;
};

/*
{
  "責務": { "IdentityCounters": "鳴らしさ（identity metrics）の集計を表す。成った回数だけでは測らない" },
  "フィールド": {
    "opportunities": "成り機会の数",
    "optional_decisions": "任意の成り判断の数",
    "optional_promotions": "任意の判断で成った数",
    "attempts": "成りを試みた数",
    "successful_promotions": "成りに成功した数",
    "surviving_promotions": "k手後も残った成駒の数",
    "promotion_chains": "連鎖が起きた数",
    "zone_occupancy_plies": "敵陣に成駒がいた手数の合計"
  }
}
*/
struct IdentityCounters {
    std::uint64_t opportunities = 0;
    std::uint64_t optional_decisions = 0;
    std::uint64_t optional_promotions = 0;
    std::uint64_t attempts = 0;
    std::uint64_t successful_promotions = 0;
    std::uint64_t surviving_promotions = 0;
    std::uint64_t promotion_chains = 0;
    std::uint64_t zone_occupancy_plies = 0;
};

/*
{
  "責務": { "DatasetTag": "学習データに付けるタグ（PromotionOpportunity から AntiPromotionResponse まで）を表す" }
}
*/
enum class DatasetTag {
    PromotionOpportunity,
    PromotePair,
    PromotionDelta,
    Corridor,
    FailedEntry,
    SuccessfulEntry,
    ImmediateRecapture,
    SurvivingPromotion,
    PromotionChain,
    PromotionWave,
    AntiPromotionResponse,
};

/*
{
  "責務": { "TagFacts": "局面と着手から判定したタグの事実を表す。classify_dataset_tags の入力" },
  "フィールド": {
    "opportunity": "成り機会がある",
    "promote_pair": "成る手と成らない手の組がある",
    "delta_present": "PromotionDelta を計算できた",
    "corridor_present": "侵入路がある",
    "failed_entry": "侵入に失敗した",
    "successful_entry": "侵入に成功した",
    "immediate_recapture": "成った直後に取り返された",
    "surviving_promotion": "成駒が生存した",
    "promotion_chain": "連鎖が起きた",
    "promotion_wave": "成りの波が起きた",
    "anti_promotion_response": "成りを妨げる応手があった"
  }
}
*/
struct TagFacts {
    bool opportunity = false;
    bool promote_pair = false;
    bool delta_present = false;
    bool corridor_present = false;
    bool failed_entry = false;
    bool successful_entry = false;
    bool immediate_recapture = false;
    bool surviving_promotion = false;
    bool promotion_chain = false;
    bool promotion_wave = false;
    bool anti_promotion_response = false;
};

/*
{
  "責務": { "AntiPromotionReplyFeatures": "相手の応手が成りを妨げる度合い（Anti-Promotion exploiter）の入力を表す" },
  "フィールド": {
    "blockade": "敵陣の入口を塞ぐか",
    "interception": "犠牲による妨害をするか",
    "exchange_before_promotion": "成る前に駒交換を強いるか",
    "traps_promoted_piece": "成駒を罠にかけるか",
    "king_counterattack": "玉側の反撃を伴うか",
    "closes_corridor": "侵入路を閉じるか"
  }
}
*/
struct AntiPromotionReplyFeatures {
    bool blockade = false;
    bool interception = false;
    bool exchange_before_promotion = false;
    bool traps_promoted_piece = false;
    bool king_counterattack = false;
    bool closes_corridor = false;
};

/*
{
  "責務": { "MeiDetailReport": "#323 の鳴の詳細表示に渡す各項の値を表す" },
  "フィールド": {
    "promotion_utility": "PromotionUtility の合計",
    "realized": "実現価値",
    "potential": "成り機会",
    "corridor": "侵入路",
    "pressure": "成りの圧力",
    "activity": "成駒の活動",
    "survival_probability": "生存確率",
    "chain": "連鎖",
    "wave": "成りの波",
    "overextension": "過伸びの罰",
    "trap_risk": "罠の罰",
    "optional_promotion_rate": "任意の成り判断に対する成った割合"
  }
}
*/
struct MeiDetailReport {
    double promotion_utility = 0.0;
    double realized = 0.0;
    double potential = 0.0;
    double corridor = 0.0;
    double pressure = 0.0;
    double activity = 0.0;
    double survival_probability = 0.0;
    double chain = 0.0;
    double wave = 0.0;
    double overextension = 0.0;
    double trap_risk = 0.0;
    double optional_promotion_rate = 0.0;
};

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
[[nodiscard]] PromotionPreference make_preset(Preset preset);

/*
{
  "責務": {
    "make_pure_reference": "Pure参照実装の PromotionPreference を返す。指定した評価項だけ重みが1で他は0"
  },
  "処理": [
    "1: lambda=1 と既定の地平線で基礎を作る",
    "2: 参照名に対応する評価項の重みだけを1にする"
  ],
  "引数": {
    "reference": "Pure参照の名前"
  },
  "戻り値": {
    "PromotionPreference": "参照の重み"
  }
}
*/
[[nodiscard]] PromotionPreference make_pure_reference(PureReference reference);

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
void validate_preference(const PromotionPreference& preference);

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
[[nodiscard]] std::string_view preset_name(Preset preset);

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
[[nodiscard]] std::string_view pure_reference_name(PureReference reference);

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
[[nodiscard]] double promotion_delta(const PromotionDeltaFeatures& features);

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
[[nodiscard]] double realized_promotion_value(PromotedKind kind, const PromotionPreference& preference);

/*
{
  "責務": {
    "promotion_potential": "成り機会（k手以内に成れる確率）を重みつきで評価する"
  },
  "処理": [
    "1: 確率を0〜1に丸める",
    "2: potential_weight を掛ける"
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
[[nodiscard]] double promotion_potential(double p_within_k, const PromotionPreference& preference);

/*
{
  "責務": {
    "promotion_corridor": "成りへの道（侵入路）を評価する"
  },
  "処理": [
    "1: 件数が0以上かを確認する",
    "2: 安全な侵入と強制成りを加点し、遮断と犠牲を減点する",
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
[[nodiscard]] double promotion_corridor(const CorridorFeatures& corridor, const PromotionPreference& preference);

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
[[nodiscard]] double promotion_pressure(const PressureFeatures& pressure, const PromotionPreference& preference);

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
[[nodiscard]] double promoted_activity(const ActivityFeatures& activity, const PromotionPreference& preference);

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
[[nodiscard]] double promotion_survival(double p_survive_k);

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
[[nodiscard]] double promotion_chain(double expected_future_promotions, const PromotionPreference& preference);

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
[[nodiscard]] double promotion_overextension(int immobile_promoted, const PromotionPreference& preference);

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
[[nodiscard]] double promotion_wave(const WaveFeatures& wave, const PromotionPreference& preference);

/*
{
  "責務": { "promotion_wave_gain": "着手の前後の成りの波を正規化して比べ、増えた分だけを評価する" },
  "処理": [
    "1: 重なり・過負荷・相乗の項を敵陣のマス数27で割り、候補駒数へ足す",
    "2: 後の値から前の値を引き、負なら0にする",
    "3: wave_weight を掛ける"
  ],
  "引数": { "before": "着手前の波の入力", "after": "着手後の波の入力（指した側の視点）", "preference": "wave_weight を使う" },
  "戻り値": { "gain": "0以上の増分の評価" },
  "エラー": { "invalid_argument": "入力の数が負、または chain_synergy が非有限の場合" },
  "補足": ["成ると候補駒が1つ減るため、減少は罰にしない（成りを不利にしないため）"]
}
*/
[[nodiscard]] double promotion_wave_gain(const WaveFeatures& before, const WaveFeatures& after,
                                         const PromotionPreference& preference);

/*
{
  "責務": { "record_census": "局面の成駒・侵入の数を identity metrics へ1手分として加える" },
  "処理": [
    "1: 敵陣に駒があれば zone_occupancy_plies を1増やす",
    "2: 支えでつながる成駒が2枚以上なら promotion_chains を1増やす"
  ],
  "引数": { "counters": "加える先の集計", "census": "指した直後の局面の数" },
  "戻り値": { "なし": "counters を更新する" },
  "補足": ["1手に1回呼ぶ。同じ鎖が残る間は手ごとに数える"]
}
*/
void record_census(IdentityCounters& counters, const PromotionCensus& census);

/*
{
  "責務": {
    "promotion_utility": "PromotionUtility を各項の和と罰の差として計算する"
  },
  "処理": [
    "1: 各項が有限かを確認する",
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
    "非有限の項は invalid_argument"
  ]
}
*/
[[nodiscard]] double promotion_utility(const PromotionUtilityTerms& terms);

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
[[nodiscard]] double mei_value(double win_value, double utility, double catastrophic_risk,
                               const PromotionPreference& preference);

/*
{
  "責務": {
    "choose_promotion": "成り/不成を比較し、鳴の許容差つきで決める"
  },
  "処理": [
    "1: None なら不成",
    "2: Mandatory なら強制成り（任意の決定ではない）",
    "3: Optional なら Value(promote) >= Value(nonpromote) - epsilon で成る"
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
[[nodiscard]] PromotionChoice choose_promotion(const PromotionChoiceInput& input,
                                               const PromotionPreference& preference);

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
[[nodiscard]] double tokin_roi(double activity_after, double defender_displacement, double capture_pressure,
                               double entry_cost, double sacrifice_risk);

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
[[nodiscard]] double major_promotion_value(double promotion_delta_value, double safe_enemy_camp_access,
                                           double persistent_pressure, double trap_risk);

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
[[nodiscard]] double anti_promotion_score(const AntiPromotionReplyFeatures& reply);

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
[[nodiscard]] std::optional<std::size_t>
select_anti_promotion_reply(std::span<const AntiPromotionReplyFeatures> replies);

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
[[nodiscard]] std::vector<DatasetTag> classify_dataset_tags(const TagFacts& facts);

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
[[nodiscard]] std::string_view dataset_tag_name(DatasetTag tag);

/*
{
  "責務": {
    "record_choice": "成り/不成の決定を identity metrics に記録する"
  },
  "処理": [
    "1: 機会を数える",
    "2: 任意の判断なら任意の母数と成った数を数える"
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
void record_choice(IdentityCounters& counters, const PromotionChoice& choice, bool opportunity);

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
[[nodiscard]] double optional_promotion_rate(const IdentityCounters& counters);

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
[[nodiscard]] double promotion_identity_cost(double general_rating, double mei_rating);

/*
{
  "責務": {
    "build_detail_report": "#323 の詳細表示に渡す値を各項から組み立てる"
  },
  "処理": [
    "1: 各項を MeiDetailReport に写す",
    "2: 効用の合計を PromotionUtility として入れる"
  ],
  "引数": {
    "terms": "効用の各項",
    "potential": "成り機会",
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
[[nodiscard]] MeiDetailReport build_detail_report(const PromotionUtilityTerms& terms, double corridor, double pressure,
                                                  double wave, double optional_rate);

/*
{
  "責務": {
    "detail_report_json": "詳細表示の値を、キーの固定した1行のJSON文字列にする"
  },
  "処理": [
    "1: 各項を固定のキー順で並べる",
    "2: 有限の数値を小数点以下6桁で書く"
  ],
  "引数": {
    "report": "詳細表示の値"
  },
  "戻り値": {
    "std": ":string: JSON 文字列"
  }
}
*/
[[nodiscard]] std::string detail_report_json(const MeiDetailReport& report);

} // namespace kadoka::mei
