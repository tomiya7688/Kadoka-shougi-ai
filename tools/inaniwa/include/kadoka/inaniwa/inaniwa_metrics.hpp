#pragma once

/*
{
  "責務": {"inaniwa_metrics": "稲庭戦法（今年は不作だなあ）の純粋な数値指標・状態名・検査を提供する。盤面やCoreに依存しない"},
  "依存": ["標準ライブラリのみ"],
  "補足": ["盤面からの特徴抽出（Core接続）、NN、対局による Rating は含めない（Issue #347 の依存部分）", "重みと閾値の既定値は #347 で実測後に定める"]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace kadoka::inaniwa {

/*
{
  "責務": {"AffinityWeights": "稲庭らしさ（Inaniwa Territory）の各特徴の重みを保持する"},
  "フィールド": {
    "pawn_line": "歩の線を保つ特徴の重み（0以上の有限値）",
    "low_rank": "低い陣形の特徴の重み（0以上の有限値）",
    "waiting": "待機手の余裕の重み（0以上の有限値）",
    "opponent_break": "相手の打開余地が少ない特徴の重み（0以上の有限値）",
    "king_exposure": "玉の露出が少ない特徴の重み（0以上の有限値）",
    "long_range_risk": "遠隔からの侵入危険が少ない特徴の重み（0以上の有限値）"
  },
  "補足": ["既定値はすべて1.0。実測後の値は #347 で定める"]
}
*/
struct AffinityWeights {
    double pawn_line = 1.0;       /* #347 既定値（実測前） */
    double low_rank = 1.0;        /* #347 既定値（実測前） */
    double waiting = 1.0;         /* #347 既定値（実測前） */
    double opponent_break = 1.0;  /* #347 既定値（実測前） */
    double king_exposure = 1.0;   /* #347 既定値（実測前） */
    double long_range_risk = 1.0; /* #347 既定値（実測前） */
};

/*
{
  "責務": {"InaniwaFeatures": "局面から外部で求めた稲庭らしさの特徴量を、0以上1以下の値で保持する"},
  "フィールド": {
    "pawn_line_preservation": "歩の線を保っている度合い。大きいほど稲庭らしい",
    "low_rank_compactness": "低い段に密集している度合い。大きいほど稲庭らしい",
    "waiting_availability": "安全な待機手の余裕。大きいほど稲庭らしい",
    "opponent_break_availability": "相手が有効に打開できる余地。小さいほど稲庭らしい",
    "king_exposure": "玉の露出。小さいほど稲庭らしい",
    "long_range_penetration_risk": "遠隔からの侵入危険。小さいほど稲庭らしい"
  }
}
*/
struct InaniwaFeatures {
    double pawn_line_preservation = 0.0;
    double low_rank_compactness = 0.0;
    double waiting_availability = 0.0;
    double opponent_break_availability = 0.0;
    double king_exposure = 0.0;
    double long_range_penetration_risk = 0.0;
};

/*
{
  "責務": {"inaniwa_affinity": "特徴量と重みから稲庭らしさ（Inaniwa Territory）を0以上1以下で求める"},
  "処理": [
    "各特徴量と重みを検証する",
    "大きいほど良い特徴はそのまま、小さいほど良い特徴は1から引いた値を使う",
    "重み付き平均を求める"
  ],
  "引数": {"features": "局面の特徴量（各値は0以上1以下）", "weights": "各特徴の重み（0以上の有限値、合計は正）"},
  "戻り値": {"affinity": "稲庭らしさ（0以上1以下）。高いほど稲庭らしい"},
  "エラー": {"invalid_argument": "特徴量が範囲外または非有限、重みが負・非有限・合計0"}
}
*/
[[nodiscard]] double inaniwa_affinity(const InaniwaFeatures& features, const AffinityWeights& weights = {});

/*
{
  "責務": {"waiting_reserve": "安全な待機手の数を合計し、待機手の余力（WaitingReserve）を求める"},
  "処理": ["3種類の数を合計する", "合計が64ビットを超えないことを確認する"],
  "引数": {
    "safe_reversible_moves": "安全に元へ戻せる手の数",
    "safe_shuffles": "玉・飛・金の安全な往復の数",
    "tempo_neutral_rearrangements": "手番を損なわない組み替えの数"
  },
  "戻り値": {"reserve": "待機手の余力"},
  "エラー": {"invalid_argument": "合計が64ビットを超える"}
}
*/
[[nodiscard]] std::uint64_t waiting_reserve(std::uint64_t safe_reversible_moves, std::uint64_t safe_shuffles,
                                            std::uint64_t tempo_neutral_rearrangements);

