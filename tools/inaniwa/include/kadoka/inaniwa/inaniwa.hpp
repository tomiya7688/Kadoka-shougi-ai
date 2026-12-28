#pragma once

/*
{
  "責務": {
    "inaniwa": "今年は不作だなあ（#347）の稲庭戦法の純粋評価層を提供する。稲庭領域の適合度・待機手の余力・打開責任・相手の強制的な譲歩量・反撃の発火・離脱の判定・反復と引き分けの扱い・時間制御別の集計・歴史的由来の分離を、局面から抽出済みの特徴量を入力とする純粋関数として扱う"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "盤面・合法手の取得（Core adapter）、探索、学習、対局評価への接続は含まない。入力の特徴量は呼び出し側が作る（未実装・依存: #217 Core adapter、対局評価・学習の後続単位）",
    "各特徴量は、稲庭戦法の方向に近いほど大きい値（0〜1）として渡す。危険側の量は呼び出し側で反転して渡す",
    "重み・閾値・床の既定値は InaniwaPreference 等に集約する。仕様が固まっていない数値は #347 の既定値として記録する"
  ]
}
*/

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::inaniwa {

// 稲庭領域の作物状態（Issue #347 の Crop State。内部は機械的に扱う）
enum class CropState {
    FallowField,
    FlatField,
    Waiting,
    DrySeason,
    CrackAppears,
    BadHarvest,
    Storm,
    Counterharvest,
    EscapeField,
    Descendant,
    Outside,
};

// 稲庭領域の作物状態の数
inline constexpr std::size_t kCropStateCount = 11;

// 対局の結果（勝ち・引き分け・負け）
enum class GameOutcome {
    Win,
    Draw,
    Loss,
};

// 時間制御の種類（Issue #347 の Time-Control Matrix）
enum class TimeControl {
    NoIncrement,
    Increment,
    Byoyomi,
    FixedPerMove,
    LongTime,
    Con, // Issue #347 の表記「con」。意味は解釈せず独立した区分として記録する
    Infinite,
};

// 時間制御の種類数
inline constexpr std::size_t kTimeControlCount = 7;

// 歴史的な由来の区分（source-confirmed・reconstructed・AI-generated）
enum class Provenance {
    SourceConfirmed,
    Reconstructed,
    AiGenerated,
};

// 歴史再構成データセットの bucket（Issue #347 の Historical Reconstruction Dataset）
enum class HistoricalBucket {
    Original,
    MaruyamaSpecial,
    InaniwaShogi,
    WaitingPatterns,
    HistoricalCounters,
    ModernCounters,
    RepairedBranches,
    Counterattack,
    Exit,
    LongGame,
    Clockless,
    Descendant,
};

// 歴史 bucket の数
inline constexpr std::size_t kHistoricalBucketCount = 12;

// Pure / Reference の参照実装の名前（Issue #347 の Pure/Reference）
enum class PureReference {
    InaniwaHistoricalV1,
    WaitingMoveEconomyV1,
    BreakResponsibilityV1,
    LowStructureDefenseV1,
    ForcedCommitmentV1,
};

// 修復ループの失敗の種類（Issue #347 の Repair Loop の failure）
enum class FailureKind {
    StructuralHole,
    WaitingReserveExhaustion,
    UnavoidableBreak,
    KingTrap,
    MaterialConcession,
    RepetitionLossOrDraw,
    ClockFailure,
    LateCounterattack,
    NoEscapeRoute,
};

// 修復ループの失敗の種類数
inline constexpr std::size_t kFailureKindCount = 9;

// 専用の敵（exploiter）の攻め方（Issue #347 の Anti-Inaniwa Exploiter Population）
enum class ExploiterAttack {
    CentralBuildup,
    PawnSacrifice,
    KnightConcentration,
    LongRangePenetration,
    EdgeKingHeadBreak,
    WaitingMoveSuperiority,
    ZugzwangPressure,
    RepetitionControl,
    SlowImprovement,
    ClocklessBreak,
    ForcedStructuralConcession,
};

// exploiter の攻め方の種類数
inline constexpr std::size_t kExploiterAttackCount = 11;

// 離脱の判断の結果
enum class ExitDecision {
    Stay,
    ExitForValue,
    ExitForSafety,
};

// 反復局面の循環の判定の結果
enum class CycleVerdict {
    Productive,
    Neutral,
    Forbidden,
};

/*
{
  "責務": { "InaniwaFeatures": "稲庭領域の適合度（InaniwaAffinity）の入力を表す。各値は 0〜1 で、大きいほど稲庭戦法の方向に近い" },
  "フィールド": {
    "pawn_line_preservation": "歩の線の維持度",
    "low_rank_compactness": "低く平らな陣形の度合い",
    "own_camp_hole_freedom": "自陣の穴の少なさ（1 - 正規化した穴の数）",
    "waiting_availability": "安全な待機手の利用しやすさ",
    "reversibility": "可逆な手の割合",
    "opponent_break_scarcity": "相手の打開手段の少なさ（1 - 相手の打開可能性）",
    "opponent_forcing_scarcity": "相手の強制手段の少なさ（1 - 相手の強制手段）",
    "king_safety": "玉の安全度（1 - 玉の露出）"
  },
  "補足": ["全て有限かつ 0〜1 の範囲であること"]
}
*/
struct InaniwaFeatures {
    double pawn_line_preservation = 0.0;
    double low_rank_compactness = 0.0;
    double own_camp_hole_freedom = 0.0;
    double waiting_availability = 0.0;
    double reversibility = 0.0;
    double opponent_break_scarcity = 0.0;
    double opponent_forcing_scarcity = 0.0;
    double king_safety = 0.0;
};

/*
{
  "責務": { "InaniwaPreference": "稲庭領域の適合度の重みと領域の閾値を保持する。既定値は既存の 0〜1 閾値の桁（0.5）に合わせた #347 の初期値" },
  "フィールド": {
    "feature_weights": "InaniwaFeatures の各項の重み（フィールドの宣言順）。既定値は全て 1.0（#347）",
    "territory_threshold": "稲庭領域に入ったと判定する適合度の下限。既定値は 0.5（#347）"
  },
  "補足": ["重みは 0 以上の有限値、閾値は 0〜1 であること", "重みの合計は 0 より大きいこと"]
}
*/
struct InaniwaPreference {
    std::array<double, 8> feature_weights{1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0};
    double territory_threshold = 0.5;
};

/*
{
  "責務": { "WaitingMoves": "待機手の余力（WaitingReserve）の入力を表す" },
  "フィールド": {
    "safe_reversible": "安全な可逆手の数",
    "safe_shuffles": "安全な玉・飛車・金の往復の数",
    "tempo_neutral": "手番を失わない再配置の数"
  },
  "補足": ["全て 0 以上であること"]
}
*/
struct WaitingMoves {
    int safe_reversible = 0;
    int safe_shuffles = 0;
    int tempo_neutral = 0;
};

/*
{
  "責務": { "WaitingCycleRecord": "待機の循環の記録（同一局面の反復回数と構造変化の有無）を表す" },
  "フィールド": {
    "repeated_position_count": "同一局面の出現回数",
    "structure_changed": "循環の間に陣形（歩の線・玉の位置など）が変わったか"
  },
  "補足": ["repeated_position_count は 1 以上であること"]
}
*/
struct WaitingCycleRecord {
    int repeated_position_count = 1;
    bool structure_changed = false;
};

/*
{
  "責務": { "RepetitionPolicy": "反復と引き分けの扱いを表す。draw != win を守り、引き分けの価値を設定から取る" },
  "フィールド": {
    "farming_repeat_threshold": "構造変化のない循環をこの回数以上繰り返すと反復稼ぎとして禁止する。既定値は 3（#347）",
    "draw_value": "引き分けの価値（0〜1）。既定値は 0.5（#347）"
  },
  "補足": ["farming_repeat_threshold は 2 以上であること"]
}
*/
struct RepetitionPolicy {
    int farming_repeat_threshold = 3;
    double draw_value = 0.5;
};

/*
{
  "責務": { "BreakInputs": "打開責任（BreakResponsibility）の入力を表す。自分と相手の、有用な待機と前進の数" },
  "フィールド": {
    "self_useful_waiting": "自分の有用な待機手の数",
    "self_structure_decay": "自分の陣形の劣化量（待機の余力から差し引く）",
    "opponent_useful_waiting": "相手の有用な待機手の数",
    "opponent_safe_improvements": "相手の安全な改善手の数",
    "opponent_attack_preparation": "相手の攻めの準備手の数"
  },
  "補足": ["全て 0 以上であること"]
}
*/
struct BreakInputs {
    int self_useful_waiting = 0;
    int self_structure_decay = 0;
    int opponent_useful_waiting = 0;
    int opponent_safe_improvements = 0;
    int opponent_attack_preparation = 0;
};

/*
{
  "責務": { "CommitmentFeatures": "相手の強制的な譲歩量（ForcedCommitment）の入力を表す" },
  "フィールド": {
    "irreversible_pawn_pushes": "不可逆な歩の前進の数",
    "sacrifices": "犠牲の数",
    "structure_weakening": "陣形の弱化量",
    "king_exposure": "玉の露出量",
    "overextension": "過伸びの量"
  },
  "補足": ["全て 0 以上であること"]
}
*/
struct CommitmentFeatures {
    double irreversible_pawn_pushes = 0.0;
    double sacrifices = 0.0;
    double structure_weakening = 0.0;
    double king_exposure = 0.0;
    double overextension = 0.0;
};

/*
{
  "責務": { "CounterattackFeatures": "反撃の発火（CounterattackTrigger）の入力を表す" },
  "フィールド": {
    "opponent_overextension": "相手の過伸び（0〜1）",
    "exposed_king": "相手玉の露出（0〜1）",
    "exhausted_attackers": "相手の攻め駒の疲弊（0〜1）",
    "tactical_gain": "戦術的な利得（0〜1）",
    "identity_exit_cost": "稲庭の同一性を捨てる費用（0〜1）。減点に使う"
  }
}
*/
struct CounterattackFeatures {
    double opponent_overextension = 0.0;
    double exposed_king = 0.0;
    double exhausted_attackers = 0.0;
    double tactical_gain = 0.0;
    double identity_exit_cost = 0.0;
};

/*
{
  "責務": { "CounterattackPreference": "反撃の発火の重みと閾値を保持する" },
  "フィールド": {
    "weight": "CounterattackFeatures の正の項に共通の重み。既定値は 1.0（#347）",
    "exit_cost_weight": "同一性の費用の減点の重み。既定値は 1.0（#347）",
    "trigger_threshold": "反撃に転じる下限。既定値は 1.0（#347）"
  },
  "補足": ["重みは 0 以上の有限値であること"]
}
*/
struct CounterattackPreference {
    double weight = 1.0;
    double exit_cost_weight = 1.0;
    double trigger_threshold = 1.0;
};

/*
{
  "責務": { "CounterattackDecision": "反撃の発火の結果（スコアと発火の有無）を表す" },
  "フィールド": {
    "score": "CounterattackTrigger の値",
    "trigger": "閾値以上なら true"
  }
}
*/
struct CounterattackDecision {
    double score = 0.0;
    bool trigger = false;
};

/*
{
  "責務": { "ExitPreference": "離脱の判断の床と余裕を保持する。Pwin と戦術的安全は hard floor として優先する" },
  "フィールド": {
    "pwin_floor": "Pwin の hard floor。下回ると離脱する。既定値は 0.5（#347）",
    "tactical_safety_floor": "戦術的安全の hard floor。下回ると離脱する。既定値は 0.5（#347）",
    "exit_margin": "離脱の価値が留まる価値を上回る必要がある差。既定値は 0.1（#347）",
    "identity_floor": "稲庭の同一性の記録の床。下回った場合は記録のみ行う。既定値は 0.5（#347）"
  },
  "補足": ["全て 0〜1 の範囲であること"]
}
*/
struct ExitPreference {
    double pwin_floor = 0.5;
    double tactical_safety_floor = 0.5;
    double exit_margin = 0.1;
    double identity_floor = 0.5;
};

/*
{
  "責務": { "ExitValues": "離脱の判断の入力（留まる価値・離れる価値・Pwin・戦術的安全・同一性の記録）を表す" },
  "フィールド": {
    "stay_value": "稲庭形に留まる価値（StayValue）",
    "exit_value": "離れる価値（ExitValue）",
    "pwin": "勝率の見積もり（0〜1）",
    "tactical_safety": "戦術的安全（0〜1）",
    "identity_score": "稲庭の同一性の度合い（0〜1）"
  }
}
*/
struct ExitValues {
    double stay_value = 0.0;
    double exit_value = 0.0;
    double pwin = 0.0;
    double tactical_safety = 0.0;
    double identity_score = 0.0;
};

/*
{
  "責務": { "ExitResult": "離脱の判断の結果と、同一性の床を下回ったかの記録を表す" },
  "フィールド": {
    "decision": "Stay・ExitForValue・ExitForSafety のいずれか",
    "identity_below_floor": "同一性の度合いが床を下回ったか（記録用）"
  }
}
*/
struct ExitResult {
    ExitDecision decision = ExitDecision::Stay;
    bool identity_below_floor = false;
};

/*
{
  "責務": { "LossConversionCounts": "負けを引き分けに変えた数（LossToDrawConversion）の入力を表す" },
  "フィールド": {
    "losses": "負けの数",
    "converted_to_draws": "負けの局面から引き分けに持ち込んだ数"
  },
  "補足": ["converted_to_draws は losses 以下であること"]
}
*/
struct LossConversionCounts {
    int losses = 0;
    int converted_to_draws = 0;
};

/*
{
  "責務": { "TimeControlTally": "時間制御ごとの対局数・勝数・時計による勝ち数を表す。Rating は含めない" },
  "フィールド": {
    "games": "対局数",
    "wins": "勝ち数",
    "clock_wins": "時計（時間切れ）による勝ち数"
  },
  "補足": ["wins は games 以下、clock_wins は wins 以下であること"]
}
*/
struct TimeControlTally {
    int games = 0;
    int wins = 0;
    int clock_wins = 0;
};

/*
{
  "責務": { "TimeControlMatrix": "時間制御ごとの集計を分けて保持する（時計だけで勝つ場合と盤上で勝つ場合を区別する）" },
  "フィールド": {
    "tallies": "TimeControl の宣言順に並ぶ集計"
  }
}
*/
struct TimeControlMatrix {
    std::array<TimeControlTally, kTimeControlCount> tallies{};
};

/*
{
  "責務": { "HistoricalEntry": "歴史再構成データセットの1件を表す。由来（provenance）を必ず持つ" },
  "フィールド": {
    "id": "件の識別子",
    "bucket": "HistoricalBucket の区分",
    "provenance": "source-confirmed・reconstructed・AI-generated のいずれか",
    "source": "出典または再構成の根拠。空でもよいのは AI-generated だけ"
  }
}
*/
struct HistoricalEntry {
    std::string id;
    HistoricalBucket bucket = HistoricalBucket::Original;
    Provenance provenance = Provenance::AiGenerated;
    std::string source;
};

/*
{
  "責務": { "ProvenanceSplit": "由来ごとに分けた歴史データの一覧を表す（混ぜずに分離する）" },
  "フィールド": {
    "source_confirmed": "出典が確認された件",
    "reconstructed": "再構成された件",
    "ai_generated": "AI が生成した件"
  }
}
*/
struct ProvenanceSplit {
    std::vector<HistoricalEntry> source_confirmed;
    std::vector<HistoricalEntry> reconstructed;
    std::vector<HistoricalEntry> ai_generated;
};

/*
{
  "責務": { "FailureSignals": "修復ループで観測された失敗の兆候を表す。各フィールドが1つの失敗の種類に対応する" },
  "フィールド": {
    "structural_hole": "陣形に穴がある（StructuralHole）",
    "waiting_reserve_exhausted": "待機手の余力が尽きた（WaitingReserveExhaustion）",
    "unavoidable_break": "避けられない打開を迫られた（UnavoidableBreak）",
    "king_trap": "玉が詰まされる形になった（KingTrap）",
    "material_concession": "駒損を強いられた（MaterialConcession）",
    "repetition_loss_or_draw": "反復で負けまたは引き分けになった（RepetitionLossOrDraw）",
    "clock_failure": "時計の切れ負けになった（ClockFailure）",
    "late_counterattack": "反撃が遅れた（LateCounterattack）",
    "no_escape_route": "稲庭形から安全に変形する経路が無い（NoEscapeRoute）"
  },
  "補足": ["既定値は全て false（兆候なし）。兆候の判定は呼び出し側が行う"]
}
*/
struct FailureSignals {
    bool structural_hole = false;
    bool waiting_reserve_exhausted = false;
    bool unavoidable_break = false;
    bool king_trap = false;
    bool material_concession = false;
    bool repetition_loss_or_draw = false;
    bool clock_failure = false;
    bool late_counterattack = false;
    bool no_escape_route = false;
};

/*
{
  "責務": { "ExploiterSpec": "exploiter population の1体（識別子・攻め方・由来）を表す" },
  "フィールド": {
    "id": "exploiter の識別子。空は不可で、population 内で重複できない",
    "attack": "攻め方の種類",
    "provenance": "由来（source-confirmed・reconstructed・AI-generated を混ぜない）"
  },
  "補足": ["出典の要件の検査は行わない。出典の確認が必要な由来は HistoricalEntry で扱う"]
}
*/
struct ExploiterSpec {
    std::string id;
    ExploiterAttack attack = ExploiterAttack::CentralBuildup;
    Provenance provenance = Provenance::AiGenerated;
};

/*
{
  "責務": { "PureReferenceInputs": "Pure / Reference の5つの参照が使う入力をまとめて表す。参照は1つの項だけを評価し、他の入力は無視する" },
  "フィールド": {
    "features": "稲庭領域の特徴量（適合度と低い陣形の度合いに使う）",
    "preference": "稲庭領域の適合度の重みと閾値",
    "waiting": "待機手の余力の入力",
    "break_inputs": "打開責任の入力",
    "commitment": "相手の強制的な譲歩量の入力"
  }
}
*/
struct PureReferenceInputs {
    InaniwaFeatures features;
    InaniwaPreference preference;
    WaitingMoves waiting;
    BreakInputs break_inputs;
    CommitmentFeatures commitment;
};

/*
{
  "責務": { "PureReferenceWeights": "Pure / Reference の各参照の重みを保持する。各参照の重みは対応する1項に掛かる" },
  "フィールド": {
    "inaniwa_historical": "pure_inaniwa_historical_v1 の重み（稲庭領域の適合度）。既定値は 1.0（#347）",
    "waiting_move_economy": "pure_waiting_move_economy_v1 の重み（待機手の余力）。既定値は 1.0（#347）",
    "break_responsibility": "pure_break_responsibility_v1 の重み（打開責任）。既定値は 1.0（#347）",
    "low_structure_defense": "pure_low_structure_defense_v1 の重み（低い陣形の度合い）。既定値は 1.0（#347）",
    "forced_commitment": "pure_forced_commitment_v1 の重み（相手の強制的な譲歩量）。既定値は 1.0（#347）"
  },
  "補足": ["重みは 0 以上の有限値であること。既定値は #347 の初期値で、実測の後に見直す"]
}
*/
struct PureReferenceWeights {
    double inaniwa_historical = 1.0;    // #347 既定値（初期値。実測の後に見直す）
    double waiting_move_economy = 1.0;  // #347 既定値（初期値。実測の後に見直す）
    double break_responsibility = 1.0;  // #347 既定値（初期値。実測の後に見直す）
    double low_structure_defense = 1.0; // #347 既定値（初期値。実測の後に見直す）
    double forced_commitment = 1.0;     // #347 既定値（初期値。実測の後に見直す）
};

// 稲庭領域の作物状態の名前を返す
[[nodiscard]] std::string_view crop_state_name(CropState state);

// 作物状態が稲庭領域の内側かを返す（EscapeField・Descendant・Outside は外側）
[[nodiscard]] bool is_inside_inaniwa(CropState state);

// 歴史 bucket の名前を返す
[[nodiscard]] std::string_view historical_bucket_name(HistoricalBucket bucket);

// 修復ループの失敗の種類の名前を返す
[[nodiscard]] std::string_view failure_kind_name(FailureKind kind);

// 観測された兆候を失敗の種類の一覧（種類の順）に変換する。兆候が無ければ空
[[nodiscard]] std::vector<FailureKind> classify_failures(const FailureSignals& signals);

// exploiter の攻め方の名前を返す
[[nodiscard]] std::string_view exploiter_attack_name(ExploiterAttack attack);

// exploiter population の識別子が空でなく重複しないかを検査する。不正なら invalid_argument
void validate_exploiter_population(std::span<const ExploiterSpec> population);

// exploiter を population の末尾に加えた新しい一覧を返す。元の一覧は変えない。検査に通らなければ invalid_argument
[[nodiscard]] std::vector<ExploiterSpec> add_exploiter(std::span<const ExploiterSpec> population,
                                                       const ExploiterSpec& spec);

// Pure / Reference の参照実装の名前を返す
[[nodiscard]] std::string_view pure_reference_name(PureReference reference);

// Pure / Reference の参照実装の1項だけの評価値（重み付き）を返す。他の項は評価しない
[[nodiscard]] double pure_reference_value(PureReference reference, const PureReferenceInputs& inputs,
                                          const PureReferenceWeights& weights);

// 稲庭領域の適合度の重みと閾値が有効かを検査する
void validate_preference(const InaniwaPreference& preference);

// 稲庭領域の適合度（InaniwaAffinity）を 0〜1 で返す
[[nodiscard]] double inaniwa_affinity(const InaniwaFeatures& features, const InaniwaPreference& preference);

// 適合度が稲庭領域の閾値以上かを返す
[[nodiscard]] bool in_inaniwa_territory(double affinity, const InaniwaPreference& preference);

// 安全な待機手の余力（WaitingReserve）を返す
[[nodiscard]] int waiting_reserve(const WaitingMoves& moves);

// 待機の循環を、生産的・中立・禁止のいずれかに分類する
[[nodiscard]] CycleVerdict classify_waiting_cycle(const WaitingCycleRecord& record, const RepetitionPolicy& policy);

// 打開責任（BreakResponsibility）を -1〜1 で返す。正は自分が動かす責任があることを表す
[[nodiscard]] double break_responsibility(const BreakInputs& inputs);

// 相手の強制的な譲歩量（ForcedCommitment）を返す
[[nodiscard]] double forced_commitment(const CommitmentFeatures& features);

// 反撃の発火（CounterattackTrigger）を判定する
[[nodiscard]] CounterattackDecision counterattack_trigger(const CounterattackFeatures& features,
                                                          const CounterattackPreference& preference);

// 離脱の判断（StayValue と ExitValue、hard floor）を行う
[[nodiscard]] ExitResult decide_exit(const ExitValues& values, const ExitPreference& preference);

// 負けを引き分けに変えた割合（LossToDrawConversion）を返す。負けが無い場合は空
[[nodiscard]] std::optional<double> loss_to_draw_conversion(const LossConversionCounts& counts);

// 対局の結果を価値（0〜1）に変換する。引き分けは RepetitionPolicy の draw_value を使う
[[nodiscard]] double outcome_score(GameOutcome outcome, const RepetitionPolicy& policy);

// 時間制御の種類ごとに1局を記録する
void record_game(TimeControlMatrix& matrix, TimeControl control, GameOutcome outcome, bool won_by_clock);

// 時間制御ごとの勝率を返す。対局が無い場合は空
[[nodiscard]] std::optional<double> win_rate(const TimeControlMatrix& matrix, TimeControl control);

// 時計によらない勝率（盤上の勝ち）を返す。対局が無い場合は空
[[nodiscard]] std::optional<double> clock_independent_win_rate(const TimeControlMatrix& matrix, TimeControl control);

// 歴史データを由来ごとに分離する。不正な件があれば invalid_argument
[[nodiscard]] ProvenanceSplit split_by_provenance(std::span<const HistoricalEntry> entries);

} // namespace kadoka::inaniwa
