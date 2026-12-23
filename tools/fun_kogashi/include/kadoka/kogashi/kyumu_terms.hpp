#pragma once

// {
//   責務: [フンコロガシ（間宮久夢流・入玉志向）の評価項を純粋な数式として提供する。局面や合法手生成に依存せず、各項の値は呼び出し側が与える（Issue #342）],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <optional>

namespace kadoka::kogashi {

/*
{
  "責務": { "KyumuWeights": "正の項と負の項の重みを保持する（重みは調整の入口で、既定値は暫定。Issue #342）" },
  "フィールド": {
    "positive": "正の項（入玉・玉の能動性など）にかける重み。0以上の有限値",
    "negative": "負の項（危険・損失など）にかける重み。0以上の有限値"
  },
  "補足": ["既定値 1.0 は Issue #342 の確定値ではない暫定値。リーグで調整する"]
}
*/
struct KyumuWeights {
    double positive = 1.0; // #342 暫定: 正の項の重み。確定値は未定
    double negative = 1.0; // #342 暫定: 負の項の重み。確定値は未定
};

/*
{
  "責務": { "EnteringKingTerms": "入玉の価値の7つの正の項と3つの負の項を保持する" },
  "フィールド": {
    "entry_probability": "入玉に到達する確率（0〜1）",
    "survival_after_entry": "入玉後に生存できる度合い（0〜1）",
    "enemy_camp_mobility": "敵陣内での玉の可動性（0〜1）",
    "piece_point_retention": "入玉後に持点を保てる度合い（0〜1）",
    "supporting_piece_penetration": "支援駒が敵陣へ侵入できる度合い（0〜1）",
    "declaration_feasibility": "適用ruleset上で宣言条件を満たせる度合い（0〜1）",
    "opponent_mate_difficulty": "相手が詰ませにくい度合い（0〜1）",
    "entry_trap_risk": "入玉の途中で罠にかかる危険（0〜1）",
    "material_deficit": "入玉時の駒の不足（0〜1）",
    "counter_declaration_risk": "相手に宣言で逆転される危険（0〜1）"
  },
  "補足": ["全ての値は 0〜1 の有限値。範囲外は std::invalid_argument になる"]
}
*/
struct EnteringKingTerms {
    double entry_probability = 0.0;
    double survival_after_entry = 0.0;
    double enemy_camp_mobility = 0.0;
    double piece_point_retention = 0.0;
    double supporting_piece_penetration = 0.0;
    double declaration_feasibility = 0.0;
    double opponent_mate_difficulty = 0.0;
    double entry_trap_risk = 0.0;
    double material_deficit = 0.0;
    double counter_declaration_risk = 0.0;
};

/*
{
  "責務": { "ActiveKingTerms": "玉を能動的な駒として評価する6つの正の項と4つの負の項を保持する" },
  "フィールド": {
    "support_value": "玉が味方の駒を支援する度合い（0〜1）",
    "capture_value": "玉が隣接の駒を取れる度合い（0〜1）",
    "space_gain": "玉が前進して得た空間（0〜1）",
    "opponent_restriction": "玉が相手の駒の動きを制限する度合い（0〜1）",
    "escort_synergy": "護衛駒との連携の度合い（0〜1）",
    "endgame_activation": "終盤で玉が働く度合い（0〜1）",
    "check_exposure": "王手を受ける露出の度合い（0〜1）",
    "mate_risk": "詰みの危険（0〜1）",
    "escape_loss": "退路を失う度合い（0〜1）",
    "tactical_fragility": "戦術的に崩れやすい度合い（0〜1）"
  },
  "補足": ["全ての値は 0〜1 の有限値。範囲外は std::invalid_argument になる"]
}
*/
struct ActiveKingTerms {
    double support_value = 0.0;
    double capture_value = 0.0;
    double space_gain = 0.0;
    double opponent_restriction = 0.0;
    double escort_synergy = 0.0;
    double endgame_activation = 0.0;
    double check_exposure = 0.0;
    double mate_risk = 0.0;
    double escape_loss = 0.0;
    double tactical_fragility = 0.0;
};

/*
{
  "責務": { "CheckTaxTerms": "王手を受けた時の代償（CheckTax）の4要素を保持する" },
  "フィールド": {
    "expected_forced_king_moves": "王手で強制される玉の期待手数（0以上の有限値）",
    "initiative_loss": "主導権を失う度合い（0〜1）",
    "route_disruption": "前進経路が乱される度合い（0〜1）",
    "mate_escalation_risk": "詰みへ進む危険の増加（0〜1）"
  }
}
*/
struct CheckTaxTerms {
    double expected_forced_king_moves = 0.0;
    double initiative_loss = 0.0;
    double route_disruption = 0.0;
    double mate_escalation_risk = 0.0;
};

/*
{
  "責務": { "CorridorTerms": "玉の前進経路（Forward Corridor）のスコアの7つの項を保持する" },
  "フィールド": {
    "forward_progress": "前進の度合い（0〜1）",
    "escort_density": "護衛駒の密度（0〜1）",
    "local_control": "周辺の利きの支配（0〜1）",
    "retreat_options": "退路の選択肢の多さ（0〜1）",
    "check_probability": "王手を受ける確率（0〜1）",
    "mate_probability": "詰まされる確率（0〜1）",
    "tactical_cutoff": "戦術的に経路を遮断される度合い（0〜1）"
  },
  "補足": ["全ての値は 0〜1 の有限値。範囲外は std::invalid_argument になる"]
}
*/
struct CorridorTerms {
    double forward_progress = 0.0;
    double escort_density = 0.0;
    double local_control = 0.0;
    double retreat_options = 0.0;
    double check_probability = 0.0;
    double mate_probability = 0.0;
    double tactical_cutoff = 0.0;
};

/*
{
  "責務": { "IdentityTerms": "戦法の同一性（IdentityScore）の3つの項を保持する" },
  "フィールド": {
    "king_forward_progress": "玉の前進距離（0以上の有限値）",
    "front_king_duration": "玉が前線で働いた期間（0以上の有限値）",
    "active_king_contribution": "玉の能動的な寄与（0以上の有限値）"
  }
}
*/
struct IdentityTerms {
    double king_forward_progress = 0.0;
    double front_king_duration = 0.0;
    double active_king_contribution = 0.0;
};

/*
{
  "責務": { "ObjectiveConfig": "制約付き目的（WinValue + λ * IdentityScore、TacticalSafety >= floor）の設定を保持する" },
  "フィールド": {
    "lambda": "同一性の重み λ。λmin 以上 λmax 以下",
    "lambda_min": "λ の下限（#342 暫定）",
    "lambda_max": "λ の上限（#342 暫定）",
    "lambda_step": "リーグの1回の信号で λ を動かす幅（#342 暫定）",
    "safety_floor": "戦術的安全性の下限。これを下回る手は選ばない（#342 暫定）"
  },
  "補足": ["数値は Issue #342 の確定値ではない暫定値。リーグで調整する入口として使う"]
}
*/
struct ObjectiveConfig {
    double lambda = 0.1;       // #342 暫定: 同一性の重み。確定値は未定
    double lambda_min = 0.0;   // #342 暫定: λ の下限
    double lambda_max = 1.0;   // #342 暫定: λ の上限
    double lambda_step = 0.01; // #342 暫定: 1回の調整幅
    double safety_floor = 0.5; // #342 暫定: 戦術的安全性の下限
};

/*
{
  "責務": { "kKyumuStateCount": "Kyumu State の値の個数を表す" },
  "値": "DREAM_SEED から DESCENDANT まで13個（Issue #342 の Kyumu State の列挙に一致）"
}
*/
inline constexpr std::size_t kKyumuStateCount = 13;

/*
{
  "責務": { "KyumuState": "間宮久夢流の工程（Kyumu State）を表す" },
  "値": {
    "DreamSeed": "久夢流へ入る初期構想",
    "ThirdRankKing": "三段玉拠点",
    "FrontierClearing": "飛角金銀桂で上部開拓",
    "GoldRam": "棒金系前進",
    "BishopSilverDrill": "引角＋斜め棒銀系",
    "KingRoll": "棒玉開始",
    "EnemyBorder": "敵陣境界へ到達",
    "EnteringKing": "入玉実行",
    "EnemyCampFortress": "敵陣内で玉を安定化",
    "DeclarationBuild": "ruleset に応じ宣言条件を構築",
    "Retreat": "退却",
    "Retry": "再試行",
    "Descendant": "後継（系統の後続）"
  }
}
*/
enum class KyumuState : std::uint8_t {
    DreamSeed,
    ThirdRankKing,
    FrontierClearing,
    GoldRam,
    BishopSilverDrill,
    KingRoll,
    EnemyBorder,
    EnteringKing,
    EnemyCampFortress,
    DeclarationBuild,
    Retreat,
    Retry,
    Descendant,
};

/*
{
  "責務": { "kDungBeetleStateCount": "Dung Beetle State の値の個数を表す" },
  "値": "NEST から OUTSIDE まで11個（Issue #342 の Dung Beetle State の列挙に一致）"
}
*/
inline constexpr std::size_t kDungBeetleStateCount = 11;

/*
{
  "責務": { "DungBeetleState": "対局中の玉の状態（Dung Beetle State）を表す" },
  "値": {
    "Nest": "初期位置・通常玉",
    "Rolling": "玉を前進開始",
    "EscortedRoll": "駒に護衛されながら進軍",
    "FrontKing": "玉が前線戦力化",
    "Contact": "相手駒・玉との近接戦",
    "CheckStorm": "王手の連続を受ける",
    "Trapped": "退路不足",
    "Retreating": "戦略的撤退",
    "SecondAdvance": "再進軍",
    "Descendant": "後継",
    "Outside": "管理外"
  }
}
*/
enum class DungBeetleState : std::uint8_t {
    Nest,
    Rolling,
    EscortedRoll,
    FrontKing,
    Contact,
    CheckStorm,
    Trapped,
    Retreating,
    SecondAdvance,
    Descendant,
    Outside,
};

/*
{
  "責務": { "kDatasetBucketCount": "データの区分（DatasetBucket）の個数を表す" },
  "値": "ENTRY から OUTSIDE_CONTROL まで12個（Issue #342 の Dataset buckets の列挙に一致）"
}
*/
inline constexpr std::size_t kDatasetBucketCount = 12;

/*
{
  "責務": { "DatasetBucket": "学習・検証データの区分を表す" },
  "値": {
    "Entry": "入玉",
    "Rolling": "玉の前進",
    "Escorted": "護衛付きの前進",
    "FrontKing": "前線の玉",
    "Contact": "接触戦",
    "CheckStorm": "王手の連続",
    "Trapped": "玉の捕獲",
    "Retreat": "退却",
    "SecondAdvance": "再進軍",
    "MateEscape": "詰みからの脱出",
    "Descendant": "後継",
    "OutsideControl": "管理外の支配"
  }
}
*/
enum class DatasetBucket : std::uint8_t {
    Entry,
    Rolling,
    Escorted,
    FrontKing,
    Contact,
    CheckStorm,
    Trapped,
    Retreat,
    SecondAdvance,
    MateEscape,
    Descendant,
    OutsideControl,
};

/*
{
  "責務": { "kProvenanceLayerCount": "データの由来の層の個数を表す" },
  "値": "6個（Issue #342 の層分離の列挙に一致）"
}
*/
inline constexpr std::size_t kProvenanceLayerCount = 6;

/*
{
  "責務": { "ProvenanceLayer": "学習データの由来（層）を表す。原典由来と AI 生成派生を区別する" },
  "値": {
    "HistoricalSourceConfirmed": "原典で確認された局面",
    "ReconstructedCanonical": "再構成された標準の枝",
    "ModernReanalysis": "現代の強いエンジンによる再解析",
    "SelfPlay": "自己対局による拡張",
    "AntiBougyokuExploiter": "棒玉を崩す相手による局面",
    "WeirdDeviation": "稀な逸脱"
  }
}
*/
enum class ProvenanceLayer : std::uint8_t {
    HistoricalSourceConfirmed,
    ReconstructedCanonical,
    ModernReanalysis,
    SelfPlay,
    AntiBougyokuExploiter,
    WeirdDeviation,
};

/*
{
  "責務": { "entering_king_value": "入玉の価値 EnteringKingValue を計算する" },
  "処理": [
    "正の7項を合計し、positive 重みを掛ける",
    "負の3項を合計し、negative 重みを掛ける",
    "正の合計から負の合計を引く"
  ],
  "引数": { "terms": "入玉の項", "weights": "重み" },
  "戻り値": { "value": "入玉の価値（符号付き）" },
  "エラー": { "std::invalid_argument": "項が 0〜1 の有限値でない、または重みが負・非有限の時" }
}
*/
[[nodiscard]] double entering_king_value(const EnteringKingTerms& terms, const KyumuWeights& weights);

/*
{
  "責務": { "active_king_value": "玉の能動的価値 ActiveKingValue を計算する" },
  "処理": [
    "正の6項を合計し、positive 重みを掛ける",
    "負の4項を合計し、negative 重みを掛ける",
    "正の合計から負の合計を引く"
  ],
  "引数": { "terms": "玉の能動性の項", "weights": "重み" },
  "戻り値": { "value": "玉の能動的価値（符号付き）" },
  "エラー": { "std::invalid_argument": "項が 0〜1 の有限値でない、または重みが負・非有限の時" }
}
*/
[[nodiscard]] double active_king_value(const ActiveKingTerms& terms, const KyumuWeights& weights);

/*
{
  "責務": { "check_tax": "王手を受けた時の代償 CheckTax を計算する" },
  "処理": ["4項の和を返す（各項の重みは 1）"],
  "引数": { "terms": "CheckTax の項" },
  "戻り値": { "tax": "代償の値（0以上）" },
  "エラー": { "std::invalid_argument": "項が負・非有限、または 0〜1 の範囲外の時" }
}
*/
[[nodiscard]] double check_tax(const CheckTaxTerms& terms);

/*
{
  "責務": { "should_push_forward": "前進の価値が王手の代償を上回るかを判定する" },
  "処理": ["forward_value が tax を超える時だけ true を返す（同点は押さない）"],
  "引数": { "forward_value": "前進の価値", "tax": "check_tax の値" },
  "戻り値": { "push": "前進すべきならtrue" },
  "エラー": { "std::invalid_argument": "どちらかが非有限の時" }
}
*/
[[nodiscard]] bool should_push_forward(double forward_value, double tax);

/*
{
  "責務": { "corridor_score": "玉の前進経路のスコア CorridorScore を計算する" },
  "処理": [
    "前進・護衛・支配・退路の4項を合計する",
    "王手・詰み・遮断の3項を合計する",
    "前者から後者を引く"
  ],
  "引数": { "terms": "経路の項" },
  "戻り値": { "score": "経路のスコア（符号付き）" },
  "エラー": { "std::invalid_argument": "項が 0〜1 の有限値でない時" }
}
*/
[[nodiscard]] double corridor_score(const CorridorTerms& terms);

/*
{
  "責務": { "identity_score": "戦法の同一性 IdentityScore を計算する" },
  "処理": ["3項の和を返す"],
  "引数": { "terms": "同一性の項" },
  "戻り値": { "score": "同一性のスコア（0以上）" },
  "エラー": { "std::invalid_argument": "項が負・非有限の時" }
}
*/
[[nodiscard]] double identity_score(const IdentityTerms& terms);

/*
{
  "責務": { "constrained_objective": "制約付きの目的 WinValue + λ * IdentityScore を計算し、制約違反の手を除外する" },
  "処理": [
    "設定と入力を検証する",
    "戦法の同一性が保たれていなければ std::nullopt を返す（制約違反）",
    "戦術的安全性が safety_floor 未満なら std::nullopt を返す",
    "WinValue + λ * IdentityScore を返す"
  ],
  "引数": {
    "win_value": "勝利の価値（有限値）",
    "identity": "IdentityScore（0以上）",
    "tactical_safety": "戦術的安全性（0〜1）",
    "identity_kept": "戦法の同一性（棒玉制約）を保っているか",
    "config": "目的の設定"
  },
  "戻り値": { "objective": "目的値。制約違反なら空" },
  "エラー": { "std::invalid_argument": "設定や入力が不正な時（λ が範囲外、floor が 0〜1 外など）" },
  "補足": ["空は『選んではならない手』を表す。同点の扱いは呼び出し側が決める"]
}
*/
[[nodiscard]] std::optional<double> constrained_objective(double win_value, double identity, double tactical_safety,
                                                          bool identity_kept, const ObjectiveConfig& config);

/*
{
  "責務": { "adjust_lambda": "リーグの信号で λ を1step動かし、λmin〜λmax に収めた新しい λ を返す（自動調整の入口）" },
  "処理": [
    "signal が 0 なら λ を変えない",
    "λ + lambda_step * signal を計算する",
    "λmin 以上 λmax 以下へ切り詰める"
  ],
  "引数": {
    "config": "現在の設定",
    "signal": "リーグの信号。-1〜1。正なら同一性を強める方向へ動かす"
  },
  "戻り値": { "lambda": "調整後の λ" },
  "副作用": ["config は変更しない。新しい値を返すだけ"],
  "エラー": { "std::invalid_argument": "signal が -1〜1 外、または設定が不正な時" },
  "補足": ["信号を作る規則（勝率と同一性の重み付け）は #342 で未確定。呼び出し側が与える"]
}
*/
[[nodiscard]] double adjust_lambda(const ObjectiveConfig& config, double signal);

} // namespace kadoka::kogashi
