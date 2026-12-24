#pragma once

/*
{
  "責務": {
    "hyper_alcohol": "ハイパーアルコール（Issue #348）の純粋部分を提供する。鬼殺し系の枝の分類（Family・Provenance・状態名）、アルコール濃度・桂の価値・鬼殺し価値・回収価値・奇襲依存度の式、既知の反駁を持つ RefutationMap を、局面から抽出済みの数値を入力とする純粋関数として実装する"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "盤面・合法手の取得、探索、対局評価、学習は含まない。入力の数値は呼び出し側が Core や評価器から作る（依存: #217 Core adapter、#323 GUI、学習基盤）",
    "式の係数は Issue #348 の本文どおり全て 1（係数の追加はしない）",
    "状態遷移の閾値（SOBER_SETUP から HIGH など）は対局評価に依存するため未実装（依存: 対局評価、Issue #348）"
  ]
}
*/

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace kadoka::hyper_alcohol {

/*
{
  "責務": { "BranchFamily": "鬼殺し Family に属する枝の種類を表す。Outside は Family の外であり、制約違反として扱う" },
  "補足": [
    "ClassicOnigoroshi は古典鬼殺し、NewOnigoroshi は新鬼殺し、IshidaTransition と ThirdFileRookTransition は石田流・三間飛車への変形",
    "Descendant は AI が発見した鬼殺しの派生。Outside 以外が鬼殺し Family（strategy_identity = 鬼殺しFamily）に含まれる"
  ]
}
*/
enum class BranchFamily {
    ClassicOnigoroshi,
    NewOnigoroshi,
    IshidaTransition,
    ThirdFileRookTransition,
    Descendant,
    Outside,
};

/*
{
  "責務": { "Provenance": "枝・データの由来を表す。原典や解説に由来するものと AI 生成のものを分離する" },
  "補足": [
    "CLASSICAL_ONIGOROSHI から DESCENDANT までは Issue #348 の dataset provenance 一覧に対応する",
    "AiRepairedBranch は RefutationMap の反駁後に AI が修復した枝を表す"
  ]
}
*/
enum class Provenance {
    ClassicOnigoroshi,
    KnownClassicalDefense,
    NewOnigoroshi,
    IshidaTransition,
    LongGameTransition,
    ModernEngineRefutation,
    AiRepairedBranch,
    Recovery,
    SecondAttack,
    Descendant,
};

/*
{
  "責務": { "AlcoholState": "攻めの段階を表す。履歴を使う遷移は対局評価に依存するため扱わず、濃度からの段階判定（alcohol_state_for_concentration）のみ提供する" }
}
*/
enum class AlcoholState {
    SoberSetup,
    FirstShot,
    High,
    Hyper,
    TrapTriggered,
    Resisted,
    Hangover,
    SwitchDrink,
    SecondRound,
    Descendant,
    Outside,
};

/*
{
  "責務": { "IdentityMode": "相手が戦法を事前に知っているかを表す。SurpriseDependency の計算に使う" }
}
*/
enum class IdentityMode {
    OpenIdentity,
    HiddenIdentity,
};

/*
{
  "責務": { "to_string": "BranchFamily を表示用の名前へ変換する" },
  "処理": ["enum の値を対応する英字名へ変換する"],
  "引数": { "family": "変換する枝の種類" },
  "戻り値": { "name": "英字名（例: ClassicOnigoroshi）" },
  "補足": ["テレメトリ JSON のキーとして使う"]
}
*/
std::string_view to_string(BranchFamily family);

/*
{
  "責務": { "to_string": "Provenance を表示用の名前へ変換する" },
  "処理": ["enum の値を対応する英字名へ変換する"],
  "引数": { "provenance": "変換する由来" },
  "戻り値": { "name": "英字名（例: AiRepairedBranch）" }
}
*/
std::string_view to_string(Provenance provenance);

/*
{
  "責務": { "to_string": "AlcoholState を表示用の名前へ変換する" },
  "引数": { "state": "変換する攻めの段階" },
  "戻り値": { "name": "英字名（例: SwitchDrink）" }
}
*/
std::string_view to_string(AlcoholState state);

/*
{
  "責務": { "within_identity": "BranchFamily が鬼殺し Family の内側かを判定する（strategy_identity 制約の検査）" },
  "引数": { "family": "判定する枝の種類" },
  "戻り値": { "inside": "Outside 以外なら true" },
  "補足": ["Outside の手は制約違反として扱い、自己対局の対象から外す"]
}
*/
bool within_identity(BranchFamily family);

/*
{
  "責務": { "ConcentrationFeatures": "AlcoholConcentration の入力を表す。各項は 0 以上の有限値" },
  "フィールド": {
    "tactical_commitment": "戦術的な踏み込みの度合い",
    "irreversible_attack_moves": "後戻りできない攻めの手の数",
    "sacrifice_amount": "犠牲にした駒の価値の合計",
    "king_exposure": "自玉の露出の度合い",
    "knight_overextension": "桂の伸び過ぎの度合い"
  }
}
*/
struct ConcentrationFeatures {
    double tactical_commitment = 0.0;
    double irreversible_attack_moves = 0.0;
    double sacrifice_amount = 0.0;
    double king_exposure = 0.0;
    double knight_overextension = 0.0;
};

/*
{
  "責務": { "alcohol_concentration": "攻めの濃度（AlcoholConcentration）を式どおりに合計する。高濃度ほど爆発力と refutation risk の両方が上がる" },
  "処理": [
    "各項が 0 以上の有限値かを検査する",
    "5 項を係数 1 で合計する"
  ],
  "引数": { "features": "濃度の各項" },
  "戻り値": { "concentration": "0 以上の濃度" },
  "エラー": { "std::invalid_argument": "いずれかの項が負、NaN、または無限大" },
  "補足": ["AlcoholConcentration = tactical_commitment + irreversible_attack_moves + sacrifice_amount + king_exposure + knight_overextension（Issue #348 本文）"]
}
*/
double alcohol_concentration(const ConcentrationFeatures& features);

/*
{
  "責務": { "AdvancedKnightFeatures": "AdvancedKnightValue の入力を表す。正の項と罰の項を分けて持つ" },
  "フィールド": {
    "fork_pressure": "両取り圧力（正）",
    "square_control": "桂が利かせる要点の支配（正）",
    "tempo_gain": "手番の獲得（正）",
    "attack_synergy": "他の攻め駒との連携（正）",
    "capture_risk": "桂が取られる危険（罰）",
    "retreat_impossibility": "桂が退けない度合い（罰）",
    "stranded_probability": "桂が孤立する確率（罰。0 以上 1 以下）"
  },
  "補足": ["stranded_probability だけは確率のため 0 以上 1 以下であること"]
}
*/
struct AdvancedKnightFeatures {
    double fork_pressure = 0.0;
    double square_control = 0.0;
    double tempo_gain = 0.0;
    double attack_synergy = 0.0;
    double capture_risk = 0.0;
    double retreat_impossibility = 0.0;
    double stranded_probability = 0.0;
};

/*
{
  "責務": { "advanced_knight_value": "高跳びした桂の価値（AdvancedKnightValue）を式どおりに計算する。桂馬の高跳び歩の餌食を失敗として罰する" },
  "処理": [
    "各項が有限値で、負の項（capture_risk・retreat_impossibility・stranded_probability）が 0 以上かを検査する",
    "stranded_probability が 0 以上 1 以下かを検査する",
    "正の項の和から罰の項の和を引く"
  ],
  "引数": { "features": "桂の各項" },
  "戻り値": { "value": "桂の価値。負になりうる" },
  "エラー": { "std::invalid_argument": "項が NaN・無限大、罰の項が負、または stranded_probability が 0 から 1 の外" },
  "補足": ["AdvancedKnightValue = fork_pressure + square_control + tempo_gain + attack_synergy - capture_risk - retreat_impossibility - stranded_probability（Issue #348 本文）"]
}
*/
double advanced_knight_value(const AdvancedKnightFeatures& features);

/*
{
  "責務": { "OnigoroshiValueInput": "鬼殺しの価値の入力を表す。BestResponseValue は必須で、既定値を持たない" },
  "フィールド": {
    "best_response_value": "相手が最善応手を知っている前提の評価（必須）",
    "exploit_upside": "相手の誤りによる上振れ（0 以上）",
    "transition_value": "石田流・三間飛車など別の戦型への遷移の価値（0 以上）",
    "refutation_risk": "反駁される危険（0 以上）"
  },
  "補足": ["best_response_value は既定値を持たないため、組み立て時に必ず指定する（Issue #348 の「BestResponseValue を必ず持つ」）"]
}
*/
struct OnigoroshiValueInput {
    double best_response_value = 0.0;
    double exploit_upside = 0.0;
    double transition_value = 0.0;
    double refutation_risk = 0.0;
};

/*
{
  "責務": { "onigoroshi_value": "鬼殺しの価値（OnigoroshiValue）を式どおりに計算する。最善応手の評価を必ず含めるため、罠の期待値だけを最大化する弱い相手専用の評価にならない" },
  "処理": [
    "best_response_value が有限値かを検査する",
    "exploit_upside・transition_value・refutation_risk が 0 以上の有限値かを検査する",
    "BestResponseValue + ExploitUpside + TransitionValue - RefutationRisk を計算する"
  ],
  "引数": { "input": "鬼殺しの価値の各項" },
  "戻り値": { "value": "鬼殺しの価値" },
  "エラー": { "std::invalid_argument": "best_response_value が NaN・無限大、または他の項が負・NaN・無限大" },
  "補足": ["OnigoroshiValue = BestResponseValue + ExploitUpside + TransitionValue - RefutationRisk（Issue #348 本文）"]
}
*/
double onigoroshi_value(const OnigoroshiValueInput& input);

/*
{
  "責務": { "RecoveryInput": "攻めが止まった後の回収（RecoveryValue）の入力を表す" },
  "フィールド": {
    "survival": "生き残りの評価（正）",
    "transition_quality": "別の戦型への移行の質（正）",
    "compensation": "代償の回収（正）",
    "future_attack": "将来の攻めの余地（正）",
    "permanent_structure_loss": "恒久的な形の損失（罰）"
  }
}
*/
struct RecoveryInput {
    double survival = 0.0;
    double transition_quality = 0.0;
    double compensation = 0.0;
    double future_attack = 0.0;
    double permanent_structure_loss = 0.0;
};

/*
{
  "責務": { "recovery_value": "攻めが止まった後の回収価値（RecoveryValue）を式どおりに計算する" },
  "処理": [
    "各項が有限値で、permanent_structure_loss が 0 以上かを検査する",
    "正の項の和から permanent_structure_loss を引く"
  ],
  "引数": { "input": "回収の各項" },
  "戻り値": { "value": "回収価値。負になりうる" },
  "エラー": { "std::invalid_argument": "項が NaN・無限大、または permanent_structure_loss が負" },
  "補足": ["RecoveryValue = survival + transition_quality + compensation + future_attack - permanent_structure_loss（Issue #348 本文）"]
}
*/
double recovery_value(const RecoveryInput& input);

/*
{
  "責務": { "surprise_dependency": "奇襲への依存度（SurpriseDependency）を計算する。正の値ほど相手が知らない時だけ勝てる度合いが大きい" },
  "処理": [
    "両方の勝率が 0 以上 1 以下かを検査する",
    "WinRate(hidden) - WinRate(open) を返す"
  ],
  "引数": {
    "win_rate_hidden": "HIDDEN_IDENTITY での勝率",
    "win_rate_open": "OPEN_IDENTITY での勝率"
  },
  "戻り値": { "dependency": "奇襲依存度。-1 から 1 の範囲" },
  "エラー": { "std::invalid_argument": "いずれかの勝率が 0 から 1 の外、NaN、または無限大" },
  "補足": ["完成条件は OPEN_IDENTITY でも戦えること。そのため依存度が小さいほど良い"]
}
*/
double surprise_dependency(double win_rate_hidden, double win_rate_open);

/*
{
  "責務": { "OnigoroshiAffinityInput": "Oni Territory の親和度（OnigoroshiAffinity）の入力を表す。仮の既定式（筋の被覆率、#348）の入力に使う" },
  "フィールド": {
    "passable_files": "鬼殺しの候補手が通る筋の数（0 以上、total_files 以下）",
    "total_files": "筋の総数（将棋盤の 9 筋。1 以上）"
  },
  "補足": [
    "Issue #348 に OnigoroshiAffinity の式がないため、既定式は仮の式である（#348）",
    "候補手が通る筋を数える処理は Core に依存するため、ここでは数だけを受け取る"
  ]
}
*/
struct OnigoroshiAffinityInput {
    int passable_files = 0;
    int total_files = 9;
};

/*
{
  "責務": { "onigoroshi_affinity": "Oni Territory の親和度を、鬼殺しの候補手が通る筋の割合として返す（仮の既定式、#348）" },
  "処理": [
    "total_files が 1 以上かを検査する",
    "passable_files が 0 以上 total_files 以下かを検査する",
    "passable_files を total_files で割った値を返す"
  ],
  "引数": { "input": "筋の数の入力" },
  "戻り値": { "affinity": "0 以上 1 以下の親和度" },
  "エラー": { "std::invalid_argument": "total_files が 1 未満、または passable_files が 0 から total_files の外" },
  "補足": [
    "既定式（仮、#348）: OnigoroshiAffinity = passable_files / total_files",
    "退けた案と理由は doc/ai/HYPER_ALCOHOL_V1.md の「親和度の既定式」を参照"
  ]
}
*/
double onigoroshi_affinity(const OnigoroshiAffinityInput& input);

/*
{
  "責務": { "AlcoholThresholds": "攻めの段階を濃度から判定するための閾値を表す。既定値はすべて仮の値である（#348、対局評価で置き換える）" },
  "フィールド": {
    "first_shot": "SoberSetup から FirstShot へ入る最小の濃度（仮の値、#348）",
    "high": "FirstShot から High へ入る最小の濃度（仮の値、#348）",
    "hyper": "High から Hyper へ入る最小の濃度（仮の値、#348）"
  },
  "補足": ["0 以上の有限値で、first_shot <= high <= hyper であること"]
}
*/
struct AlcoholThresholds {
    double first_shot = 1.0; // 仮の値（#348）
    double high = 2.0;       // 仮の値（#348）
    double hyper = 3.0;      // 仮の値（#348）
};

/*
{
  "責務": { "alcohol_state_for_concentration": "攻めの濃度から攻めの段階を判定する。履歴を使う遷移（TrapTriggered など）は扱わない" },
  "処理": [
    "濃度が 0 以上の有限値かを検査する",
    "閾値が 0 以上の有限値で、first_shot <= high <= hyper かを検査する",
    "濃度が hyper 以上なら Hyper、high 以上なら High、first_shot 以上なら FirstShot、それ未満なら SoberSetup を返す"
  ],
  "引数": { "concentration": "AlcoholConcentration の値", "thresholds": "段階の閾値" },
  "戻り値": { "state": "SoberSetup・FirstShot・High・Hyper のいずれか" },
  "エラー": { "std::invalid_argument": "濃度または閾値が NaN、無限大、負、または閾値の順序が不正" },
  "補足": [
    "濃度だけで決める静的な判定である。罠の発動・反撃・二日酔いなど履歴による遷移は対局評価の後に扱う",
    "既定の閾値は仮の値（#348）"
  ]
}
*/
AlcoholState alcohol_state_for_concentration(double concentration, const AlcoholThresholds& thresholds);

/*
{
  "責務": { "OnigoroshiFeature": "Oni Territory（鬼殺しへの親和度）の局面の特徴の種類を表す。局面からの抽出は Core に依存するため、ここでは種類の名前だけを提供する" },
  "補足": [
    "Issue #348 の Oni Territory の feature 一覧（14 項目）に対応する",
    "親和度の式（O(position) = OnigoroshiAffinity）は Issue #348 に定義がないため、仮の既定式を onigoroshi_affinity に置く（#348）。局面からの特徴抽出は未実装（Core 依存）"
  ]
}
*/
enum class OnigoroshiFeature {
    KnightAdvanceToCenter,      // 7筋/中央への桂進出
    KnightTrajectory,           // 7七桂 / 6五桂系の trajectory
    BishopLine,                 // 角道
    BishopExchangeState,        // 角交換状態
    File7PawnPosition,          // 7筋歩位
    RookOnFile7,                // 飛車の7筋参加
    OpponentFile6And7Defense,   // 相手の6筋/7筋の守りの形
    GoldSilverDefense,          // 金銀の守りの配置
    TacticalForkAvailability,   // 両取りの可否
    KingStillnessExposure,      // 玉の静止・露出
    AttackTempo,                // 攻めの手番
    AdvancedKnightRetreatRoute, // 高跳びした桂の退路
    TransitionToIshidaOrRook,   // 石田流・三間飛車への移行
    TrapFamiliarity,            // 罠への習熟
};

/*
{
  "責務": { "AntiRefutationKind": "既知の反駁の後に戦える形を作るための変形の種類を表す。探索は依存先（探索・Core）に依存するため、ここでは種類だけを提供する" },
  "補足": ["Issue #348 の Anti-Refutation Search の 8 種に対応する"]
}
*/
enum class AntiRefutationKind {
    OneMoveEarlierDeviation,     // 1手前からの逸脱
    MoveOrderChange,             // 手順の入れ替え
    DelayedKnightJump,           // 桂跳ねの遅延
    AngleExchangeTiming,         // 角交換の時機の変更
    RookRelocation,              // 飛車の配置換え
    PawnSacrifice,               // 歩の犠牲
    TransposeToIshida,           // 石田流への転換
    AbortAttackKeepCompensation, // 攻めを中止して代償を保つ
};

/*
{
  "責務": { "ExploiterKind": "対策済み相手（exploiter 群）の種類を表す。学習基盤に依存するため、ここでは種類だけを提供する" },
  "補足": [
    "Issue #348 の exploiter population の 8 種に、AI 自身が発見した鬼殺し破り（DiscoveredRefuter）を加えた 9 種",
    "DiscoveredRefuter は Issue #348 本文の「AI 自身に新しい鬼殺し破りを発見させる」に対応する"
  ]
}
*/
enum class ExploiterKind {
    ClassicalRefutationBot,  // 古典的な反駁を指す相手
    MaterialPreservationBot, // 駒損を避ける相手
    KingCounterattackBot,    // 玉側からの反撃を狙う相手
    AdvancedKnightHunter,    // 高跳びした桂を狙う相手
    CalmDevelopmentBot,      // 落ち着いた駒組みの相手
    BookPerfectDefender,     // 定跡どおりに受ける相手
    TacticalSolver,          // 戦術計算に長けた相手
    StrongGeneralEngine,     // 強い汎用エンジン
    DiscoveredRefuter,       // AI が発見した鬼殺し破り
};

/*
{
  "責務": { "KnownDefenseKind": "対策済み相手の教師データで優先する既知の受けの種類を表す。教師データの生成は学習基盤に依存するため、ここでは種類だけを提供する" },
  "補足": ["Issue #348 の known-defense-first training の受けの一覧に対応する"]
}
*/
enum class KnownDefenseKind {
    ClassicalDefense,       // 古典的な受け
    GoldDefense,            // 金で受ける筋
    KnightJumpBlock,        // 桂跳ねを封じる手
    BishopExchangeChoice,   // 角交換の拒否または選択
    File7Counterattack,     // 7筋からの反撃
    KingLeftInCenterPunish, // 居玉を咎める手
    AdvancedKnightTrap,     // 高跳びした桂への罠
    SafeDevelopment,        // 安全な駒組み
};

/*
{
  "責務": { "RepairLoopStage": "修復ループの段階を表す。段階の順序だけを定め、各段階の処理は依存先（対局評価・学習基盤）に任せる" },
  "補足": ["Issue #348 の Repair Loop（Onigoroshi → exploiter refutes → RefutationMap update → branch mutation → transition/recovery repair → rematch）に対応する"]
}
*/
enum class RepairLoopStage {
    Onigoroshi,
    ExploiterRefutes,
    RefutationMapUpdate,
    BranchMutation,
    TransitionRecoveryRepair,
    Rematch,
};

/*
{
  "責務": { "to_string": "OnigoroshiFeature を表示用の名前へ変換する" },
  "引数": { "feature": "変換する特徴の種類" },
  "戻り値": { "name": "英字名（例: KnightTrajectory）" }
}
*/
std::string_view to_string(OnigoroshiFeature feature);

/*
{
  "責務": { "to_string": "AntiRefutationKind を表示用の名前へ変換する" },
  "引数": { "kind": "変換する変形の種類" },
  "戻り値": { "name": "英字名（例: TransposeToIshida）" }
}
*/
std::string_view to_string(AntiRefutationKind kind);

/*
{
  "責務": { "to_string": "ExploiterKind を表示用の名前へ変換する" },
  "引数": { "kind": "変換する exploiter の種類" },
  "戻り値": { "name": "英字名（例: DiscoveredRefuter）" }
}
*/
std::string_view to_string(ExploiterKind kind);

/*
{
  "責務": { "to_string": "KnownDefenseKind を表示用の名前へ変換する" },
  "引数": { "kind": "変換する受けの種類" },
  "戻り値": { "name": "英字名（例: GoldDefense）" }
}
*/
std::string_view to_string(KnownDefenseKind kind);

/*
{
  "責務": { "to_string": "RepairLoopStage を表示用の名前へ変換する" },
  "引数": { "stage": "変換する修復ループの段階" },
  "戻り値": { "name": "英字名（例: BranchMutation）" }
}
*/
std::string_view to_string(RepairLoopStage stage);

/*
{
  "責務": { "next_repair_stage": "修復ループの次の段階を返す。Rematch の次は Onigoroshi に戻る循環である" },
  "処理": ["Onigoroshi から Rematch までの順に次の段階を選ぶ", "Rematch の次は Onigoroshi とする"],
  "引数": { "stage": "現在の段階" },
  "戻り値": { "next": "次の段階" },
  "補足": ["循環の定義は Issue #348 の Repair Loop の矢印に従う。段階の実行条件は持たない"]
}
*/
RepairLoopStage next_repair_stage(RepairLoopStage stage);

/*
{
  "責務": { "PureReferenceKind": "Issue #348 の Pure/Reference に並ぶ参照の識別名の種類を表す。識別名だけを定め、参照版の実行は持たない" },
  "補足": [
    "ClassicOnigoroshi、NewOnigoroshi、AdvancedKnightAttack、RefutationMapPure、TrapSoundnessTradeoff の5つは、順に pure_classical_onigoroshi_v1、pure_new_onigoroshi_v1、pure_advanced_knight_attack_v1、pure_refutation_map_v1、pure_trap_soundness_tradeoff_v1 に対応する",
    "参照版の評価や対局は依存先（探索・対局評価）に任せる（依存: #348 の後続単位）"
  ]
}
*/
enum class PureReferenceKind {
    ClassicOnigoroshi,
    NewOnigoroshi,
    AdvancedKnightAttack,
    RefutationMapPure,
    TrapSoundnessTradeoff,
};

/*
{
  "責務": { "to_string": "PureReferenceKind を Issue #348 の参照の識別名へ変換する" },
  "引数": { "kind": "変換する参照の種類" },
  "戻り値": { "name": "識別名（例: pure_classical_onigoroshi_v1）" }
}
*/
std::string_view to_string(PureReferenceKind kind);

/*
{
  "責務": { "pure_reference_from_name": "参照の識別名から種類を引く。未知の名前は空を返す" },
  "処理": ["全種類の識別名と完全一致するものを探す", "一致しなければ空を返す"],
  "引数": { "name": "識別名（例: pure_new_onigoroshi_v1）" },
  "戻り値": { "kind": "一致した種類。未知の名前なら std::nullopt" }
}
*/
std::optional<PureReferenceKind> pure_reference_from_name(std::string_view name);

/*
{
  "責務": { "all_pure_reference_kinds": "参照の種類を Issue #348 に書かれた順で返す" },
  "戻り値": { "kinds": "全種類の列。内容は変更されない静的な配列への参照" }
}
*/
std::span<const PureReferenceKind> all_pure_reference_kinds();

/*
{
  "責務": { "RefutationMap": "鬼殺しの枝ごとの既知の最善応手と反駁を保持し、死んだ枝を自己対局の対象から外す" },
  "フィールド": {
    "branches_": "枝ID から枝の情報（Family・Provenance・既知の最善応手・反駁の有無）への対応",
    "order_": "枝の登録順。一覧の決定性に使う"
  },
  "補足": [
    "反駁された枝は死んだ枝として扱い、自己対局の候補から除く",
    "修復した枝は別の枝IDで AiRepairedBranch として登録する。元の死んだ枝は残す"
  ]
}
*/
class RefutationMap {
  public:
    /*
    {
      "責務": { "add_branch": "枝を1つ登録する（既定では生存）" },
      "処理": ["枝IDが空、または登録済みでないかを検査する", "枝の情報を登録順に記録する"],
      "引数": {
        "branch_id": "枝の一意なID",
        "family": "枝の種類",
        "provenance": "枝の由来"
      },
      "戻り値": { "なし": "" },
      "副作用": { "branches_": "枝を追加する" },
      "エラー": { "std::invalid_argument": "枝IDが空、または同じIDが登録済み" }
    }
    */
    void add_branch(std::string branch_id, BranchFamily family, Provenance provenance);

    /*
    {
      "責務": { "add_refutation": "枝に既知の反駁（最善応手）を記録し、その枝を死んだ枝にする" },
      "処理": ["枝IDが登録済みかを検査する", "反駁の手が空でないかを検査する", "既知の最善応手へ同じ手を重複なしで追加する"],
      "引数": {
        "branch_id": "反駁される枝のID",
        "defense_move": "既知の最善応手（USI 形式などの手の表記）"
      },
      "戻り値": { "なし": "" },
      "副作用": { "branches_": "反駁の情報を更新する" },
      "エラー": { "std::invalid_argument": "枝IDが未登録、または反駁の手が空" }
    }
    */
    void add_refutation(const std::string& branch_id, const std::string& defense_move);

    /*
    {
      "責務": { "is_refuted": "枝が既知の反駁を持つ（死んだ枝）かを判定する" },
      "引数": { "branch_id": "判定する枝のID" },
      "戻り値": { "refuted": "既知の反駁があれば true" },
      "エラー": { "std::invalid_argument": "枝IDが未登録" }
    }
    */
    bool is_refuted(const std::string& branch_id) const;

    /*
    {
      "責務": { "known_best_defenses": "枝の既知の最善応手の一覧を返す" },
      "引数": { "branch_id": "対象の枝のID" },
      "戻り値": { "moves": "登録順の最善応手。反駁がなければ空" },
      "エラー": { "std::invalid_argument": "枝IDが未登録" }
    }
    */
    std::vector<std::string> known_best_defenses(const std::string& branch_id) const;

    /*
    {
      "責務": { "selfplay_targets": "自己対局の候補から、死んだ枝と鬼殺し Family の外の枝を除き、入力の順序を保って返す" },
      "処理": [
        "候補の各IDが登録済みかを検査する",
        "反駁のある枝を除く",
        "Family の外の枝を除く"
      ],
      "引数": { "candidates": "候補の枝IDの列" },
      "戻り値": { "targets": "残った枝IDの列（入力と同じ順序）" },
      "エラー": { "std::invalid_argument": "候補に未登録の枝IDが含まれる" },
      "補足": ["死んだ枝を何度も自己対局しないための除外であり、枝の数の上限は持たない"]
    }
    */
    std::vector<std::string> selfplay_targets(std::span<const std::string> candidates) const;

    /*
    {
      "責務": { "size": "登録された枝の数を返す" },
      "戻り値": { "count": "登録済みの枝の数" }
    }
    */
    std::size_t size() const;

  private:
    // 枝の情報。Family・Provenance・既知の最善応手を保持する
    struct BranchRecord {
        BranchFamily family = BranchFamily::Outside;
        Provenance provenance = Provenance::ClassicOnigoroshi;
        std::vector<std::string> known_best_defenses;
    };

    // 枝IDから枝の情報への対応
    std::unordered_map<std::string, BranchRecord> branches_;
    // 枝IDの登録順
    std::vector<std::string> order_;
};

} // namespace kadoka::hyper_alcohol
