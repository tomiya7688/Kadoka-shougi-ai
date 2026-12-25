#pragma once

// フンコロガシ（Issue #342）の状態とデータ区分の名前を与える純粋部分。
// Core・探索・学習に依存せず、列挙値と表示・記録用の固定名だけを扱う。

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace kadoka::fumkorogashi {

/* {
  "責務": "フンコロガシの棒玉の状態（Dung Beetle State）を列挙する",
  "値": {
    "Nest": "初期位置・通常の玉",
    "Rolling": "玉を前進し始めた状態",
    "EscortedRoll": "駒に護衛されながら進軍している状態",
    "FrontKing": "玉が前線戦力になっている状態",
    "Contact": "相手駒・玉との近接戦",
    "CheckStorm": "王手の連続を受けている状態",
    "Trapped": "退路不足で玉が閉じ込められた状態",
    "Retreating": "戦略的に撤退している状態",
    "SecondAdvance": "再び進軍している状態",
    "Descendant": "後継の棒玉系統の状態",
    "Outside": "棒玉の枠の外へ出た状態"
  },
  "補足": "状態遷移の規則は仕様が無いため未定義（仕様不足）。ここでは名前だけを与える"
} */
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

/* {
  "責務": "フンコロガシの学習データの区分（Dataset buckets）を列挙する",
  "値": {
    "Entry": "入玉に関する局面",
    "Rolling": "玉を前進させる局面",
    "Escorted": "護衛付きで前進する局面",
    "FrontKing": "玉が前線にいる局面",
    "Contact": "近接戦の局面",
    "CheckStorm": "王手の連続の局面",
    "Trapped": "玉が閉じ込められた局面",
    "Retreat": "退却の局面",
    "SecondAdvance": "再前進の局面",
    "MateEscape": "詰みからの逃げの局面",
    "Descendant": "後継系統の局面",
    "OutsideControl": "棒玉の枠の外の制御の局面"
  },
  "補足": "各局面をどの区分へ振るかの規則は仕様が無いため未定義（仕様不足）"
} */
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

/* {
  "責務": "間宮久夢流の段階（Kyumu State）を列挙する",
  "値": {
    "DreamSeed": "初期の構想に入る段階",
    "ThirdRankKing": "三段玉の拠点にある段階",
    "FrontierClearing": "飛角金銀桂で上部を開拓する段階",
    "GoldRam": "棒金系で前進する段階",
    "BishopSilverDrill": "引角と斜め棒銀で進む段階",
    "KingRoll": "棒玉で玉を前進させる段階",
    "EnemyBorder": "敵陣の境界へ到達した段階",
    "EnteringKing": "玉を入玉させる段階",
    "EnemyCampFortress": "敵陣内で玉を安定させる段階",
    "DeclarationBuild": "適用ルールに応じて宣言条件を整える段階",
    "RetreatRetry": "退却して立て直す段階（RETREAT と RETRY を 1 つに統合・#342）",
    "Descendant": "後継の系統の段階"
  },
  "補足": "段階間の遷移規則は仕様が無いため未定義（仕様不足）。ここでは名前だけを与える"
} */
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
    RetreatRetry,
    Descendant,
};

/* {
  "責務": "間宮久夢流の資料の由来の層（Historical Reconstruction Dataset）を列挙する",
  "値": {
    "SourceConfirmed": "史料・棋譜で確認できた局面（層 1）",
    "ReconstructedCanonical": "資料から再構成した標準の枝（層 2）",
    "ModernReanalysis": "現代の強いエンジンによる再解析（層 3）",
    "SelfPlayExtension": "自己対局による拡張（層 4）",
    "AntiKyumuExploiter": "間宮久夢流を崩す相手の探索による局面（層 5）",
    "WeirdDeviation": "奇妙な逸脱の局面（層 6）"
  },
  "補足": "由来の層は記録の区分であり、AI 生成の派生と原典由来を provenance で区別するために使う"
} */
enum class HistoricalLayer : std::uint8_t {
    SourceConfirmed,
    ReconstructedCanonical,
    ModernReanalysis,
    SelfPlayExtension,
    AntiKyumuExploiter,
    WeirdDeviation,
};