/*
{
  "責務": {"is_repetition_farming": "同じ局面が繰り返し現れたかを調べ、単純な無限往復（repetition farming）と判定できるか返す"},
  "処理": ["repeat_limitが2以上か検証する", "各局面キーの出現回数を数える", "出現回数がrepeat_limit以上の局面が1つでもあればtrueを返す"],
  "引数": {
    "position_keys": "着手ごとの局面キーの列（時系列順。Core側で作った値）",
    "repeat_limit": "往復とみなす出現回数の下限（2以上。既定値は #347 で定める）"
  },
  "戻り値": {"farming": "往復とみなせるならtrue"},
  "副作用": [],
  "エラー": {"invalid_argument": "repeat_limitが2未満"},
  "補足": ["既定の repeat_limit は3（#347 実測前）"]
}
*/
[[nodiscard]] bool is_repetition_farming(std::span<const std::uint64_t> position_keys,
                                         std::size_t repeat_limit = 3); /* #347 既定値（実測前） */

/*
{
  "責務": {"BreakInputs": "どちらが局面を動かさなければならないかを推定する材料となる、両者の手の数を保持する"},
  "フィールド": {
    "opponent_waiting_moves": "相手の有用な待機手の数",
    "opponent_safe_improvements": "相手の安全な改善手の数",
    "opponent_irreversible_commitments": "相手の不可逆な突き・犠牲・構造悪化の数",
    "opponent_attack_preparations": "相手の攻撃準備手の数",
    "self_waiting_moves": "自分の有用な待機手の数",
    "self_structure_decay": "自分の構造の劣化量"
  }
}
*/
struct BreakInputs {
    std::uint32_t opponent_waiting_moves = 0;
    std::uint32_t opponent_safe_improvements = 0;
    std::uint32_t opponent_irreversible_commitments = 0;
    std::uint32_t opponent_attack_preparations = 0;
    std::uint32_t self_waiting_moves = 0;
    std::uint32_t self_structure_decay = 0;
};

/*
{
  "責務": {"BreakResponsibilityResult": "打開責任の推定結果（両者の負担と、相手へ押し付けられた度合い）を保持する"},
  "フィールド": {
    "opponent_burden": "相手が局面を動かす負担（0より大きく1以下）",
    "self_burden": "自分が局面を動かす負担（0より大きく1以下）",
    "score": "相手へ押し付けられた度合い（opponent_burden - self_burden、-1から1）"
  }
}
*/
struct BreakResponsibilityResult {
    double opponent_burden = 0.0;
    double self_burden = 0.0;
    double score = 0.0;
};

/*
{
  "責務": {"estimate_break_responsibility": "手の数から、どちらが局面を動かさなければならないかを推定する（BreakResponsibility）"},
  "処理": [
    "相手の負担を (1 + 不可逆) / (1 + 不可逆 + 相手の待機と改善) で求める",
    "自分の負担を (1 + 構造劣化 + 相手の攻撃準備) / (1 + 構造劣化 + 相手の攻撃準備 + 自分の待機) で求める",
    "負担の差を score として返す"
  ],
  "引数": {"inputs": "両者の手の数"},
  "戻り値": {"result": "負担と打開責任の推定結果。scoreが正なら相手へ押し付けられている"},
  "副作用": [],
  "エラー": {"なし": "入力は非負整数のみのため失敗しない"},
  "補足": ["式の形は Issue #347 の文言からの推定であり、実測後に見直す"]
}
*/
[[nodiscard]] BreakResponsibilityResult estimate_break_responsibility(const BreakInputs& inputs);

/*
{
  "責務": {"ForcedCommitmentCounts": "相手が何かをせざるを得ず悪化した量の内訳（不可逆な突き・犠牲など）を保持する"},
  "フィールド": {
    "irreversible_pawn_pushes": "不可逆な歩の突き",
    "sacrifices": "駒の犠牲",
    "structure_weakenings": "構造の弱体化",
    "king_exposures": "玉の露出",
    "overextensions": "戦力の伸び過ぎ"
  }
}
*/
struct ForcedCommitmentCounts {
    std::uint32_t irreversible_pawn_pushes = 0;
    std::uint32_t sacrifices = 0;
    std::uint32_t structure_weakenings = 0;
    std::uint32_t king_exposures = 0;
    std::uint32_t overextensions = 0;
};

