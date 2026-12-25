# ピピ、ガガガ...ポカン（#314）経験記憶と検索 v1

- 目的: 現在局面に関係する過去の経験を記憶から検索し、検証を通った票だけを Base の手へ安全に融合する仕組みを定義する
- 状態: v1 仕様（実装済み。対局による A/B の実測と学習型エンコーダは後続）
- 最終確認日: 2026-12-22
- 承認: 主担当 / 承認日: 2026-12-22（下の「仕様の補完」の項目）
- 関連: [Issue カタログ #314](../ai_catalog/ISSUES_356-302.md)、[αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)、[ノットマイナス v1](tree/NOT_MINUS_V1.md)

## 要約

過去の経験（局面・指した手・候補・結果・由来）を `EpisodicStore` に記憶し、現在局面と同じ状態（完全一致）または似た状態（埋め込みの余弦類似度）の経験を検索します。検索結果は現在局面で合法性・類似度・経路の一致・由来の有用性・版の古さを検証し、手ごとの票にまとめます。`choose_move` は Base（αβ探索）の手を必ず求め、票のある手と Base の手だけを1手読みの評価で比べ、基準より `guard_cp` 以上悪い手は採りません。索引が無い、予算が足りない、例外が出た場合は Base の手に戻ります。

## 学習の扱い（判断の根拠）

Issue の意図に「Retrieval-aware training」「positive retrieval（役立った記憶の強化）」「negative retrieval（誤誘導した記憶を覚える）」が明記されています。ここでの学習は機械学習に限らず、対局や経験の結果から記憶の有用性（役立った回数・害になった回数）を更新する仕組みを指すと解釈し、その部分を実装します。

- 有用性の更新は `record_outcome` で明示的に呼んだ時だけ行い、対局の途中で自動的には動かしません。
- 数値（検証・融合・採用条件の係数）は `ValidatorConfig`・`FusionConfig`・`AdoptionGate` に持ち、リーグ結果を見て人が書き換えます。自動では更新しません。
- 学習型の埋め込み（学習済みエンコーダ）は本 v1 では実装しません。v1 は手作りの特徴量で、版（`kEncoderVersion`）で管理します。

## 対象と対象外

| 項目                                                 | 扱い                                    | 根拠                                   |
| -------------------------------------------------- | ------------------------------------- | ------------------------------------ |
| Memory Entry（局面・履歴・埋め込み・候補・結果・由来・有用性）              | 実装（将棋の局面に必要な項目。他のゲームの項目は既定値のままにする）    | Issue #314 の Memory Entry            |
| Memory Writer（重要度の重み付き和と書き込み判定）                    | 実装（重みと閾値は仮の値）                         | Issue #314 の Memory Writer           |
| exact 検索と semantic 検索（余弦類似度の下限つき）                  | 実装                                    | Issue #314 の Retrieval               |
| history-aware 検索（経路の一致で減衰）                         | 実装（経路の文脈を比較する形まで）                     | Issue #314 の history-aware retrieval |
| Retrieval Validator（合法性・類似度・経路・有用性・版・一致度）          | 実装                                    | Issue #314 の Retrieval Validator     |
| Safe Fallback（Base の即時復帰、索引・予算・例外）                 | 実装                                    | Issue #314 の Safe Fallback           |
| Memory Fusion（root candidate augmentation と安全な再順位） | 実装（1手読みの評価と guard による融合のみ）            | Issue #314 の Memory Fusion           |
| 負の検索の学習（negative_examples、有用性の記録）                  | 実装（抽出まで。学習の再実行は後続）                    | Issue #314 の Negative retrieval      |
| 削除（有用性の低い記憶から捨てる）                                  | 実装（容量超過時の1件削除）                        | Issue #314 の pruning                 |
| 圧縮・クラスタリング・hot/cold 階層                             | 対象外（後続）                               | 本 v1 の範囲外                            |
| 版の移行（埋め込みの再計算）                                     | 実装（`migrate_embeddings`）              | Issue #314 の version migration       |
| 縮退（ノード予算に応じた Full / ReducedTopK / HotOnly / Off）   | 実装（決定的なノード予算で代用）                      | Issue #314 の deadline-aware path     |
| 隠し情報の混入の拒否                                         | 実装（deploy-only の索引と検索時の除外）            | Issue #314 の leakage 防止              |
| 同一計算量の Base A/B                                    | 判定関数（`adopt_retrieval`）のみ実装。対局の実行は後続  | Issue #314 の same-compute Base A/B   |
| メリースライムの Memory Expert I/F                         | 返却内容（`ExpertReport`）の作成まで。双方向の書き戻しは後続 | Issue #314 の Expert I/F              |
| AI Pool / League 登録と公式 manifest                    | 対象外（後続。リーグ登録の仕組みを使う）                  | 本 v1 の範囲外                            |
| 他ゲームの adapter（麻雀・テトリス）                             | 対象外（後続）                               | Issue の将棋・チェス以外の項目                   |
| メモリ段階（Tiny〜Experimental）の RAM・VRAM 実測              | 対象外（件数の上限のみ定義）                        | 実測は後続                                |

## 構成

- `tools/episodic_memory/include/kadoka/episodic_memory/episodic_memory.hpp` と `src/episodic_memory.cpp`: 記憶、検索、検証、融合、縮退、Expert 報告。
- `tests/episodic_memory_test.cpp`: 検証（CTest 名 `episodic_memory_test`）。
- `CMakeLists.txt`: ライブラリ `kadoka_shogi_episodic_memory` とテストの追記のみ。

## 仕様

### 局面の埋め込み（v1）

`encode_position_v1` は sfen から 62 次元の単位ベクトルを作ります。駒字の数（大文字は先手、小文字は後手。持ち駒を含む）52 次元、段ごとの駒数 9 次元、手番 1 次元です。同じ局面は同じ埋め込みになり、手番が違えば埋め込みも変わります。

### 状態キーと完全一致

状態キーは手数を除いた sfen の先頭3欄です。同じ盤面・手番・持ち駒なら手数が違っても完全一致になります。

### 記憶の書き込み（Memory Writer）

重要度は次の式で求め、閾値以上なら書きます（#314 仮の値）。

- 重要度 = 0.25 × novelty + 0.25 × future_usefulness + 0.15 × severity + 0.15 × uncertainty + 0.10 × (1 − coverage) − 0.30 × redundancy（0以上1以下に収める）
- 閾値は 0.30 です。

### 検索（Retrieval）

- 条件に合うもののみ対象にします。ゲームが同じ、推論時に利用可能（deploy-time accessible）、埋め込みの版が一致、除外する由来でない、の4条件です。
- 状態キーが一致したものは完全一致（類似度1）、他は余弦類似度を求め、下限（既定 0.90）未満を捨てます。
- 完全一致、類似度の高い順、格納順で並べ、件数（既定 8）まで返します。

### 検証（Retrieval Validator）

- 結果が +1 の記憶は推奨、-1 の記憶は回避（negative retrieval）として扱います。0 は捨てます。
- 指した手が現在局面で合法でなければ捨てます。
- 寄与 = 類似度 × 経路係数 × 由来の信頼度 × 有用性の割合 × 版の係数。経路の文脈が違えば経路係数（0.70）を掛けます。版が違う、または古すぎれば版の係数（0.50）を掛けます。
- 手ごとに寄与を合計し、検索結果の件数で割ります。絶対値が 0.20 未満の票は捨てます。

### 融合と Base への安全な戻り（Fusion と Fallback）

1. Base の αβ 探索（深さ3、ノード上限 200000、MaterialEvaluator）で最善手を求めます。合法手が無ければ終わります。
1. 縮退段階を決めます。索引が使えなければ Off（理由: IndexUnavailable）。ノード予算が 1000000 以上なら Full、100000 以上なら ReducedTopK（件数を半分）、10000 以上なら HotOnly（新しい 64 件）、それ未満なら Off（理由: Deadline）。
1. 検索と検証で票を得ます。検索で例外が出たら Base に戻します（IndexUnavailable）。票が無ければ Base（NoVotes）。
1. 票のある手と Base の手だけを、1手読みの評価（手番側の視点）へ寄与を加えて比べます。評価 = 1手読みの評価 + bonus_cp × 寄与（bonus_cp 既定 150 cp）。基準手より guard_cp（既定 200 cp）以上悪い手は採りません。記憶が触れていない手は動かしません。
1. 最も良い手を採ります。Base と同じなら BaseKept、異なれば MemoryAdopted です。

### 数値の扱い

検索件数、閾値、係数、縮退のノード予算、Base の深さは #314 の仮の値です。リーグ対局や A/B の結果を見て人が更新します。自動では更新しません。

### 採用条件（同一計算量の A/B）

`adopt_retrieval` は、対局数が 400 以上、かつ得点率（勝ち＋引き分けの半分）の差（記憶あり − Base）が 0.02 以上のとき採用してよいとします。判定だけを行い、採用の切り替えは人が決めます。

### 隠し情報の扱い

- deploy-only の索引（既定）は、隠し情報を含む記憶の追加を拒否します。
- 隠し情報の記憶は、索引が deploy-only でなくても検索に出ません。

### 版の移行

検索は埋め込みの版が一致する記憶だけを使います。古い版の記憶は `migrate_embeddings` で状態キーから再計算します。未知の版は拒否します。

### Memory Expert（メリースライム向け）

`build_expert_report` は、寄与の大きい順の推奨手、最大の正の寄与（memory_value）、検索の最大類似度（retrieval_confidence）、新規性（1 − 最大類似度）、タグ（重複なし）、見込みの得点（最大寄与 × bonus_cp）を返します。

## 仕様の補完

Issue の本文には、類似度の下限、件数、閾値、係数、ノード予算の具体値がありません。本 v1 では次の案を採ります。

- 数値は上の「仮の値」を使い、実測の後に人が更新します（推測で固定しません）。
- 融合は全手の探索ではなく、票のある手と Base の手だけを1手読みで比べる方式にします。理由は、記憶の誤りがそのまま探索を汚染しないよう、変更を小さく保つためです。
- 縮退の判定は時間ではなく決定的なノード予算で行います。理由は、試験を再現可能にするためです。

## 完了条件の状態

| 完了条件                                     | 状態                                   | 試験                                                          |
| ---------------------------------------- | ------------------------------------ | ----------------------------------------------------------- |
| 公式AI manifest                            | 未実装（後続）                              | なし                                                          |
| Episodic Memory schema                   | 実装                                   | `test_exact_and_semantic` ほか                                |
| exact + semantic retrieval               | 実装                                   | `test_exact_and_semantic`                                   |
| learned/validated position embedding     | 一部（手作りの v1。学習型は後続）                   | `test_encoder`                                              |
| Retrieval Validator                      | 実装                                   | `test_validator`                                            |
| safe Base fallback                       | 実装                                   | `test_choose_move_fallback`                                 |
| Memory Writer / importance               | 実装                                   | `test_writer_and_gate`                                      |
| positive/negative retrieval training     | 一部（有用性の記録と抽出まで）                      | `test_store_capacity_and_outcomes`                          |
| search integration                       | 実装（1手読みの融合）                          | `test_fusion_safety`                                        |
| harmful retrieval 監視                     | 一部（negative_examples）                | `test_store_capacity_and_outcomes`                          |
| pruning/compression/version migration    | pruning と版の移行は実装、圧縮は後続               | `test_store_capacity_and_outcomes`、`test_version_migration` |
| deadline-aware path                      | 実装                                   | `test_degradation_levels`                                   |
| hidden-information leakage test          | 実装                                   | `test_leakage_and_source`                                   |
| same-compute Base A/B                    | 判定のみ実装（対局は後続）                        | `test_writer_and_gate`                                      |
| AI Pool / League登録                       | 未実装（後続）                              | なし                                                          |
| 賢者メリースライム Memory Expert I/F              | 返却内容のみ実装                             | `test_hot_only_and_expert_report`                           |
| 汎用 Retrieval/Episodic Memory Preset との分離 | 本 v1 は shogi 専用の実装。汎用 Preset への分離は後続 | なし                                                          |

## 残り（後続）

- 学習型の埋め込み、対局を回す A/B、リーグ登録、公式 manifest。
- 圧縮、hot/cold 階層、メモリ段階ごとの RAM・VRAM 実測。
- 麻雀・テトリスの adapter、メリースライムとの双方向の書き戻し。
- 全手の探索による融合（現在は1手読みの評価）。

## 仕様不足（#314）

本 v1 の範囲で依存しない部分は実装済みです。次の項目は、他 Issue の未実装部分または仕様の欠落があるため、推測で実装しません。

- 依存: 公式AI manifest（#205 の manifest 契約と、その接続先の #209）が決まるまで、公式 manifest は作りません。
- 依存: AI Pool / League 登録（#205 系のリーグ登録の受け口）が未実装のため、登録は後続です。
- 依存: 同一計算量の Base A/B の対局実行（対局基盤）。判定関数 `adopt_retrieval` の閾値は、対局の実測の後に決めます。
- 依存: 学習型の埋め込みエンコーダ（学習基盤）。v1 の手作り特徴量は版 `kEncoderVersion` で管理します。
- 依存: 汎用 Retrieval / Episodic Memory Preset との分離（#302 の汎用 Preset 契約）。
- 依存: メリースライムとの双方向の書き戻し（#16 側の Expert 受け口）。v1 は `ExpertReport` の返却までです。
- 仕様不足: 圧縮（重複の統合、クラスタリング、hot/cold 階層）の方式が Issue に無く、方式と閾値を決める根拠がありません。方式を決めてから実装します。
- 仕様不足: 有害な検索の監視（harmful retrieval の率の上限と、監視後の動作）の閾値が無く、v1 は `negative_examples` の抽出までです。
- 仕様不足: メモリ段階（Tiny〜Experimental）の RAM・VRAM の上限値が無く、v1 は件数の上限のみ定義します。
- 仕様不足: 他ゲームの adapter（麻雀・テトリス）の状態表現と隠し情報の扱いが未定です。

## 試験

`episodic_memory_test` が次を確認します。埋め込みの決定性と単位長、完全一致と近似一致、隠し情報の拒否と由来の除外、版の移行、検証の拒否と寄与の符号、容量の刈り込みと有用性の記録、重要度と採用条件の境界、Base への戻り（索引なし・予算0）、縮退の段階、融合の安全性（bonus 0 なら Base を保つ）、hot_only と Expert 報告、不正な設定の拒否。
