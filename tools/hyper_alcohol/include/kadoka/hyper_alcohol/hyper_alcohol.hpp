#pragma once

/* {
  "責務": "[ハイパーアルコール（#348）の Core に依存しない純粋部分を提供する: 鬼殺し価値・急襲濃度・回収価値・奇襲依存度・territory の内積・状態、識別、由来の名前]",
  "依存": "[標準ライブラリのみ]",
  "補足": "[Core の局面・合法手・履歴、NN、対局は含めない。それらは口と仕様だけを残し、接続は後続の部品に任せる]"
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace kadoka::hyper_alcohol {

/* {
  "責務": "[AlcoholState: 急襲の段階を表す（#348 の状態一覧の11件）]",
  "値": "[SoberSetup: SOBER_SETUP] [FirstShot: FIRST_SHOT] [High: HIGH] [Hyper: HYPER] [TrapTriggered: TRAP_TRIGGERED] [Resisted: RESISTED] [Hangover: HANGOVER] [SwitchDrink: SWITCH_DRINK] [SecondRound: SECOND_ROUND] [Descendant: DESCENDANT] [Outside: OUTSIDE]"
} */
enum class AlcoholState : std::uint8_t {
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

/* {
  "責務": "[IdentityMode: 相手がハイパーアルコールの identity を知っているかを表す]",
  "値": "[Open: OPEN_IDENTITY（相手は知っている）] [Hidden: HIDDEN_IDENTITY（事前に知らせない）]"
} */
enum class IdentityMode : std::uint8_t {
    Open,
    Hidden,
};

/* {
  "責務": "[Provenance: 枝の由来を表す（原典・解説由来と AI 生成を分けるための10件）]",
  "値": "[ClassicalOnigoroshi: CLASSICAL_ONIGOROSHI] [KnownClassicalDefense: KNOWN_CLASSICAL_DEFENSE] [NewOnigoroshi: NEW_ONIGOROSHI] [IshidaTransition: ISHIDA_TRANSITION] [LongGameTransition: LONG_GAME_TRANSITION] [ModernEngineRefutation: MODERN_ENGINE_REFUTATION] [AiRepairedBranch: AI_REPAIRED_BRANCH] [Recovery: RECOVERY] [SecondAttack: SECOND_ATTACK] [Descendant: DESCENDANT]"
} */
enum class Provenance : std::uint8_t {
    ClassicalOnigoroshi,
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

/* {
  "責務": "[PureTechnique: 本部品が参照実装として提供する技法（#348 の Pure / Reference のうち Core 非依存の2件）]",
  "値": "[AdvancedKnightAttack: pure_advanced_knight_attack_v1] [TrapSoundnessTradeoff: pure_trap_soundness_tradeoff_v1]"
} */
enum class PureTechnique : std::uint8_t {
    AdvancedKnightAttack,
    TrapSoundnessTradeoff,
};

/* {
  "責務": "[HyperAlcoholSettings: 検査の下限など、設定化した初期値をまとめる（初期値は仮の値で、実測後に定義する #348）]",
  "フィールド": "[soundness_floor: 最善応手の価値の下限（[0,1]）] [open_identity_floor: OPEN_IDENTITY で戦えているとみなす勝率の下限（[0,1]）]",
  "補足": "[初期値は仮の値 #348]"
} */
struct HyperAlcoholSettings {
    double soundness_floor = 0.25;    /* 初期値は仮の値 #348 */
    double open_identity_floor = 0.5; /* 初期値は仮の値 #348 */
};

/* {
  "責務": "[AdvancedKnightInputs: 高跳びの桂の評価の入力（各項は [0,1]）をまとめる]",
  "フィールド": "[fork_pressure: 両取り圧力] [square_control: 升の支配] [tempo_gain: 手番の得] [attack_synergy: 攻めとの連携] [capture_risk: 取られる危険] [retreat_impossibility: 戻れなさ] [stranded_probability: 孤立の確率]"
} */
struct AdvancedKnightInputs {
    double fork_pressure = 0.0;
    double square_control = 0.0;
    double tempo_gain = 0.0;
    double attack_synergy = 0.0;
    double capture_risk = 0.0;
    double retreat_impossibility = 0.0;
    double stranded_probability = 0.0;
};

/* {
  "責務": "[ConcentrationInputs: 急襲の濃度の入力（各項は [0,1]）をまとめる]",
  "フィールド": "[tactical_commitment: 戦術的な関与] [irreversible_attack_moves: 不可逆な攻めの手] [sacrifice_amount: 犠牲の量] [king_exposure: 玉の露出] [knight_overextension: 桂の伸びすぎ]"
} */
struct ConcentrationInputs {
    double tactical_commitment = 0.0;
    double irreversible_attack_moves = 0.0;
    double sacrifice_amount = 0.0;
    double king_exposure = 0.0;
    double knight_overextension = 0.0;
};

/* {
  "責務": "[OnigoroshiInputs: 鬼殺しの価値の入力（各項は [0,1]）をまとめる。最善応手の価値は必ず与える]",
  "フィールド": "[best_response_value: 相手が最善応手を知っている前提の価値] [exploit_upside: 罠による上振れ] [transition_value: 石田流・持久戦などへの遷移価値] [refutation_risk: 反駁される危険]"
} */
struct OnigoroshiInputs {
    double best_response_value = 0.0;
    double exploit_upside = 0.0;
    double transition_value = 0.0;
    double refutation_risk = 0.0;
};

/* {
  "責務": "[RecoveryInputs: 攻めが止まった後の回収価値の入力（各項は [0,1]）をまとめる]",
  "フィールド": "[survival: 生存] [transition_quality: 遷移の質] [compensation: 代償] [future_attack: 次の攻め] [permanent_structure_loss: 恒久的な構造の損失]"
} */
struct RecoveryInputs {
    double survival = 0.0;
    double transition_quality = 0.0;
    double compensation = 0.0;
    double future_attack = 0.0;
    double permanent_structure_loss = 0.0;
};

/* {
  "責務": "[advanced_knight_value: 高跳びの桂の価値を、正の項の和から負の項の和を引いて求める]",
  "処理": "[1: 各項が [0,1] の有限値か確かめ、外れたら invalid_argument] [2: fork_pressure・square_control・tempo_gain・attack_synergy の和から capture_risk・retreat_impossibility・stranded_probability の和を引く]",
  "引数": "[inputs: 桂の評価の入力]",
  "戻り値": "[value: 桂の価値（[-3,4]）]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の項は invalid_argument]"
} */
[[nodiscard]] double advanced_knight_value(const AdvancedKnightInputs& inputs);

/* {
  "責務": "[alcohol_concentration: 急襲の濃度を5項の和として求める（高いほど爆発力も反駁の危険も大きい）]",
  "処理": "[1: 各項が [0,1] の有限値か確かめ、外れたら invalid_argument] [2: 5項の和を返す]",
  "引数": "[inputs: 急襲の濃度の入力]",
  "戻り値": "[concentration: 濃度（[0,5]）]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の項は invalid_argument]"
} */
[[nodiscard]] double alcohol_concentration(const ConcentrationInputs& inputs);

/* {
  "責務": "[trap_value: 罠の価値を、相手の誤りの確率と罰の価値の積として求める]",
  "処理": "[1: 両引数が [0,1] の有限値か確かめ、外れたら invalid_argument] [2: 積を返す]",
  "引数": "[opponent_error_probability: 相手が誤る確率] [punishment_value: 誤りを罰する価値]",
  "戻り値": "[value: 罠の価値（[0,1]）]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の引数は invalid_argument]"
} */
[[nodiscard]] double trap_value(double opponent_error_probability, double punishment_value);

/* {
  "責務": "[onigoroshi_value: 鬼殺しの価値を、最善応手の価値に上振れと遷移を足し、反駁の危険を引いて求める]",
  "処理": "[1: 各項が [0,1] の有限値か確かめ、外れたら invalid_argument] [2: best + exploit + transition - risk を返す。最善応手の項を必ず含む]",
  "引数": "[inputs: 鬼殺しの価値の入力]",
  "戻り値": "[value: 鬼殺しの価値（[-1,2]）]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の項は invalid_argument]"
} */
[[nodiscard]] double onigoroshi_value(const OnigoroshiInputs& inputs);

/* {
  "責務": "[keeps_soundness: 罠の上振れだけに頼らず、最善応手の価値が下限以上かを判定する（弱い相手専用化の検査）]",
  "処理": "[1: 下限が [0,1] の有限値か確かめる] [2: inputs の最善応手の価値が下限以上なら true]",
  "引数": "[inputs: 鬼殺しの価値の入力] [floor: 最善応手の価値の下限]",
  "戻り値": "[ok: 下限以上なら true]",
  "副作用": "[なし]",
  "エラー": "[inputs の範囲外、または floor が [0,1] の外は invalid_argument]"
} */
[[nodiscard]] bool keeps_soundness(const OnigoroshiInputs& inputs, double floor);

/* {
  "責務": "[recovery_value: 攻めが止まった後の回収価値を、生存・遷移・代償・次の攻めの和から恒久的な損失を引いて求める]",
  "処理": "[1: 各項が [0,1] の有限値か確かめ、外れたら invalid_argument] [2: 正の4項の和から permanent_structure_loss を引く]",
  "引数": "[inputs: 回収価値の入力]",
  "戻り値": "[value: 回収価値（[-1,4]）]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の項は invalid_argument]"
} */
[[nodiscard]] double recovery_value(const RecoveryInputs& inputs);

/* {
  "責務": "[surprise_dependency: 奇襲への依存度を、非公開での勝率と公開での勝率の差として求める]",
  "処理": "[1: 両勝率が [0,1] の有限値か確かめる] [2: hidden - open を返す]",
  "引数": "[win_rate_hidden: HIDDEN_IDENTITY の勝率] [win_rate_open: OPEN_IDENTITY の勝率]",
  "戻り値": "[dependency: 奇襲依存度（[-1,1]）。正なら奇襲に依存している]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の勝率は invalid_argument]"
} */
[[nodiscard]] double surprise_dependency(double win_rate_hidden, double win_rate_open);

/* {
  "責務": "[open_identity_viable: OPEN_IDENTITY でも戦えているかを、勝率が下限以上かで判定する]",
  "処理": "[1: 勝率と下限が [0,1] の有限値か確かめる] [2: 勝率が下限以上なら true]",
  "引数": "[win_rate_open: OPEN_IDENTITY の勝率] [floor: 戦えているとみなす下限]",
  "戻り値": "[ok: 下限以上なら true]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の引数は invalid_argument]"
} */
[[nodiscard]] bool open_identity_viable(double win_rate_open, double floor);

/* {
  "責務": "[oni_affinity: 鬼殺し territory の親和度を、Core が求めた特徴と重みの内積として求める]",
  "処理": "[1: 特徴と重みの個数が等しく空でないか確かめる] [2: 特徴が [0,1]、重みが 0 以上の有限値か確かめる] [3: 内積を返す]",
  "引数": "[features: 局面の特徴（[0,1]）] [weights: 特徴ごとの重み（0以上）]",
  "戻り値": "[affinity: 親和度]",
  "副作用": "[なし]",
  "エラー": "[個数の不一致・空・範囲外は invalid_argument]"
} */
[[nodiscard]] double oni_affinity(std::span<const double> features, std::span<const double> weights);

/* {
  "責務": "[alcohol_state_name: 急襲の段階の表示名（大文字の識別子）を返す]",
  "処理": "[1: 状態の添字で名前の表から引く] [2: 表に無ければ例外]",
  "引数": "[state: 急襲の段階]",
  "戻り値": "[name: 表示名]",
  "副作用": "[なし]",
  "エラー": "[表に無い値は invalid_argument]"
} */
[[nodiscard]] std::string_view alcohol_state_name(AlcoholState state);

/* {
  "責務": "[alcohol_state_from_name: 表示名から急襲の段階を引く]",
  "処理": "[1: 名前を表と比較する] [2: 一致した段階を返し、無ければ nullopt]",
  "引数": "[name: 表示名]",
  "戻り値": "[state: 一致した段階。無ければ nullopt]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::optional<AlcoholState> alcohol_state_from_name(std::string_view name);

/* {
  "責務": "[identity_mode_name: identity の表示名を返す]",
  "処理": "[1: 値の添字で名前の表から引く] [2: 表に無ければ例外]",
  "引数": "[mode: identity]",
  "戻り値": "[name: 表示名]",
  "副作用": "[なし]",
  "エラー": "[表に無い値は invalid_argument]"
} */
[[nodiscard]] std::string_view identity_mode_name(IdentityMode mode);

/* {
  "責務": "[provenance_name: 枝の由来の表示名を返す]",
  "処理": "[1: 値の添字で名前の表から引く] [2: 表に無ければ例外]",
  "引数": "[provenance: 由来]",
  "戻り値": "[name: 表示名]",
  "副作用": "[なし]",
  "エラー": "[表に無い値は invalid_argument]"
} */
[[nodiscard]] std::string_view provenance_name(Provenance provenance);

/* {
  "責務": "[pure_technique_name: 参照実装の機械名（pure_*_v1）を返す]",
  "処理": "[1: 値の添字で機械名の表から引く] [2: 表に無ければ例外]",
  "引数": "[technique: 参照実装の技法]",
  "戻り値": "[name: 機械名]",
  "副作用": "[なし]",
  "エラー": "[表に無い値は invalid_argument]"
} */
[[nodiscard]] std::string_view pure_technique_name(PureTechnique technique);

} /* namespace kadoka::hyper_alcohol */