/*
{
  "責務": {"ForcedCommitmentWeights": "強制された着手の各内訳の重みを保持する"},
  "フィールド": {
    "irreversible_pawn_pushes": "不可逆な歩の突きの重み（0以上の有限値）",
    "sacrifices": "駒の犠牲の重み（0以上の有限値）",
    "structure_weakenings": "構造弱体化の重み（0以上の有限値）",
    "king_exposures": "玉の露出の重み（0以上の有限値）",
    "overextensions": "伸び過ぎの重み（0以上の有限値）"
  },
  "補足": ["既定値はすべて1.0（#347 実測前）"]
}
*/
struct ForcedCommitmentWeights {
    double irreversible_pawn_pushes = 1.0; /* #347 既定値（実測前） */
    double sacrifices = 1.0;               /* #347 既定値（実測前） */
    double structure_weakenings = 1.0;     /* #347 既定値（実測前） */
    double king_exposures = 1.0;           /* #347 既定値（実測前） */
    double overextensions = 1.0;           /* #347 既定値（実測前） */
};

/*
{
  "責務": {"forced_commitment": "相手が強制されて悪化した量（ForcedCommitment）を、重み付き和で求める"},
  "処理": ["各重みを検証する", "内訳に重みを掛けて合計する"],
  "引数": {"counts": "相手の内訳", "weights": "各内訳の重み（0以上の有限値）"},
  "戻り値": {"amount": "強制された悪化量（0以上）"},
  "エラー": {"invalid_argument": "重みが負または非有限"}
}
*/
[[nodiscard]] double forced_commitment(const ForcedCommitmentCounts& counts,
                                       const ForcedCommitmentWeights& weights = {});

/*
{
  "責務": {"CounterattackInputs": "反撃の起動条件（CounterattackTrigger）の材料を保持する"},
  "フィールド": {
    "opponent_overextension": "相手の伸び過ぎ（0以上の有限値）",
    "exposed_king": "相手玉の露出（0以上の有限値）",
    "exhausted_attackers": "相手の攻め駒の疲弊（0以上の有限値）",
    "tactical_gain": "戦術的な利得（0以上の有限値）",
    "identity_exit_cost": "稲庭形から離れる代償（0以上の有限値）"
  }
}
*/
struct CounterattackInputs {
    double opponent_overextension = 0.0;
    double exposed_king = 0.0;
    double exhausted_attackers = 0.0;
    double tactical_gain = 0.0;
    double identity_exit_cost = 0.0;
};

/*
{
  "責務": {"CounterattackResult": "反撃の起動判定の結果（起動値と起動したかどうか）を保持する"},
  "フィールド": {
    "score": "起動値（伸び過ぎ + 露出 + 疲弊 + 利得 - 代償）",
    "triggered": "起動値が閾値以上ならtrue"
  }
}
*/
struct CounterattackResult {
    double score = 0.0;
    bool triggered = false;
};

/*
{
  "責務": {"evaluate_counterattack": "CounterattackTrigger の式で反撃を起動するかを判定する"},
  "処理": [
    "入力値が非負の有限値か検証する",
    "伸び過ぎ・露出・疲弊・利得の和から代償を引いて起動値を求める",
    "閾値以上なら起動する"
  ],
  "引数": {"inputs": "反撃の材料", "threshold": "起動する起動値の閾値（既定値は #347 で定める）"},
  "戻り値": {"result": "起動値と起動の有無"},
  "エラー": {"invalid_argument": "入力が負または非有限、閾値が非有限"},
  "補足": ["既定の threshold は 1.0（#347 実測前）"]
}
*/
[[nodiscard]] CounterattackResult evaluate_counterattack(const CounterattackInputs& inputs,
                                                         double threshold = 1.0); /* #347 既定値（実測前） */

/*
{
  "責務": {"ExitDecision": "稲庭形を維持するか解除するかの決定を表す"},
  "補足": ["STAY は稲庭形を維持、EXIT は稲庭形から離れる"]
}
*/
enum class ExitDecision { STAY, EXIT };

/*
{
  "責務": {"ExitReason": "決定の理由を表す。ハードな下限が優先される"},
  "補足": ["PWIN_FLOOR と SAFETY_FLOOR はハードな下限で、値の比較より先に適用される"]
}
*/
enum class ExitReason { PWIN_FLOOR, SAFETY_FLOOR, STAY_VALUE_HIGHER, EXIT_VALUE_HIGHER };

/*
{
  "責務": {"ExitInputs": "稲庭形の維持と解除の判定に使う値を保持する"},
  "フィールド": {
    "stay_value": "維持した場合の価値（有限値）",
    "exit_value": "解除した場合の価値（有限値）",
    "pwin": "勝率の推定（0以上1以下）",
    "tactical_safety": "戦術的な安全度（0以上1以下）",
    "pwin_floor": "Pwin のハードな下限（0以上1以下）",
    "safety_floor": "TacticalSafety のハードな下限（0以上1以下）"
  }
}
*/
struct ExitInputs {
    double stay_value = 0.0;
    double exit_value = 0.0;
    double pwin = 0.0;
    double tactical_safety = 0.0;
    double pwin_floor = 0.0;
    double safety_floor = 0.0;
};

