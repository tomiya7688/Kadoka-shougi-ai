# 新幹線トビウオ（公式AI）v1

- 目的: 自分の次回以降の意思決定コストを下げる根手選択の公式AI「新幹線トビウオ」の v1 の設計と、実装済みの範囲・未実装の範囲を定めます（Issue #327）。
- 状態: 実装済み（v1）。#323 GUI への接続と迷宮の入口 #326 との対局は、各 Issue の実装待ちで未接続
- 最終確認日: 2026-12-31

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
5. 公式は、予想の進行（相手が最も嫌がる応手と自分の最良手）に沿って `future_horizon` 手番先まで読み、手番ごとの予測複雑さを `future_discount` で割り引いて足します（Future Compute Cost、`discounted_future_cost`）。対象は安全帯と深読み対象の根手です。予算内で全件を読めない時は、比較を公平にするため全件を次の手番だけの値で比べます。
6. 安全帯は `value(m) >= best - strength_tolerance_cp` の根手です。安全帯の中で予測複雑さが最小の手を選びます（`select_simplest_safe`）。同点は `seed` から決まる順で先の手です。

## 臨界局面と深読み（critical-position detector と ComputeBank）

- 臨界: 王手を受けている、最良と次善の差が `strength_tolerance_cp` 未満、または最良手の相手の応手で評価が `shock_cp` 以上下がる警報がある。
- 即指し（Fast Confidence）: 臨界ではなく、最良と次善の差が `fast_gap_cp` 以上。
- ComputeBank: 通常探索で節約した葉評価の数を貯めます。臨界局面では、残高から `reserve_floor`（時間予備の下限）を引いた分の一部（`critical_extra_budget` まで）を引き出し、上位 `refine_top_k` の根手を4手先まで読み直します。使わなかった分は戻します。
- 衝撃（Opponent Escape）: 先読みの予想と違う局面（相手が予想外の応手を指した）で、現局面の候補幅が `shock_width_threshold` 以上なら、残高の全量で深読みします。

## 先読みキャッシュ（prepared-line cache）

選んだ手について、予想した相手の応手（3手先の値が最小の応手）の後の局面の SFEN と、そこで指す自分の手、予測した候補幅を登録します。次の探索で同じ局面が来て、予測した候補幅が `shock_width_threshold` 未満なら、深読みせずに準備した手を指します（即指し、葉評価 0）。候補幅が広い局面では即指しに使いません。

## 時間切れ・中断・合法手

- 葉評価の予算または時間制限が切れたら、読み切れた根手の中から選びます。1手も読み切れなければ、現局面の準備した手（候補幅が広く即指ししなかった手）、無ければ合法手の先頭を返します（安全な fallback）。
- 合法手・終局・千日手は Core（`generate_legal_moves`・`is_in_check`・`after_move`）のみを使います。履歴は使いません（千日手の裁定は Core に任せます）。

## 版（variant）と Registry

| 版                                          | Registry ID                          | 内容                                          |
| ------------------------------------------- | ------------------------------------ | ------------------------------------------- |
| 公式                                        | `shinkansen_tobiuo`                  | 予測式・ComputeBank・臨界深読み・先読みキャッシュを使う          |
| Pure（自己複雑さ最小化）                    | `pure_self_complexity_minimizer_v1`  | 安全帯の中で候補幅だけを最小化する基準個体                    |
| Pure（決定圧縮の選択）                      | `pure_decision_compression_selector_v1` | 候補幅から候補差を引いた値を最小化する基準個体                 |
| Pure（計算量保存の探索）                    | `pure_compute_conserving_search_v1`  | 候補幅と合法手数の割引和を最小化する基準個体。深読みしない    |

個体は `ParticipantRegistry` に `classical`・層 `raw` で登録します。ID は版と設定の SHA-256 から作るため、設定を変えると別の ID になります。公式 manifest の最小要素（名前・ID・版・Issue）は `official_manifest()` が返します。リーグ対局は `run_shinkansen_tobiuo_league()` が `ai_league` の計画に従って行います。

## 学習（Self Complexity Predictor）

`make_teacher_sample` は、候補手の後の相手の全応手について自分の手番を αβ 探索し、ノード数の平均を教師値にします（counterfactual relabel）。`fit_self_complexity_weights` は公式の線形式へ最小二乗で重みを当てはめ、`mean_prediction_error` が誤差を返します。学習した重みは `TobiuoConfig` に入るため、設定の hash と ID が変わります。大量の教師データの生成と学習済みの重みの配布は行っていません。既定の重みは暫定値（#327 仮）のままです。

