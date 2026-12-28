# 鳴（Promotion 特化の公式AI）v1

- 目的: 鳴の成り評価（PromotionUtility と各項）を盤面から作り、固定条件で着手を決める入口と Registry 登録の設計を定めます。
- 状態: v1 実装中（評価層、Core 接続、成りの波の合成、数え上げ、妨害の応手、タグの事実、Pure 参照の登録まで実装済み。残りは「完了条件と未実装の依存」の表に依存先を明記）
- 最終確認日: 2026-12-28
- 関連: [Issue #357](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/357)（親 #205）、[Core 盤面と合法手](../../engine/include/kadoka/movegen.hpp)、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)

## 要約

鳴は、成りと敵陣侵入を通常の勝敗評価とは別の戦略目標として扱う公式AIです。この文書は、その評価式（PromotionUtility と各項）、盤面から特徴量を作る adapter（Core 接続）、固定条件の着手決定の入口、Registry への登録を定めます。

純粋な評価式は `tools/mei_promotion`（stdlib のみ）にあり、盤面に依存する特徴量は `core_adapter`（Core へ依存）にあります。着手決定は `mei_decision` に置きます。GUI（#323）、リーグの対局ループへの接続、学習による確率の推定などは後続単位です。

## 範囲と対象外

- 対象: 成り候補の区分（任意・強制）、PromotionDelta、Corridor、Potential、Pressure、効用の各項、成り/不成の比較、固定条件の着手決定、Registry 登録。
- 対象外: GUI（#323）、リーグ対局ループ（headless_match）への組み込み、学習による確率の推定、Anti-Promotion exploiter の学習、データセットのタグ付けの実行。これらは「完了条件と後続単位」の表に理由つきで残します。
- 既存の既定値（LIGHT・STANDARD・OBSESSED のプリセット）は変えません。

## 構成

| ファイル                                                       | 役割                                                 | 依存                                                                   |
| ---------------------------------------------------------- | -------------------------------------------------- | -------------------------------------------------------------------- |
| `tools/mei_promotion/include/kadoka/mei/mei_promotion.hpp` | 評価式・プリセット・タグ・identity metrics の公開宣言                | 標準ライブラリ                                                              |
| `tools/mei_promotion/src/mei_promotion.cpp`                | 上の宣言の実装                                            | 標準ライブラリ                                                              |
| `tools/mei_promotion/include/kadoka/mei/core_adapter.hpp`  | Core 盤面から特徴量を作る宣言（成り候補・PromotionDelta・侵入路・圧力・効用の項） | `kadoka_shogi_core`                                                  |
| `tools/mei_promotion/src/core_adapter.cpp`                 | 上の実装                                               | `kadoka_shogi_core`                                                  |
| `tools/mei_promotion/include/kadoka/mei/mei_decision.hpp`  | 固定条件の着手決定 `decide_fixed` と Registry 登録             | 上の2つ、`kadoka_shogi_best_manifest`、`kadoka_shogi_dataset_transformer` |
| `tools/mei_promotion/src/mei_decision.cpp`                 | 上の実装                                               | 同上                                                                   |
| `tests/mei_promotion_test.cpp`                             | 純粋評価層の検査                                           | `kadoka_shogi_mei_promotion`                                         |
| `tests/mei_core_test.cpp`                                  | Core 接続・着手決定・Registry の検査                          | `kadoka_shogi_mei_core`                                              |

CMake は `CMakeLists.txt` の末尾に `kadoka_shogi_mei_core` と `mei_core_test` を追記しました。依存規則（engine は tools に依存しない）は、`kadoka_rule_checker` の検査に従います。

## 成りの区分（Core の規則に従う）

成りの区分は Core の擬似合法手生成の規則から決まります（`engine/src/movegen.cpp` の `add_board_move`）。成らない手は、強制成りの場合は生成されず、成れる場合は成る手と成らない手の両方が生成されます。

| 区分        | 条件                         | 扱い                           |
| --------- | -------------------------- | ---------------------------- |
| None      | 成れない、または成れる段に関係しない         | 候補にしない（成らない手だけ）              |
| Optional  | 成る手と成らない手が両方とも合法           | 鳴が選ぶ。`choose_promotion` で決める |
| Mandatory | 成る手だけが合法（強制成り、または成らない手が違法） | 成る。任意の判断の母数に入れない             |

手順:

1. `promotion_candidates` は、合法手のうち成る手ごとに、同じ移動元と移動先の成らない合法手の有無で Optional か Mandatory を決めます。
1. `decide_fixed` は、候補の組を1単位として評価し、`choose_promotion` で成るかを決めます。
1. `record_choice` は、任意の判断（Optional）だけを identity metrics の母数に入れます。

## 特徴量の作り方（Core 接続）

盤面の値は、Core の `generate_pseudo_legal_moves`・`generate_legal_moves`・`after_move`・`is_square_attacked` から作ります。手番を移動した駒の視点へ戻すために、SFEN の手番を書き換えて読み直します（`after_move_for_mover`）。

### PromotionDelta（`promotion_delta_features`）

成る前の移動先（移動先 to を除く）と、成った後の移動先を比べます。

| 入力                   | 作り方                                                     |
| -------------------- | ------------------------------------------------------- |
| mobility_gain        | 成った後に増えた移動先の数                                           |
| lost_native_movement | 成る前にあって成った後に無い移動先の数（銀の斜め後ろなど）                           |
| control_gain         | 成った後の移動先の数から成る前の数を引いた値                                  |
| tactical_gain        | 成った後に新しく取れる敵駒の数（#357 後続: 両取り・詰めの評価）                     |
| king_pressure_gain   | 敵玉の周囲（縦横斜めの1マス）に入る移動先の増分                                |
| survival_gain        | 成駒の移動先が敵の利きに入らなければ 1、敵の利きがあり味方の利きで守られていれば 0、どちらも無ければ -1 |

### Corridor（`promotion_corridor_features`）

動く駒だけが動く手順を、幅優先で horizon 手まで広げます。到達したマスごとに次を数えます。

| 項目                         | 意味                              |
| -------------------------- | ------------------------------- |
| reachable_squares          | 到達したマス数（起点を除く）                  |
| zone_squares               | 敵陣（成れる段）へ到達したマス数                |
| safe_entry_points          | 敵陣へ到達し、敵の利きに入らないマス数             |
| forced_promotion_squares   | 強制成りになるマス数（成らない手が無い移動先）         |
| defended_squares           | 味方の利きで支えられるマス数（動く駒自身の利きを除いて数える） |
| sacrifice_required_squares | 敵の守りがある敵駒のマス数（取るには犠牲が要る）        |
| blocked_squares            | 敵陣にある自駒の数（侵入路を塞ぐ）               |

補足: 玉は取れない手として探索から外します。起点は到達数に含めません。他の駒の遮りは、ここでは考えません（#357 後続: 他の駒を含む経路探索）。

### Potential（`promotion_potential_probability`）

侵入路に安全な侵入点が1つでもあれば 1、無ければ 0 とします。確率の推定ではなく決定的な指標です。確率の学習による推定は後続単位（#357）です。

成らない手の Potential は、成らずに移動した後の駒の位置から測ります（`plain_move_utility_terms`）。成れない駒と打ち駒は 0 です。

### Pressure（`promotion_pressure_features`）

| 項目                    | 作り方                          |
| --------------------- | ---------------------------- |
| threat_credibility    | 安全な侵入点の数を敵陣のマス数で割った値         |
| opponent_defense_cost | 成った後に味方の利きが入る敵陣のマス数          |
| territory_gain        | 成った前後で味方の利きが入る敵陣のマス数の増分（0以上） |
| alternative_threats   | 局面の他の成り候補の数                  |

### PromotionWave（`promotion_wave_features`）

成り候補の駒を複数まとめて敵陣へ送る「成りの波」の入力を作ります。侵入路（Corridor）と同じ1手ずつの到達探索を、候補駒ごとに地平線 `potential_horizon` まで行います（探索は `corridor_reach` に切り出して共有します）。

| 入力                | 作り方                                                        |
| ----------------- | ---------------------------------------------------------- |
| viable_candidates | 移動元の重複を除いた候補駒のうち、安全な侵入点が1つ以上ある駒の数                          |
| corridor_overlap  | 2駒以上の候補駒が届く敵陣のマスの数                                         |
| defender_overload | `corridor_overlap` のマスのうち、敵の利きがあるマスの数（守備駒が複数の侵入に応じる必要がある）  |
| chain_synergy     | `corridor_overlap` を `viable_candidates` で割った比（候補駒が無ければ 0） |

補足:

- 成りの区分（任意・強制）は問いません。成りの波は局面の機会を見るため、identity metrics の母数には使いません。
- `chain_synergy` の式は本文書で定めた比です。学習による置き換えと、効用の項への組み込みは未実装です（表の「未実装」を参照）。
- 効用（PromotionUtility）への組み込みは `decide_fixed` が行います。合成規則は次の節にあります。

### 成りの波の合成規則（`promotion_wave_gain`）

着手ごとに、指す前と指した後（指した側の視点）の波を比べ、増えた分だけを効用へ足します。

```
size = viable_candidates + (corridor_overlap + defender_overload + chain_synergy) / 27
wave = wave_weight * max(0, size(後) - size(前))
```

| 案          | 内容                       | 判定                                     |
| ---------- | ------------------------ | -------------------------------------- |
| 増分のみ（0以上）  | 波を作る手だけを加点する             | 採用。成ると候補駒が1つ減るため、減少を罰にしないことで成りを不利にしません |
| 着手後の波の絶対値  | 後の波をそのまま足す               | 退けました。成る手ほど波が小さくなり、成りを避けます             |
| 指す前の波を足す   | 局面の波を全手に足す               | 退けました。全手で同じ値になり、順位が変わりません              |
| マス数を正規化しない | `promotion_wave` をそのまま使う | 退けました。重なりのマス数が数十になり、成駒の価値（1〜3.5）を圧倒します |

27 は敵陣のマス数（9筋×3段）です。`wave_weight` と正規化の値は仮の値です（#357: 対局で調整します。対局の接続は #208）。

波の候補駒は、Core の擬似合法手から作る `promotable_pieces` を使います。指した後の局面を指した側の視点で読むと、相手玉が取れる形があり、合法手生成が使えないためです。`wave_weight` が 0 の設定（Pure 参照）では、波の計算を省きます。

### 成駒・侵入・連鎖の数え上げ（`promotion_census`）

| 項目                   | 作り方                  |
| -------------------- | -------------------- |
| promoted_pieces      | 指定した側の盤上の成駒の数        |
| zone_pieces          | 敵陣にいる駒の数（玉を含む）       |
| promoted_zone_pieces | 敵陣にいる成駒の数            |
| support_links        | 成駒が別の成駒を支える組の数（向きあり） |
| longest_chain        | 支えでつながる成駒の最大の塊       |

支えは、支えられる駒を相手の色に置き換えた局面で、Core の擬似合法手がそこへ届くかで調べます。利きの規則を重複して書かないためです。敵陣にいる成駒の枚数だけを鎖とする案は、離れた成駒も鎖になるため退けました。`record_census` は、1手ごとに侵入の有無と2枚以上の鎖の有無を identity metrics へ加えます。

成り回数だけを稼ぐ循環の検出（Issue の設計深化案）は、対局の手順の履歴が要るため未実装です（依存: Game Adapter #208）。

### Anti-Promotion exploiter（`choose_anti_promotion_move`）

妨げる側の合法手ごとに特徴を作り、`select_anti_promotion_reply` で最も点が高い手を選びます。点が 0 なら手を返さず、呼び出し側が通常の手を選びます。

| 特徴                        | 判定                           |
| ------------------------- | ---------------------------- |
| blockade                  | 成り先へ、成る側の利きが無い形で駒を置く         |
| interception              | 成り先へ、成る側の利きがある形で駒を置く（捨て駒の受け） |
| exchange_before_promotion | 次に成れる駒を取る                    |
| traps_promoted_piece      | 新たに利きを受けた成駒の移動先が、すべて利きの中にある  |
| king_counterattack        | 王手をかける                       |
| closes_corridor           | 残った成れる駒の安全な侵入点が減る            |

判定は1手だけです。数手の読みで妨害を選ぶ案は、探索器（#210）が要るため退けました。

### データセットのタグの事実（`promotion_tag_facts`）

指す前の局面と指した手から `TagFacts` を作り、`classify_dataset_tags` へ渡します。敵陣の外（打ちを含む）から敵陣へ入る手は、利きを受けなければ成功、利きを受けて支えが無ければ失敗です。成る手は、相手がその駒を合法に取れれば即時の取り返し、取れなければ生存です。`anti_promotion_response` は王手だけの場合を含めません。学習データの書き出しは Game Adapter（#208）が要ります。

### 効用の各項（`promotion_utility_terms`）

成る手は次の項を入れます。

| 項                    | 作り方                                                 |
| -------------------- | --------------------------------------------------- |
| realized             | `realized_promotion_value`（成駒の種類）                   |
| activity             | 移動先の機動力・敵陣の利き・玉への圧力・捕獲・味方との連結から `promoted_activity` |
| survival_probability | 敵の利きに入らなければ 1、入れば 0（決定的な指標）                         |
| trap_risk            | 敵の利きに入り味方の利きが無ければ 1                                 |
| chain                | 成駒の移動先に他の成り候補の移動先が入る数を `promotion_chain` へ入れる（近似）   |
| overextension        | 成駒が動けなければ 1 を `promotion_overextension` へ入れる        |

成らない手は、成り機会（Potential）の項だけを入れます。

## 着手決定（`decide_fixed`）

入力は、局面・`MeiDecisionRequest`（version・preference・seed・candidate_budget・取消関数・WinValue 関数・危険関数）です。出力は `MeiDecision`（着手・停止理由・version・trace・identity の集計）です。

| 手順  | 内容                                                    |
| --- | ----------------------------------------------------- |
| 1   | preference、評価関数、予算（1以上）を検査する。不正なら invalid_argument    |
| 2   | 終局の局面（`adjudicate_terminal_position`）なら Terminal で止める |
| 3   | 合法手が無ければ NoCandidates で止める                            |
| 4   | 合法手を、成り候補の組と単独の手の単位に分ける                               |
| 5   | 単位の順を seed から決める（同じ入力なら同じ順）                           |
| 6   | 取消を確かめ、予算を超えるまで単位を評価する。停止理由を記録する                      |
| 7   | 成り候補は `choose_promotion` で成るかを決め、その手の MeiValue を使う    |
| 8   | 値が最大の単位を選ぶ。同点は先に評価した単位を残す                             |

MeiValue は `mei_value(WinValue, PromotionUtility, CatastrophicRisk, preference)` です。WinValue と CatastrophicRisk は呼び出し側（リーグの評価器）が注入します。鳴は成りの項だけを加えます。

停止理由:

| 値               | 意味                                   |
| --------------- | ------------------------------------ |
| Completed       | 全単位を評価した                             |
| Cancelled       | 取消要求で止めた。評価済みの最善の手を返す（評価が無ければ empty） |
| BudgetExhausted | 予算で止めた。評価済みの最善の手を返す                  |
| Terminal        | 終局の局面。着手は返さない                        |
| NoCandidates    | 合法手が無い。着手は返さない                       |

## Registry 登録（`register_mei_presets`）

LIGHT・STANDARD・OBSESSED の3つを `ParticipantRegistry` に登録します。

| 項目                       | 値                                             |
| ------------------------ | --------------------------------------------- |
| kind                     | classical（学習しない手法）                            |
| family                   | mei                                           |
| layer                    | raw                                           |
| model_id                 | `mei-` と preset 名（例: `mei-Standard`）          |
| model_version            | 呼び出し側が渡す version                              |
| search_config_hash       | preference の正規化文字列の SHA-256                   |
| orchestrator_config_hash | `mei:decide_fixed:v2` の SHA-256               |
| time_control_config_hash | `mei:candidate_budget_per_decision` の SHA-256 |

ID は `participant_id` で決まります。同じ version の再登録は、Registry の重複検査で拒否されます。

## 完了条件と未実装の依存

Issue #357 の完了条件ごとの状態です。「未実装（依存: ...）」は、その作業の前提となる依存先と、作業の内容を示します。

| 完了条件                                 | 状態                                  | 内容・依存                                                                                      |
| ------------------------------------ | ----------------------------------- | ------------------------------------------------------------------------------------------ |
| PromotionUtility                     | 達成                                  | `promotion_utility_terms` と既存の `promotion_utility` で作る                                     |
| piece-specific PromotionDelta        | 達成                                  | `promotion_delta_features`。tactical_gain は新規に取れる敵駒数の近似。両取り・詰めの評価は未実装（依存: 戦術評価 #357）        |
| PromotionPotential                   | 達成（指標）                              | 決定的な指標（0か1）。k手以内に成れる確率は探索器が要る（#210）                                                        |
| PromotionCorridor                    | 達成                                  | `promotion_corridor_features`。他の駒を含む経路探索は未実装（依存: 駒の遮りを含む経路探索 #357）                         |
| PromotionPressure                    | 達成                                  | `promotion_pressure_features`                                                              |
| PromotionSurvival                    | 達成（指標）                              | 生存を 1 か 0 の指標で入れる。k手の生存は探索器が要る（#210）                                                       |
| PromotedActivity                     | 達成                                  | 移動先の機動力・利き・玉への圧力・捕獲・連結から作る                                                                 |
| PromotionChain                       | 達成（近似）                              | 候補の移動先への支えの数と、`promotion_census` の鎖。将来の成りの期待値は探索器が要る（#210）                                 |
| PromotionWave                        | 達成                                  | `promotion_wave_features` と `promotion_wave_gain` を `decide_fixed` が合成する。重みの調整は対局が要る（#208） |
| promote/nonpromote comparison        | 達成                                  | `choose_promotion` を `decide_fixed` で使う                                                    |
| mandatory/optional rules integration | 達成                                  | Core の成り規則から区分を取る。強制成りは任意の母数に入れない                                                          |
| Anti-Promotion exploiter             | 達成（1手）                              | `choose_anti_promotion_move`。数手の読みは #210、学習相手としての対局接続は #208                                |
| identity presets                     | 達成（既存）                              | LIGHT・STANDARD・OBSESSED は変更しない                                                             |
| dataset tags                         | 達成（事実の作成）                           | `promotion_tag_facts`。学習データの書き出しは #208                                                     |
| Pure/Reference                       | 達成（登録）                              | `register_mei_pure_references` で5種を登録する。対局での評価は #208                                       |
| #323 visualization                   | 未実装（依存: GUI #323）                   | `decide_fixed` の trace と `build_detail_report` が接続点                                        |
| AI creation component                | 未実装（依存: Preset / Template の公開 #302） | `PromotionPreference` は再利用単位として既存                                                          |
| #16 specialist integration           | 未実装（依存: #16 の専門家としての利用）             | `decide_fixed` が接続点                                                                        |
| 固定条件の対局評価の入口                         | 達成（入口）                              | `decide_fixed`。対局ループへの接続と Identity Tax の測定は未実装（依存: Game Adapter #208）                      |
| WinValue の評価器                        | 未実装（依存: 強い探索器 #210）                 | 評価器は注入する設計                                                                                 |

## 検証

| コマンド                                                              | 結果                         |
| ----------------------------------------------------------------- | -------------------------- |
| `cmake -S <ソース> -B <build> -DBUILD_TESTING=ON`                    | 成功                         |
| `cmake --build <build> --target mei_core_test`                    | 成功（警告 0）                   |
| `<build>/mei_core_test`                                           | 終了コード 0（all checks passed） |
| `python3 tools/check_json_comments.py origin/main HEAD`           | 無効 0 件                     |
| `python3 tools/check_shortcuts.py --base origin/main --head HEAD` | 成功                         |
| `python3 tools/check_docs.py doc`                                 | 問題なし                       |
| `python3 tools/check_links.py doc/README.md`                      | 終了コード 0                    |

検査のテストケースは `tests/mei_core_test.cpp` にあります。銀の成りの移動先 (5,3) では、機動力の増分 4・失う利き 2・玉への増分 3 を手で数えた値と比べます。成りの波（`test_wave`）では、銀2枚の重なり（2）と、敵の歩による守備の過負荷（1）を、地平線を1手に固定して手で数えた値と比べます。数え上げ、波の増分、打ち歩の受け、タグの事実、Pure 参照の登録は、合成局面で確かめます。また、後手番・強制成り・取消・予算・終局・決定性・Registry の重複を検査します。

## 未解決の事項

- 確率（Potential・Survival）と連鎖の期待値は、探索器（#210）が要るため未実装です。
- WinValue の接続は探索器（#210）、リーグの対局ループ、Rating と Identity Tax の測定、波の重みの調整は Game Adapter（#208）が要ります。
- 波の合成は着手ごとに侵入路を探索します。打ち駒が多い局面の時間は未計測です。時間の上限は `candidate_budget` と取消で守ります。
- GUI（#323）と専門家としての利用（#16）は、この文書の範囲外です。