/*
{
  "責務": {"ExitResult": "解除の判定結果（決定と理由）を保持する"},
  "フィールド": {
    "decision": "維持（STAY）か解除（EXIT）",
    "reason": "その決定の理由"
  }
}
*/
struct ExitResult {
    ExitDecision decision = ExitDecision::STAY;
    ExitReason reason = ExitReason::STAY_VALUE_HIGHER;
};

/*
{
  "責務": {"decide_exit": "StayValue と ExitValue を比べ、Pwin と TacticalSafety のハードな下限を優先して、稲庭形を維持するか解除するかを決める"},
  "処理": [
    "入力値の範囲と有限性を検証する",
    "Pwin が下限未満なら解除する",
    "TacticalSafety が下限未満なら解除する",
    "維持の価値が解除の価値以上なら維持し、そうでなければ解除する"
  ],
  "引数": {"inputs": "判定に使う値"},
  "戻り値": {"result": "決定と理由"},
  "エラー": {"invalid_argument": "価値が非有限、確率と下限が0以上1以下の範囲外"}
}
*/
[[nodiscard]] ExitResult decide_exit(const ExitInputs& inputs);

/*
{
  "責務": {"loss_to_draw_conversion_rate": "負けの局面を引き分けへ変えられた割合（LossToDrawConversion）を求める"},
  "処理": ["converted が losses 以下か検証する", "losses が0なら値を返さない", "converted / losses を返す"],
  "引数": {"losses": "負けの局面の数", "converted": "引き分けへ変えられた数"},
  "戻り値": {"rate": "0以上1以下の割合。負けが無ければ nullopt"},
  "エラー": {"invalid_argument": "converted が losses を超える"}
}
*/
[[nodiscard]] std::optional<double> loss_to_draw_conversion_rate(std::uint32_t losses, std::uint32_t converted);

/*
{
  "責務": {"TimeControl": "Time-Control Matrix の持ち時間の種類を表す。Rating は種類ごとに分ける"},
  "補足": ["時計の要素は一要素であり、主目的はPwinとする"]
}
*/
enum class TimeControl { NO_INCREMENT, INCREMENT, BYOYOMI, FIXED_PER_MOVE, LONG_TIME, CON, INFINITE };

/*
{
  "責務": {"time_control_key": "持ち時間の種類を Rating の分類に使う安定した英字の名前にする"},
  "処理": ["種類ごとの名前を返す", "未知の値は拒否する"],
  "引数": {"control": "持ち時間の種類"},
  "戻り値": {"key": "分類名（英小文字と下線）"},
  "エラー": {"invalid_argument": "定義されていない値"}
}
*/
[[nodiscard]] std::string_view time_control_key(TimeControl control);

/*
{
  "責務": {"Provenance": "歴史的な由来の確からしさの区分を表す。混ぜて扱わないために分ける"},
  "補足": ["SOURCE_CONFIRMED は一次・公開資料で確認できたもの", "RECONSTRUCTED は資料から再構成したもの", "AI_GENERATED は AI が生成したもの"]
}
*/
enum class Provenance { SOURCE_CONFIRMED, RECONSTRUCTED, AI_GENERATED };

/*
{
  "責務": {"provenance_key": "由来の区分を分類名にする"},
  "処理": ["区分ごとの名前を返す", "未知の値は拒否する"],
  "引数": {"provenance": "由来の区分"},
  "戻り値": {"key": "分類名（英小文字と下線）"},
  "エラー": {"invalid_argument": "定義されていない値"}
}
*/
[[nodiscard]] std::string_view provenance_key(Provenance provenance);

/*
{
  "責務": {"CropState": "稲庭の状態名（Crop State）を表す。遷移規則は Issue に無いため含めない"},
  "補足": ["遷移の規則（どの条件でどの状態へ動くか）は #347 で定める。本列挙は名前のみ"]
}
*/
enum class CropState {
    FALLOW_FIELD,
    FLAT_FIELD,
    WAITING,
    DRY_SEASON,
    CRACK_APPEARS,
    BAD_HARVEST,
    STORM,
    COUNTERHARVEST,
    ESCAPE_FIELD,
    DESCENDANT,
    OUTSIDE
};

/*
{
  "責務": {"crop_state_key": "稲庭の状態を内部の英字の名前にする"},
  "処理": ["状態ごとの名前を返す", "未知の値は拒否する"],
  "引数": {"state": "稲庭の状態"},
  "戻り値": {"key": "状態名（大文字と下線）"},
  "エラー": {"invalid_argument": "定義されていない値"}
}
*/
[[nodiscard]] std::string_view crop_state_key(CropState state);

} /* namespace kadoka::inaniwa */
