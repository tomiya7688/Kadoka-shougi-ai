# ハイパーアルコール（鬼殺し Family の修復 AI）v1

- 目的: 鬼殺し Family の枝の分類、攻めの濃度・桂の価値・鬼殺しの価値・回収価値・奇襲依存度の式、既知の反駁を持つ RefutationMap を、探索や学習に依存しない純粋部分として定めます。
- 状態: v1 実装中（純粋な式と枝の管理、種類の名前、Pure/Reference の識別名の第3単位。探索・Core 接続・対局評価・学習は後続単位）
- 最終確認日: 2026-12-24
- 関連: [Issue #348](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/348)（親 #205）、[鳴（Promotion 特化 AI）v1](MEI_PROMOTION_V1.md)、[シーソー v1](SEESAW_V1.md)

## 要約

ハイパーアルコールは、古典的な鬼殺しを核に、対策を知る相手に対しても戦法の同一性（鬼殺し Family）を保ったまま勝ちを狙う公式AIです。この文書は、その中で盤面に依存しない純粋部分を定めます。対象は、枝の種類と由来、攻めの段階の名前、濃度・桂の価値・鬼殺しの価値・回収価値・奇襲依存度の式、既知の反駁を持つ RefutationMap です。

純粋部分は `tools/hyper_alcohol`（標準ライブラリのみ）にあります。式は Issue #348 の本文どおりで、係数は全て 1 です。新しい数値は追加していません。

## 範囲と対象外

- 対象:
  - 枝の種類（BranchFamily）、由来（Provenance）、攻めの段階の名前（AlcoholState）、相手の識別（IdentityMode）
  - Oni Territory の特徴の種類、Anti-Refutation Search の変形の種類、exploiter の種類、既知の受けの種類、修復ループの段階と循環（名前と順序だけ）
  - AlcoholConcentration、AdvancedKnightValue、OnigoroshiValue、RecoveryValue、SurpriseDependency の式と入力検査
  - RefutationMap（既知の最善応手の記録、死んだ枝の除外、修復枝の登録）
- 対象外（依存: 探索・Core・対局評価・学習）:
  - 盤面と合法手からの特徴量の作成（依存: Core 盤面と合法手、#217）
  - 攻めの段階の遷移（SOBER_SETUP から HIGH など）。閾値は対局評価に依存するため未実装（依存: 対局評価）
  - 最善応手の探索と Anti-Refutation Search（依存: 探索、Core）
  - 古典・新鬼殺し・石田流の初期分岐の棋譜からの再構築（依存: 棋譜データの整備）
  - 対策済み相手（exploiter 群）の学習、既知の受けを優先する教師データの生成（依存: 学習基盤）
  - 回収・第2波攻めの方策（依存: 対局評価）
  - OPEN/HIDDEN identity の対局ベンチマーク（依存: 対局評価）
  - GUI（依存: #323）、#16 のストレステスト統合（依存: #16）

## 構成

| ファイル                                                                 | 役割                                      | 依存                           |
| -------------------------------------------------------------------- | --------------------------------------- | ---------------------------- |
| `tools/hyper_alcohol/include/kadoka/hyper_alcohol/hyper_alcohol.hpp` | 枝の種類・由来・状態名・各式の入力型と関数・RefutationMap の宣言 | 標準ライブラリ                      |
| `tools/hyper_alcohol/src/hyper_alcohol.cpp`                          | 上の宣言の実装                                 | 標準ライブラリ                      |
| `tests/hyper_alcohol_test.cpp`                                       | 式の値、入力検査、Family の内外、RefutationMap の検査   | `kadoka_shogi_hyper_alcohol` |

CMake の対象は `kadoka_shogi_hyper_alcohol`（ライブラリ）と `hyper_alcohol_test`（ctest）です。

## 式

| 名前                   | 式（Issue #348 本文）                                                                                                           | 入力の検査                                           |
| -------------------- | -------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------- |
| AlcoholConcentration | tactical_commitment + irreversible_attack_moves + sacrifice_amount + king_exposure + knight_overextension                  | 各項は 0 以上の有限値                                    |
| AdvancedKnightValue  | fork_pressure + square_control + tempo_gain + attack_synergy - capture_risk - retreat_impossibility - stranded_probability | 正の項は有限値、罰の項は 0 以上、stranded_probability は 0 から 1 |
| OnigoroshiValue      | BestResponseValue + ExploitUpside + TransitionValue - RefutationRisk                                                       | BestResponseValue は必須で有限値、他は 0 以上               |
| RecoveryValue        | survival + transition_quality + compensation + future_attack - permanent_structure_loss                                    | permanent_structure_loss は 0 以上                 |
| SurpriseDependency   | WinRate(hidden) - WinRate(open)                                                                                            | 両方の勝率は 0 から 1                                   |

OnigoroshiValue は BestResponseValue を既定値なしの必須入力にしています。これにより、罠の上振れ（ExploitUpside）だけで鬼殺しを評価する弱い相手専用の値にならないようにします。

## RefutationMap

- 枝は枝ID、Family、Provenance、既知の最善応手の一覧を持ちます。
- 既知の反駁（最善応手）がある枝は死んだ枝です。`selfplay_targets` は死んだ枝と Family の外（Outside）の枝を自己対局の候補から外し、入力の順序を保ちます。
- 修復した枝は、元の枝とは別の枝IDで AiRepairedBranch として登録します。元の死んだ枝は候補に戻りません。
- 未登録の枝ID、空の枝ID、空の反駁は invalid_argument として拒否します。

## 完了条件との対応

| 完了条件（Issue #348）                           | 本単位                      | 残り（依存）                   |
| ------------------------------------------ | ------------------------ | ------------------------ |
| historical/classical branch reconstruction | 枝の種類と由来の型のみ              | 棋譜由来の枝の構築（依存: 棋譜データ）     |
| New Onigoroshi branch                      | NewOnigoroshi の枝の種類のみ    | 新鬼殺しの局面の定義（依存: 探索・Core）  |
| Oni Territory                              | 特徴の種類（OnigoroshiFeature、14 項目） | 親和度の式は仕様不足（Issue #348 に定義なし）。局面からの抽出（依存: Core） |
| RefutationMap                              | 記録・死んだ枝の除外               | 反駁の自動発見（依存: 探索）          |
| known-defense-first training               | 既知の受けの種類（KnownDefenseKind） | 教師データの生成（依存: 学習基盤）       |
| Anti-Refutation Search                     | 変形の種類（AntiRefutationKind、8 種） | 探索（依存: 探索、Core）          |
| AdvancedKnightValue                        | 式と入力検査                   | 盤面からの特徴量（依存: Core）       |
| AlcoholConcentration                       | 式と入力検査                   | 局面からの特徴量（依存: Core）       |
| OPEN/HIDDEN identity benchmark             | SurpriseDependency の式    | 対局での勝率の測定（依存: 対局評価）      |
| failed attack recovery                     | RecoveryValue の式         | 回収方策（依存: 対局評価）           |
| second attack / Ishida transition          | IshidaTransition などの枝の種類 | 変形の探索（依存: 対局評価）          |
| anti-Onigoroshi exploiter population       | exploiter の種類（ExploiterKind、9 種） | exploiter の学習（依存: 学習基盤）  |
| repair loop                                | AiRepairedBranch の登録、修復ループの段階と循環（RepairLoopStage、next_repair_stage） | 修復の反復（依存: 学習基盤、対局評価）     |
| Pure/Reference                             | 参照の識別名の種類（PureReferenceKind、5 種） | 参照版の実行（依存: 探索、対局評価）  |
| #323 visualization                         | 未実装                      | GUI（依存: #323）            |
| #16 stress-test integration                | 未実装                      | 統合（依存: #16）              |

## 種類の名前（第2単位）

- OnigoroshiFeature: Oni Territory の 14 項目（桂の進出・桂の軌跡・角道・角交換・7筋歩位・飛車の7筋参加・相手の6筋/7筋の守り・金銀の守り・両取り・玉の露出・攻めの手番・桂の退路・石田流/三間飛車への移行・罠への習熟）。
- AntiRefutationKind: Anti-Refutation Search の 8 種（1手前からの逸脱、手順の入れ替え、桂跳ねの遅延、角交換の時機、飛車の配置換え、歩の犠牲、石田流への転換、攻めの中止と代償の保持）。
- ExploiterKind: 対策済み相手の 8 種（古典的反駁、駒損回避、玉の反撃、高跳び桂の狩り、落ち着いた駒組み、定跡どおりの受け、戦術計算、強い汎用エンジン）と、AI が発見した鬼殺し破り（DiscoveredRefuter）。
- KnownDefenseKind: 既知の受けの 8 種（古典的な受け、金で受ける筋、桂跳ね封じ、角交換の拒否または選択、7筋反撃、居玉咎め、高跳び桂への罠、安全な駒組み）。
- PureReferenceKind: Pure/Reference の 5 つの識別名（pure_classical_onigoroshi_v1、pure_new_onigoroshi_v1、pure_advanced_knight_attack_v1、pure_refutation_map_v1、pure_trap_soundness_tradeoff_v1）。`pure_reference_from_name` で逆引きし、未知の名前は空を返します。参照版の実行は含みません。
- RepairLoopStage と next_repair_stage: Onigoroshi → ExploiterRefutes → RefutationMapUpdate → BranchMutation → TransitionRecoveryRepair → Rematch → Onigoroshi の循環。段階の実行条件は持ちません。

いずれも名前と順序だけで、探索・学習・対局の結果は含みません。Oni Territory の親和度の式（O(position) = OnigoroshiAffinity）は Issue #348 に定義がないため仕様不足として未実装です。

## 未決定の数値

本単位で新しく決めた数値はありません。式の係数は全て 1（本文どおり）です。状態遷移の閾値、濃度の段階の境界、確率の推定は対局評価に依存するため、この文書では定めません（依存: 対局評価、Issue #348）。

## テスト

`hyper_alcohol_test` は次を検査します。

- 各式の値が本文の式と一致すること
- 負の値、NaN、無限大、範囲外の確率が invalid_argument になること
- BestResponseValue が悪ければ、ExploitUpside があっても OnigoroshiValue が負になること
- Family の内側は Outside 以外で、表示名が enum と一致すること
- 死んだ枝が自己対局候補から外れ、入力の順序が保たれること
- 修復枝を登録しても、元の死んだ枝が候補に戻らないこと
- Pure/Reference の識別名が5件で重複せず、逆引きで元の種類に戻り、未知の名前を拒否すること
