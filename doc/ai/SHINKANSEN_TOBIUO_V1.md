# 新幹線トビウオ（公式AI）v1

- 目的: 自分の次回以降の意思決定コストを下げる根手選択の公式AI「新幹線トビウオ」の v1 の設計と、実装済みの範囲・未実装の範囲を定めます（Issue #327）。
- 状態: 一部実装（v1。コア・Registry・リーグ登録・テスト付き。#323 GUI と学習済み予測器は未実装）
- 最終確認日: 2026-12-24

## 要約

新幹線トビウオは、基準の強さを保ったまま、次に自分が考える局面の候補を小さくする根手を選びます。候補は「最良から許容幅以内の根手（強さの制約）」に限り、その中で予測した将来の自分の意思決定コストが最小の手を選びます。臨界局面では、対局中に貯めた節約分（ComputeBank）から深読みの予算を引き出します。予想した相手の応手が指された時は、準備した手を即指しします。

## 目的と非目標

- 目的: 将来探索を単純化して時間を節約し、同じ強さなら自己計算の少ない個体を高く評価できるようにする。
- 非目標: 単なる早指し。相手の局面を簡単にすること（相手の複雑化は迷宮の入口 #326 の目的）。

## 選択規則（Strength Constraint と SelfComplexity）

1. 各根手 m について、相手の応手 r ごとに、r の後の自分の合法手 x の値（手番側の視点、MaterialEvaluator）を求めます。
2. 根手の値は `value(m) = min_r max_x (-eval(after(m, r, x)))` の3手先の値です。
3. 応手 r の後の自分の候補幅は、最良から `width_tolerance_cp` 以内の x の数です（Decision Compression の「次の自分の手番の候補集合の幅」）。
4. 予測複雑さ（小さいほど単純）は `predict_self_complexity` で求めます。公式は候補幅・次の手番の合法手数の割引・候補差の線形式です。
5. 安全帯は `value(m) >= best - strength_tolerance_cp` の根手です。安全帯の中で予測複雑さが最小の手を選びます（`select_simplest_safe`）。同点は `seed` から決まる順で先の手です。

## 臨界局面と深読み（critical-position detector と ComputeBank）

- 臨界: 王手を受けている、最良と次善の差が `strength_tolerance_cp` 未満、または最良手の相手の応手で評価が `shock_cp` 以上下がる警報がある。
- 即指し（Fast Confidence）: 臨界ではなく、最良と次善の差が `fast_gap_cp` 以上。
- ComputeBank: 通常探索で節約した葉評価の数を貯めます。臨界局面では、残高から `reserve_floor`（時間予備の下限）を引いた分の一部（`critical_extra_budget` まで）を引き出し、上位 `refine_top_k` の根手を4手先まで読み直します。使わなかった分は戻します。
- 衝撃（Opponent Escape）: 先読みの予想と違う局面（相手が予想外の応手を指した）で、現局面の候補幅が `shock_width_threshold` 以上なら、残高の全量で深読みします。

## 先読みキャッシュ（prepared-line cache）

選んだ手について、予想した相手の応手（3手先の値が最小の応手）の後の局面の SFEN と、そこで指す自分の手、予測した候補幅を登録します。次の探索で同じ局面が来て、予測した候補幅が `shock_width_threshold` 未満なら、深読みせずに準備した手を指します（即指し、葉評価 0）。候補幅が広い局面では即指しに使いません。

## 時間切れ・中断・合法手

- 葉評価の予算または時間制限が切れたら、読み切れた根手の中から選びます。1手も読み切れなければ合法手の先頭を返します（合法 fallback）。
- 合法手・終局・千日手は Core（`generate_legal_moves`・`is_in_check`・`after_move`）のみを使います。履歴は使いません（千日手の裁定は Core に任せます）。

## 版（variant）と Registry

| 版                                          | Registry ID                          | 内容                                          |
| ------------------------------------------- | ------------------------------------ | ------------------------------------------- |
| 公式                                        | `shinkansen_tobiuo`                  | 予測式・ComputeBank・臨界深読み・先読みキャッシュを使う          |
| Pure（自己複雑さ最小化）                    | `pure_self_complexity_minimizer_v1`  | 安全帯の中で候補幅だけを最小化する基準個体                    |
| Pure（決定圧縮の選択）                      | `pure_decision_compression_selector_v1` | 候補幅から候補差を引いた値を最小化する基準個体                 |
| Pure（計算量保存の探索）                    | `pure_compute_conserving_search_v1`  | 候補幅と合法手数の割引和を最小化する基準個体。深読みしない    |

個体は `ParticipantRegistry` に `classical`・層 `raw` で登録します。ID は版と設定の SHA-256 から作るため、設定を変えると別の ID になります。公式 manifest の最小要素（名前・ID・版・Issue）は `official_manifest()` が返します。リーグ対局は `run_shinkansen_tobiuo_league()` が `ai_league` の計画に従って行います。

## 完了条件の達成状況（Issue #327）