## 計測と失敗分類

`run_shinkansen_tobiuo_league` は局ごとにトビウオの状態を初期化し（`new_game`）、両側の消費（`ThinkSample`）とトビウオの判断（`MoveTrace`）を記録します。`summarize_self_compute` が思考時間・ノード数・即指し率・残高・臨界の投資・時間超過を集計します。`tobiuo_timeline_tsv` は時系列を TSV にします。

`classify_tobiuo_failures` の条件は次のとおりです（閾値は #327 仮）。

| 類型                    | 条件                                                             |
| ----------------------- | ---------------------------------------------------------------- |
| FAST_LOSS               | 負けで、使ったノード数が基準予算の合計の半分未満                 |
| FALSE_SIMPLE            | 即指しか大差の手の後、次の探索の値が `shock_cp` を超えて下がる   |
| FUTURE_COMPLEXITY_BOMB  | 候補幅が閾値未満の後で、次の探索の候補幅が閾値以上になる         |
| OVER_SIMPLIFICATION     | 負けで、最良値より許容幅の半分以上低い手を選んでいた             |
| CLOCK_HOARDING          | 負けで、終局時の残高が 1 手分の基準予算を超える                  |
| BANK_UNUSED             | 臨界局面で引き出せる残高があるのに引き出さない                   |
| BAD_INVESTMENT          | 大差の明確な局面へ残高を投入した                                 |
| MAZE_CAPTURED           | 勝てず、衝撃が 2 回以上                                          |
| CACHE_TRAP              | 負けで、即指しの次の手が衝撃                                     |
| DRAW_SIMPLIFICATION     | 引き分けで、勝勢の値の手があった                                 |
| ENGINE_SPECIFIC_OVERFIT | 自分の候補幅は狭いが、別の探索設定で測った候補幅は閾値以上       |

## 未接続の口

- #323（League GUI）: `tobiuo_timeline_tsv` と `LeagueRun` が GUI へ渡すデータです。画面への表示と固定比較の一覧は、#323 の GUI ができてから接続します。
- #326（迷宮の入口）: `LeagueEntrant` に迷宮の Engine を渡すと、同じ形式で相手側の消費と自分の残高・衝撃を記録できます。固定 benchmark の実行は #326 の Engine ができてから行います。

## 完了条件の達成状況（Issue #327）

| 完了条件                          | 状態 | 内容                                                                  |
| --------------------------------- | ---- | --------------------------------------------------------------------- |
| 公式AI manifest「新幹線トビウオ」 | 達成 | `official_manifest()`                                                 |
| SelfComplexity 定義               | 達成 | `SelfComplexityFeatures` と `predict_self_complexity`                 |
| Decision Compression              | 達成 | 次の自分の手番の候補幅・候補差・合法手数                              |
| Future Compute Cost               | 達成 | `future_horizon` 手番先までの割引和                                   |
| Strength Constraint               | 達成 | `select_simplest_safe`                                                |
| Self Complexity Predictor         | 達成 | 線形の予測器・教師標本の作成・当てはめ                                |
| Fast Confidence                   | 達成 | `is_fast_confident`                                                   |
| prepared-line cache               | 達成 | `PreparedLineCache`                                                   |
| ComputeBank time manager          | 達成 | `ComputeBank`                                                         |
| critical-position detector        | 達成 | `is_critical_position` と衝撃の判定                                   |
| Maze resistance                   | 達成 | 逸脱の検出・深読み・準備手の fallback・予備の下限（対局測定は #326） |
| failure taxonomy                  | 達成 | `classify_tobiuo_failures`                                            |
| AI Pool / League 登録             | 達成 | `register_shinkansen_tobiuo_participant` とリーグハーネス             |
| #323 integration                  | 残り | データの出力まで実装。GUI への接続は #323 待ち                        |
| Pure / Reference variants         | 達成 | 3版                                                                   |

## 設計判断（退けた案）

- 候補の値を1手先の静的評価にする案: 退けました。相手の即時の取り返しを見ないため、3手先（相手の応手を含む）の最悪値を使います。
- 候補幅を駒交換の数で測る案: 退けました。仕様の「駒数ではなく候補の集合」に従い、次の自分の手番の候補集合の幅で測ります。
- 予測器を外部の学習基盤（NN）で作る案: 退けました。重い推論は節約の目的に反し、線形式なら依存を増やさず学習できます。
- 数手番先を全根手で読む案: 退けました。予算を使い切るため、安全帯と深読み対象に限ります。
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
