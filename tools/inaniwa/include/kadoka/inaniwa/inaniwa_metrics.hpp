#pragma once

/* {
  "責務": "稲庭戦法（今年は不作だなあ, Issue #347）の盤外指標を純粋関数で計算する。待機資源・打開責任・強制的な手・反撃・離脱・引き分け化を扱う",
  "依存": "標準ライブラリのみ。盤面は扱わず、呼び出し側が数えた特徴量を受け取る"
} */

#include <optional>
#include <string_view>

namespace kadoka::inaniwa {

/* {
  "責務": "歴史資料の由来区分。出典で確認した情報と、再構成した情報と、AIが生成した情報を分けて記録する",
  "処理": ["1: 3区分を値として保持し、互いに混ぜない", "2: 由来は後続の集計で区別できるように残す"],
  "値": {"SourceConfirmed": "出典で確認済み", "Reconstructed": "資料から再構成", "AiGenerated": "AIが生成"}
} */
enum class Provenance { SourceConfirmed, Reconstructed, AiGenerated };

/* {
  "責務": "時間制御の区分。Rating を区分ごとに分けて記録するための識別子",
  "処理": ["1: 時計の種類ごとに別の値とする", "2: 時計だけで勝つことと盤上で耐えることを区別するために使う"],
  "値": {
    "NoIncrement": "秒読みや加算のない持ち時間",
    "Increment": "加算あり",
    "Byoyomi": "秒読み",
    "FixedPerMove": "1手ごとの固定時間",
    "LongTime": "長時間の持ち時間",
    "Consultation": "Issue #347 の表記 con。意味は未確定のため仮の区分（#347）",
    "Analysis": "時間制限なしの解析ベンチマーク（inf）"
  }
} */
enum class TimeControl { NoIncrement, Increment, Byoyomi, FixedPerMove, LongTime, Consultation, Analysis };

/* {
  "責務": "由来区分の識別名（英字）を返す",
  "処理": ["1: 区分ごとに固定の文字列を返す"],
  "引数": {"provenance": "由来区分"},
  "戻り値": {"name": "区分の識別名。空文字ではない"},
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string_view to_string(Provenance provenance) noexcept;

/* {
  "責務": "時間制御の区分の識別名（英字）を返す。Rating の記録キーに使う",
  "処理": ["1: 区分ごとに固定の文字列を返す"],
  "引数": {"control": "時間制御の区分"},
  "戻り値": {"name": "区分の識別名。空文字ではない"},
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::string_view to_string(TimeControl control) noexcept;

/* {
  "責務": "局面で数えた待機資源の内訳。WaitingReserve の入力",
  "フィールド": {
    "safe_reversible_moves": "安全に戻せる手の数",
    "safe_piece_shuffles": "玉・飛・金の安全な往復の数",
    "tempo_neutral_rearrangements": "手数を変えない組み替えの数"
  },
  "副作用": "なし",
  "エラー": "負の値は waiting_reserve で拒否する"
} */
struct WaitingCounts {
    int safe_reversible_moves = 0;
    int safe_piece_shuffles = 0;
    int tempo_neutral_rearrangements = 0;
};

/* {
  "責務": "繰り返しの待機を禁止する方針。単純な無限往復（repetition farming）を検出する",
  "フィールド": {
    "max_waiting_cycles": "許す待機の往復回数の上限。既定値は仮（#347 で実測後に定める）"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct RepetitionPolicy {
    int max_waiting_cycles = 4; // 仮の値（#347）。実測後に定める
};

/* {
  "責務": "待機資源（WaitingReserve）を求める。安全な戻せる手・往復・組み替えの合計で、単純な往復は含めない",
  "処理": ["1: 3区分の負でない合計を返す", "2: 往復による無限の資源は数えない（往復は is_repetition_farming で別に判定する）"],
  "引数": {"counts": "待機資源の内訳"},
  "戻り値": {"reserve": "待機資源の数。0以上"},
  "副作用": "なし",
  "エラー": "いずれかの値が負なら std::invalid_argument を送出する"
} */
[[nodiscard]] int waiting_reserve(const WaitingCounts& counts);

/* {
  "責務": "待機の往復回数が方針の上限を超えたかを判定する（repetition farming の禁止）",
  "処理": ["1: 往復回数が上限を超えたら禁止とみなす", "2: 上限ちょうどは許す"],
  "引数": {"waiting_cycles": "待機の往復回数", "policy": "繰り返しの方針"},
  "戻り値": {"farming": "禁止対象ならtrue"},
  "副作用": "なし",
  "エラー": "往復回数が負なら std::invalid_argument を送出する"
} */
[[nodiscard]] bool is_repetition_farming(int waiting_cycles, const RepetitionPolicy& policy);

/* {
  "責務": "打開責任の推定に使う、双方の資源の入力。すべて 0 以上の有限値",
  "フィールド": {
    "self_useful_waiting": "自分の有効な待機手の量",
    "opponent_useful_waiting": "相手の有効な待機手の量",
    "opponent_safe_improvement": "相手の安全な改善手の量",
    "opponent_attack_preparation": "相手の攻めの準備の量",
    "opponent_irreversible_commitment": "相手の不可逆な踏み込みの量",
    "self_structure_decay": "自分の陣形が崩れていく量"
  },
  "副作用": "なし",
  "エラー": "負または非有限の値は break_responsibility で拒否する"
} */
struct BreakResponsibilityInput {
    double self_useful_waiting = 0.0;
    double opponent_useful_waiting = 0.0;
    double opponent_safe_improvement = 0.0;
    double opponent_attack_preparation = 0.0;
    double opponent_irreversible_commitment = 0.0;
    double self_structure_decay = 0.0;
};

/* {
  "責務": "どちらが局面を動かさなければならないかを [0, 1] で推定する。高いほど相手に打開責任が寄る",
  "処理": [
    "1: 分子は自分の待機資源と相手の打開圧（相手の準備と不可逆な踏み込み）の和とする",
    "2: 分母は分子に加えて相手の待機・安全な改善と自分の陣形の崩れを足した和とする",
    "3: 分母が 0 なら中立の 0.5 を返す（既定値は仮。#347 で実測後に定める）"
  ],
  "引数": {"input": "双方の資源の入力"},
  "戻り値": {"responsibility": "相手側に寄る打開責任。0 以上 1 以下"},
  "副作用": "なし",
  "エラー": "負または非有限の入力は std::invalid_argument を送出する"
} */
[[nodiscard]] double break_responsibility(const BreakResponsibilityInput& input);

/* {
  "責務": "相手が不可逆な手を強いられた量の入力。すべて 0 以上の個数",
  "フィールド": {
    "irreversible_pawn_pushes": "不可逆な歩の突き出しの数",
    "sacrifices": "駒の犠牲の数",
    "structure_weakening": "陣形の弱体化の数",
    "king_exposure": "玉の露出の数",
    "overextension": "伸びすぎの数"
  },
  "副作用": "なし",
  "エラー": "負の値は forced_commitment で拒否する"
} */
struct ForcedCommitmentInput {
    int irreversible_pawn_pushes = 0;
    int sacrifices = 0;
    int structure_weakening = 0;
    int king_exposure = 0;
    int overextension = 0;
};

/* {
  "責務": "強制的な手（ForcedCommitment）の正規化の設定",
  "フィールド": {
    "full_value": "この合計で指標が 1 に達する値。既定値は仮（#347 で実測後に定める）"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct ForcedCommitmentConfig {
    double full_value = 8.0; // 仮の値（#347）。実測後に定める
};

/* {
  "責務": "相手が悪化して不可逆な手を強いられた量を [0, 1] で返す",
  "処理": ["1: 5項目の合計を full_value で割る", "2: 1 で頭打ちにする"],
  "引数": {"input": "相手の不可逆な手の内訳", "config": "正規化の設定"},
  "戻り値": {"forced": "強制的な手の指標。0 以上 1 以下"},
  "副作用": "なし",
  "エラー": "負の値、または full_value が正でない場合は std::invalid_argument を送出する"
} */
[[nodiscard]] double forced_commitment(const ForcedCommitmentInput& input, const ForcedCommitmentConfig& config = {});

/* {
  "責務": "反撃の入力。すべて [0, 1] の値",
  "フィールド": {
    "opponent_overextension": "相手の伸びすぎの度合い",
    "exposed_king": "相手玉の露出の度合い",
    "exhausted_attackers": "相手の攻め駒の消耗の度合い",
    "tactical_gain": "戦術的な利得",
    "identity_exit_cost": "稲庭形から離れる代償"
  },
  "副作用": "なし",
  "エラー": "範囲外または非有限の値は counterattack_trigger で拒否する"
} */
struct CounterattackInput {
    double opponent_overextension = 0.0;
    double exposed_king = 0.0;
    double exhausted_attackers = 0.0;
    double tactical_gain = 0.0;
    double identity_exit_cost = 0.0;
};

/* {
  "責務": "反撃の発動条件の設定",
  "フィールド": {
    "threshold": "反撃を発動する値。既定値は仮（#347 で実測後に定める）"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct CounterattackConfig {
    double threshold = 1.0; // 仮の値（#347）。実測後に定める
};

/* {
  "責務": "反撃の判定結果",
  "フィールド": {
    "value": "CounterattackTrigger の値（4項目の和から代償を引いた値）",
    "triggered": "閾値以上なら true"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct CounterattackDecision {
    double value = 0.0;
    bool triggered = false;
};

/* {
  "責務": "反撃の発動を判定する。CounterattackTrigger = 相手の伸びすぎ + 玉の露出 + 攻め駒の消耗 + 戦術的利得 - 離脱の代償",
  "処理": ["1: 式で値を求める", "2: 値が閾値以上なら発動とする"],
  "引数": {"input": "反撃の入力", "config": "発動の設定"},
  "戻り値": {"decision": "値と発動の有無"},
  "副作用": "なし",
  "エラー": "範囲外または非有限の入力は std::invalid_argument を送出する"
} */
[[nodiscard]] CounterattackDecision counterattack_trigger(const CounterattackInput& input,
                                                          const CounterattackConfig& config = {});

/* {
  "責務": "稲庭形の維持か離脱かの結果",
  "値": {"Stay": "稲庭形を維持する", "Exit": "稲庭形から離脱する"},
  "副作用": "なし",
  "エラー": "なし"
} */
enum class ExitDecision { Stay, Exit };

/* {
  "責務": "離脱の判定理由。ハードな下限による離脱を、価値の比較による離脱と区別して記録する",
  "値": {
    "HardFloor": "Pwin または戦術的安全度が下限を下回った",
    "ValueComparison": "離脱の価値が維持の価値を上回った",
    "StayKept": "維持の価値が同等以上で、稲庭形を維持した"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
enum class ExitReason { HardFloor, ValueComparison, StayKept };

/* {
  "責務": "離脱判定の入力。価値はすべて [0, 1]",
  "フィールド": {
    "stay_value": "稲庭形を維持する価値（StayValue）",
    "exit_value": "離脱する価値（ExitValue）",
    "pwin": "現在の勝率の推定（Pwin）",
    "tactical_safety": "戦術的安全度（TacticalSafety）"
  },
  "副作用": "なし",
  "エラー": "範囲外または非有限の値は decide_exit で拒否する"
} */
struct ExitInput {
    double stay_value = 0.0;
    double exit_value = 0.0;
    double pwin = 0.0;
    double tactical_safety = 0.0;
};

/* {
  "責務": "離脱判定の下限の設定。Pwin と戦術的安全度は下限を優先する",
  "フィールド": {
    "pwin_floor": "Pwin の下限。既定値は仮（#347 で実測後に定める）",
    "safety_floor": "戦術的安全度の下限。既定値は仮（#347 で実測後に定める）"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct ExitConfig {
    double pwin_floor = 0.3;   // 仮の値（#347）。実測後に定める
    double safety_floor = 0.5; // 仮の値（#347）。実測後に定める
};

/* {
  "責務": "離脱判定の結果",
  "フィールド": {"decision": "維持か離脱か", "reason": "判定理由"},
  "副作用": "なし",
  "エラー": "なし"
} */
struct ExitResult {
    ExitDecision decision = ExitDecision::Stay;
    ExitReason reason = ExitReason::StayKept;
};

/* {
  "責務": "稲庭形の維持か離脱かを判定する。Pwin と戦術的安全度の下限を、価値の比較より先に適用する",
  "処理": [
    "1: Pwin が下限未満、または戦術的安全度が下限未満なら離脱する（HardFloor）",
    "2: 離脱の価値が維持の価値を上回るなら離脱する（ValueComparison）",
    "3: それ以外は維持する。同点も維持する（StayKept）"
  ],
  "引数": {"input": "判定の入力", "config": "下限の設定"},
  "戻り値": {"result": "維持か離脱か、その理由"},
  "副作用": "なし",
  "エラー": "範囲外または非有限の入力は std::invalid_argument を送出する"
} */
[[nodiscard]] ExitResult decide_exit(const ExitInput& input, const ExitConfig& config = {});

/* {
  "責務": "負けを引き分けに変えた割合（LossToDrawConversion）を求める。引き分けは勝ちとして数えない",
  "処理": ["1: converted_to_draw を losses で割る", "2: 負けが無ければ値を返さない"],
  "引数": {"losses": "負けの数", "converted_to_draw": "負けから引き分けに変えた数"},
  "戻り値": {"rate": "変換率。負けが 0 なら nullopt"},
  "副作用": "なし",
  "エラー": "負の値、または converted_to_draw が losses を超える場合は std::invalid_argument を送出する"
} */
[[nodiscard]] std::optional<double> loss_to_draw_conversion(int losses, int converted_to_draw);

/* {
  "責務": "稲庭形の領域（Inaniwa Territory）の特徴量。すべて [0, 1]",
  "フィールド": {
    "pawn_line_preservation": "歩の線の保持の度合い（高いほど稲庭寄り）",
    "low_rank_compactness": "低く平らな陣形の度合い（高いほど稲庭寄り）",
    "waiting_move_availability": "待機手の余裕（高いほど稲庭寄り）",
    "opponent_break_availability": "相手の打開手段の多さ（高いほど稲庭から遠い）",
    "king_exposure": "玉の露出（高いほど稲庭から遠い）",
    "long_range_penetration_risk": "遠隔からの侵入の危険（高いほど稲庭から遠い）"
  },
  "副作用": "なし",
  "エラー": "範囲外または非有限の値は inaniwa_affinity で拒否する"
} */
struct TerritoryFeatures {
    double pawn_line_preservation = 0.0;
    double low_rank_compactness = 0.0;
    double waiting_move_availability = 0.0;
    double opponent_break_availability = 0.0;
    double king_exposure = 0.0;
    double long_range_penetration_risk = 0.0;
};

/* {
  "責務": "局面が稲庭形の領域にどれだけ属するか（InaniwaAffinity）を [0, 1] で求める",
  "処理": [
    "1: 相手側の項目は 1 から引き、どの項目も高いほど稲庭寄りになるようにそろえる",
    "2: 6項目の等しい重みの平均を返す（重みは仮で、設定化は後続。#347）"
  ],
  "引数": {"features": "領域の特徴量"},
  "戻り値": {"affinity": "稲庭形への近さ。0 以上 1 以下"},
  "副作用": "なし",
  "エラー": "範囲外または非有限の値は std::invalid_argument を送出する"
} */
[[nodiscard]] double inaniwa_affinity(const TerritoryFeatures& features);

} // namespace kadoka::inaniwa