| 完了条件                         | 状態   | 内容・理由                                                                                  |
| -------------------------------- | ------ | ------------------------------------------------------------------------------------------- |
| 公式AI manifest「新幹線トビウオ」   | 達成   | `official_manifest()`（名前・ID・版・Issue）                                              |
| SelfComplexity 定義              | 達成   | `SelfComplexityFeatures` と `predict_self_complexity`（版ごとの式）                         |
| Decision Compression             | 達成   | 応手ごとの次の自分の手番の候補幅・候補差・合法手数を特徴量にする（v1 は次の手番のみ）          |
| Future Compute Cost              | 一部   | 次の自分の手番（k=1）の候補幅と合法手数の割引和。割引和の純粋関数 `future_compute_cost` を追加。探索側が k≥2 の費用を埋める統合は未実装（#327 で後続） |
| Strength Constraint              | 達成   | `select_simplest_safe` が最良 - 許容幅の外の手を選ばない                                  |
| Self Complexity Predictor        | 一部   | 学習前の固定重みの線形式のみ。教師データ（#498 #500）が無いため学習済み予測器は未作成          |
| Fast Confidence                  | 達成   | `is_fast_confident`（差・警報・王手で判定）                                                |
| prepared-line cache              | 達成   | `PreparedLineCache`（予想応手の局面 SFEN → 手・予測候補幅）                                |
| ComputeBank time manager         | 達成   | `ComputeBank`（節約の貯蓄・予備の下限・臨界での引き出し・未使用分の返却）                       |
| critical-position detector       | 達成   | `is_critical_position`（王手・僅差・警報）と衝撃の判定                                      |
| Maze resistance                  | 一部   | 相手の逸脱の検出と衝撃時の深読み・安全な fallback は実装。迷宮の入口（#326）との対局試験は未実施 |
| failure taxonomy                 | 一部   | `TobiuoFailure` と固定名。対局ログからの自動分類器は未実装（#323 と対局記録の後）               |
| AI Pool / League 登録            | 達成   | `register_shinkansen_tobiuo_participant`・`run_shinkansen_tobiuo_league`                    |
| #323 integration                 | 未達   | #323（League GUI）が未実装のため、GUI への統合と時系列の表示は行っていない                   |
| Pure / Reference variants        | 達成   | 3版（上記の表）                                                                             |

## 仕様不足（#327）

Issue #327 の本文だけでは決まらず、推測で実装しなかった項目です。実測や後続 Issue で決めます。

| 項目                                | 不足している内容                                                                 | 依存先・扱い                                  |
| ----------------------------------- | -------------------------------------------------------------------------------- | --------------------------------------------- |
| Future Compute Cost の k≥2 費用     | 割引率 `discount` の値、何手先まで読むか、探索側で k≥2 の費用をどう測るか未定        | 探索統合の後続。純粋関数のみ実装              |
| ClockReserveValue                   | 節約した時間を「葉評価数」から秒へ換算する式が未定                                  | 実測の対局時計ログが必要。ComputeBank は葉評価数で動作 |
| Self Complexity Predictor の入力・出力 | `clock`・`search stats` の正確な特徴量の並びと、教師データの形式が未定            | #498 #500 の教師データ待ち。学習は未実施        |
| Decision Compression の指標         | 「expected convergence depth」「stable PV probability」の計算方法が未定              | 予測器と同じ後続                              |
| Fast Confidence の閾値              | `fast_gap_cp` と警報の強さの閾値が暫定値のみ                                      | 対局試験後に決定（設定の `#327 仮`）            |
| complexity shock の閾値             | `shock_cp`・`shock_width_threshold` の根拠と、相手の逸脱とみなす条件が未定          | 対局試験後に決定（設定の `#327 仮`）            |
| 失敗分類（failure taxonomy）の判定   | FAST_LOSS 等の各分類の判定条件（対局ログのどの値を見るか）が未定                     | 対局記録の形式（#323 と対局ログ）が必要。分類器は未実装 |
| Maze resistance の固定 benchmark    | 迷宮の入口（#326）との対局数・持ち時間・固定条件が未定                              | 対局の実行が必要。本 Issue の作業では実行しない |
| #323 GUI 統合                       | 表示する時系列項目（think-time 推移・ComputeBank 推移）の出力形式が未定              | #323 の GUI 仕様待ち                          |

## 設計判断（退けた案）

- 候補の値を1手先の静的評価にする案: 退けました。相手の即時の取り返しを見ないため、3手先（相手の応手を含む）の最悪値を使います。
- 候補幅を駒交換の数で測る案: 退けました。仕様の「駒数ではなく候補の集合」に従い、次の自分の手番の候補集合の幅で測ります。
- 先読みキャッシュに全応手を入れる案: 退けました。予想は、相手が最も嫌がる応手（最小の値）1つだけにします。
- 即指しの判断に葉評価を使う案: 退けました。即指しは葉評価を使わず、保存した候補幅だけで判定します（節約の目的に合うため）。
- 候補幅の閾値（6）: 暫定値（#327 仮）。平手では駒得の差が出ない手が多く、候補幅が広くなるため、既定では即指しは使われません。閾値は実測後に定めます。

## 暫定値（#327 仮）

設定の数値はすべて暫定値で、各行に `#327 仮` を付けています（`TobiuoConfig`）。実測（対局試験）の後に変え、変えた時は設定の hash と ID も変わります。

## 関連

- [Issue #327 新幹線トビウオ](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/327)
- [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)
- [AIリーグ対局 Scheduler v1](LEAGUE_MATCH_SCHEDULER_V1.md)
- [名前なし手法単体AIの構築キュー](../development/PURE_TECHNIQUE_AI_QUEUE.md)
