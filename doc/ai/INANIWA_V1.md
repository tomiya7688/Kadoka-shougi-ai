# 今年は不作だなあ（稲庭戦法の Oddball 公式AI）v1

- 目的: 稲庭戦法の制約（低い陣形・待機・打開責任の押し付け）を純粋な評価式として定め、依存しない部分を実装します。
- 状態: v1 実装中（純粋評価層の第1〜第3単位。Core 接続、探索、学習、対局評価への接続は後続単位）
- 最終確認日: 2026-12-24
- 関連: [Issue #347](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/347)（親 #205）、[鳴（Promotion 特化 AI）v1](MEI_PROMOTION_V1.md)（同じ構成の純粋評価層の参照）

## 要約

今年は不作だなあは、稲庭戦法の同一性（低い陣形、待機、相手へ打開責任を押し付ける）を保ちながら勝率を高める公式AIです。この文書は、その判断の式（稲庭領域の適合度、待機手の余力、打開責任、相手の譲歩量、反撃の発火、離脱の判断、反復と引き分け、時間制御別の集計、歴史的由来の分離）を定めます。

純粋な式は `tools/inaniwa`（標準ライブラリのみ）にあります。入力の特徴量は呼び出し側が作ります。盤面からの特徴量（Core 接続）、探索、学習、対局評価は後続単位です。数値の既定値は Issue #347 の初期値で、実測の後に見直します。

## 範囲と対象外

- 対象: 完了条件のうち、依存せず作れる式（Inaniwa Territory、Waiting Move Economy、Break Responsibility、Forced Commitment、counterattack trigger、exit policy、repetition/draw policy、time-control matrix の集計、historical dataset の由来分離、Pure/Reference の名前と1項の値、exploiter の追加と検査）。
- 対象外: 下の「未実装と依存」の表に理由つきで残します。

## 構成

| ファイル                                               | 役割                                          | 依存                     |
| -------------------------------------------------- | ------------------------------------------- | ---------------------- |
| `tools/inaniwa/include/kadoka/inaniwa/inaniwa.hpp` | 特徴量・設定・判定の公開宣言                              | 標準ライブラリ                |
| `tools/inaniwa/src/inaniwa.cpp`                    | 上の宣言の実装                                     | 標準ライブラリ                |
| `tests/inaniwa_test.cpp`                           | 式の値・境界・不正入力の検査（ctest `kadoka_inaniwa_test`） | `kadoka_shogi_inaniwa` |

## 式と既定値

各特徴量は 0〜1 で、大きいほど稲庭戦法の方向に近い値として渡します。危険側の量は呼び出し側で反転します。

| 項目                   | 式                                                                | 既定値（#347）                            |
| -------------------- | ---------------------------------------------------------------- | ------------------------------------ |
| InaniwaAffinity      | 8項の重み付き平均（0〜1）                                                   | 重みは全て 1.0、領域の閾値は 0.5                 |
| WaitingReserve       | 安全な可逆手 + 安全な往復 + 手番を失わない再配置                                      | 整数の合計（単純な無限往復は別途禁止）                  |
| 循環の分類                | 構造が変われば生産的。変わらず3回以上の反復は禁止。それ以外は中立                                | 反復の禁止閾値は 3、2 以上であること                 |
| BreakResponsibility  | (相手の余力 - 自分の余力) / 合計（-1〜1）。正は自分が動かす責任                            | 自分の余力は有用な待機から陣形の劣化を引いた値              |
| ForcedCommitment     | 不可逆な歩の前進 + 犠牲 + 陣形の弱化 + 玉の露出 + 過伸びの和                             | 各項の重みは 1.0 相当（和）                     |
| CounterattackTrigger | 重み × (相手の過伸び + 玉の露出 + 攻め駒の疲弊 + 戦術的利得) - 同一性の離脱費用                 | 重み 1.0、離脱費用の重み 1.0、発火の閾値 1.0         |
| 離脱の判断                | Pwin または戦術的安全が床未満なら安全のため離脱。離脱の価値が留まる価値を余裕以上に上回れば価値のため離脱。それ以外は留まる | Pwin・戦術的安全の床 0.5、余裕 0.1、同一性の記録の床 0.5 |
| LossToDrawConversion | 負けの局面から引き分けに持ち込めた数 / 負けの数。負けが無い時は空                               | —                                    |
| 引き分けの価値（draw != win） | 勝ち 1、負け 0、引き分けは draw_value                                       | draw_value は 0.5                     |
| 修復ループの失敗の分類 | 兆候（9項目）を失敗の種類へ1対1で対応づける。優先順位は付けず、兆候の無い種類は出さない | 既定値は全て偽（兆候なし）                        |
| exploiter の攻め方 | 11種類の列挙（CENTRAL_BUILDUP から FORCED_STRUCTURAL_CONCESSION まで）と名前           | —                                    |
| exploiter population の検査 | 識別子は空不可で、population 内で重複不可                                     | —                                    |
| exploiter の追加 | 既存の検査（空不可・重複不可・攻め方の検査）を通した新しい一覧を返す。元の一覧は変えない | — |
| Pure/Reference の1項の値 | 5つの参照は、対応する1項だけを重み付きで返す（他の項は評価しない） | 重みは全て 1.0（#347） |

既定値は、既存の 0〜1 閾値（0.5）の桁に合わせ、Issue #347 の初期値として置きます。実測の後に設定から変えられます。

## 時間制御の集計

時間制御は NoIncrement、Increment、Byoyomi、FixedPerMove、LongTime、Infinite の6種類に分けます。各集計は対局数・勝ち数・時計による勝ち数を持ち、勝率と「時計によらない勝率」（盤上で勝った割合）を別に出します。Rating は含めません（リーグ側の後続単位）。

Issue 本文の `con` は意味が確定しないため、この版では区分に入れていません（未解決）。

## 歴史データの由来

由来は source-confirmed、reconstructed、AI-generated の3種類で、混ぜずに分けます。source-confirmed と reconstructed は出典または根拠が空であれば拒否します。bucket は Issue #347 の12種類（ORIGINAL から DESCENDANT まで）です。

## Pure / Reference

参照実装の名前（`pure_inaniwa_historical_v1`、`pure_waiting_move_economy_v1`、`pure_break_responsibility_v1`、`pure_low_structure_defense_v1`、`pure_forced_commitment_v1`）を定めます。`pure_reference_value` は、参照ごとに1項だけを評価し、重みを掛けた値を返します（他の項は評価しません）。

| 参照 | 有効な1項 | 値 |
| ---- | ---- | ---- |
| pure_inaniwa_historical_v1 | 稲庭領域の適合度（InaniwaAffinity） | 0〜1 |
| pure_waiting_move_economy_v1 | 待機手の余力（WaitingReserve） | 0 以上の整数（手数） |
| pure_break_responsibility_v1 | 打開責任（BreakResponsibility） | -1〜1 |
| pure_low_structure_defense_v1 | 低い陣形の度合い（`low_rank_compactness`） | 0〜1 |
| pure_forced_commitment_v1 | 相手の強制的な譲歩量（ForcedCommitment） | 0 以上 |

重みは `PureReferenceWeights` の参照ごとの項で、既定値は全て 1.0（#347）です。Issue 本文は参照の名前だけを定め、1項との対応は書いていません。上の対応は実装の判断であり、Issue 本文との照合が必要です（未確定）。対局評価で参照同士を比べる部分は後続単位です。

## 既定値の理由と退けた案

- 参照の重み（既定値 1.0）: 参照ごとの値の桁が揃わないため、重みは 1.0 を基準にします（#347 の初期値）。退けた案は、各項を 0〜1 に正規化してから重み付けする案です。WaitingReserve は手数（整数）で、ForcedCommitment は上限の無い和なので、正規化すると値の意味が変わります。そのため、この版は生の値を返し、比較の時に呼び出し側で正規化します。
- pure_inaniwa_historical_v1 の1項: 適合度（8項の重み付き平均）を使います。退けた案は、8項のうち1つを選ぶ案です。歴史的な稲庭の同一性を1つの特徴量で代表させるのは根拠が弱いため、退けました。
- pure_low_structure_defense_v1 の1項: `low_rank_compactness`（低く平らな陣形の度合い）を使います。退けた案は、`own_camp_hole_freedom`（自陣の穴の少なさ）と、8項の平均です。穴の少なさは修復ループの StructuralHole の兆候に近く、「低い陣形」の定義とずれます。8項の平均は InaniwaAffinity と同じになり、参照の独立性が無くなるため退けました。
- exploiter の追加: 元の一覧を変えず、新しい一覧を返します。退けた案は、一覧を直接書き換える案です。不変条件（空不可・重複不可）を保つため、追加のたびに既存の検査をかけます。由来が出典の要件を満たすかは、`HistoricalEntry` 側で扱うため、ここでは検査しません（ExploiterSpec の補足どおり）。

## 仕様不足（#347）

Issue 本文だけでは決まらず、推測で決めていない項目です。実装は既定値や未対応として残し、確定の後に直します。

| 項目 | 不足している内容 | この版の扱い |
| ---- | ---- | ---- |
| 時間制御 `con` | 意味（連続対局の時間制御か、持ち時間の別名か）が本文から定まらない | 区分に入れない（未解決） |
| Pure/Reference の1項の対応 | 5つの参照が評価する項の指定が本文にない | 上の表の対応を実装の判断として置く。Issue 本文との照合が必要 |
| Pure/Reference の重み | 参照ごとの重みの指定が本文にない | 全て 1.0 の仮の値（#347 の初期値として設定化） |
| historical lineage の出典 | 歴史資料の一覧・採用基準・由来の確認方法が本文にない | 出典を持たない由来は source-confirmed・reconstructed として拒否する。資料の収集は未実装 |
| Modern optimizer の探索・学習の方式 | 探索の深さ、学習の目的関数、個体群の更新規則が本文にない | 未実装（依存先の仕様が決まるまで作らない） |
| exploiter 個体群の育成 | 個体の生成・選抜の方法が本文にない | 追加と検査だけ実装。育成は未実装 |
| 修復ループの分岐修復 | 失敗ごとの修復手順が本文にない | 失敗の分類だけ実装。修復は未実装 |
| 盤面からの特徴量（Core 接続） | #217 の入出力の細部（履歴・合法手・終局判定の受け渡し）が本文にない | 特徴量は呼び出し側が与える。Core 接続は未実装 |
| 閾値・重みの既定値 | 実測の前の値が本文にない | 0.5・1.0 などを初期値として設定化。実測の後に見直す |

## 未実装と依存

| 完了条件                                         | 状態         | 依存                     |
| -------------------------------------------- | ---------- | ---------------------- |
| historical lineage research                  | 未実装        | 外部資料の収集と出典の確認          |
| Modern Inaniwa optimizer                     | 未実装        | 探索・学習の後続単位             |
| exploiter population の個体群（育成・攻め方の探索。追加と検査は実装済み） | 一部実装 | 対局評価・学習 |
| repair loop（失敗の分類は実装済み。分岐の修復は未実装） | 一部実装       | 対局評価・探索・学習              |
| 盤面からの特徴量（Core adapter）                       | 未実装        | #217 Core の履歴・合法手・終局判定 |
| Registry 登録と固定条件の対局                          | 未実装        | Core adapter、Registry  |
| constrained / general benchmarks、General Gap | 未実装        | 対局評価（Rating の算出）       |
| Pure/Reference の対局評価（参照同士の比較） | 未実装（1項の値は実装済み） | 対局評価 |
| #323 visualization                           | 未実装        | #323 GUI               |
| #16 stress-test integration                  | 未実装        | #16 の対局評価              |
| 時間制御 `con`                                   | 未解決（意味未確定） | Issue 本文の確認            |

## 検証

- `kadoka_inaniwa_test`（ctest 名 `kadoka_inaniwa_test`）は、名前の対応、稲庭領域の適合度の境界、待機手の余力と循環の分類、打開責任・確約・反撃の発火、離脱の hard floor と判断、引き分けの価値・負けからの引き分け変換、時間制御別の集計、由来の分離、修復ループの失敗の分類、exploiter の検査と追加、Pure/Reference の1項の値を検査します。exploiter の追加は元の一覧が変わらないことと、重複・空・未知の攻め方の拒否を確認します。Pure/Reference は重み 0・負・範囲外の拒否と、他の項の重みの影響を確認します。