/* {
  "責務": "間宮久夢流を崩す相手の戦法（Anti-Bougyoku population の攻め方）を列挙する",
  "値": {
    "ContinuousCheck": "連続王手",
    "SacrificeCheck": "駒を捨てての王手",
    "RetreatLaneCut": "玉の退路の遮断",
    "EscortRemoval": "護衛駒の除去",
    "LongRangeTargeting": "飛車・角の遠隔攻撃",
    "MatingNet": "詰みの網",
    "KingIsolation": "玉の孤立化",
    "FakeOpeningCorridor": "偽の開通路",
    "ForwardKingTrap": "前進した玉への罠"
  },
  "補足": "攻め方の探索規則は仕様が無いため未定義（仕様不足）。ここでは分類の名前だけを与える"
} */
enum class AntiBougyokuExploit : std::uint8_t {
    ContinuousCheck,
    SacrificeCheck,
    RetreatLaneCut,
    EscortRemoval,
    LongRangeTargeting,
    MatingNet,
    KingIsolation,
    FakeOpeningCorridor,
    ForwardKingTrap,
};

/* 列挙値の個数（DungBeetleState の全値数） */
inline constexpr std::size_t kDungBeetleStateCount = 11;

/* 列挙値の個数（DatasetBucket の全値数） */
inline constexpr std::size_t kDatasetBucketCount = 12;

/* 列挙値の個数（KyumuState の全値数・#342） */
inline constexpr std::size_t kKyumuStateCount = 12;

/* 列挙値の個数（HistoricalLayer の全値数・#342） */
inline constexpr std::size_t kHistoricalLayerCount = 6;

/* 列挙値の個数（AntiBougyokuExploit の全値数・#342） */
inline constexpr std::size_t kAntiBougyokuExploitCount = 9;

/* {
  "責務": "棒玉の状態の固定名（記録・表示用）を返す",
  "処理": [
    "状態に対応する大文字の固定名を返す",
    "未知の値なら例外を送出する"
  ],
  "引数": { "state": "名前を求める棒玉の状態" },
  "戻り値": { "name": "例: NEST, ROLLING などの固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "表示言語に依らず固定名を返す。GUI 側の表示文言は #323 で別に定める"
} */
std::string_view dung_beetle_state_name(DungBeetleState state);

/* {
  "責務": "学習データの区分の固定名（記録用）を返す",
  "処理": [
    "区分に対応する大文字の固定名を返す",
    "未知の値なら例外を送出する"
  ],
  "引数": { "bucket": "名前を求める区分" },
  "戻り値": { "name": "例: ENTRY, ROLLING などの固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "データセットの保存形式で使う名前と一致させる"
} */
std::string_view dataset_bucket_name(DatasetBucket bucket);

/* {
  "責務": "間宮久夢流の段階の固定名（記録・表示用）を返す",
  "処理": [
    "段階に対応する大文字の固定名を返す",
    "未知の値なら例外を送出する"
  ],
  "引数": { "stage": "名前を求める段階" },
  "戻り値": { "name": "例: DREAM_SEED, KING_ROLL などの固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "RETREAT_RETRY は RETREAT と RETRY を統合した仮の名前（#342）"
} */
std::string_view kyumu_state_name(KyumuState stage);

/* {
  "責務": "資料の由来の層の固定名（provenance 記録用）を返す",
  "処理": [
    "層に対応する大文字の固定名を返す",
    "未知の値なら例外を送出する"
  ],
  "引数": { "layer": "名前を求める由来の層" },
  "戻り値": { "name": "例: SOURCE_CONFIRMED, WEIRD_DEVIATION などの固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "層の番号（1 から 6）は列挙の宣言順と一致させる"
} */
std::string_view historical_layer_name(HistoricalLayer layer);

/* {
  "責務": "相手の棒玉殺しの分類の固定名（データ記録用）を返す",
  "処理": [
    "分類に対応する大文字の固定名を返す",
    "未知の値なら例外を送出する"
  ],
  "引数": { "exploit": "名前を求める分類" },
  "戻り値": { "name": "例: CONTINUOUS_CHECK, MATING_NET などの固定名（静的な文字列）" },
  "副作用": "なし",
  "エラー": "列挙値が範囲外なら std::invalid_argument",
  "補足": "発見された棒玉殺しを hard dataset に記録する際の分類名として使う"
} */
std::string_view anti_bougyoku_exploit_name(AntiBougyokuExploit exploit);

} // namespace kadoka::fumkorogashi
