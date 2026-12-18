# トレーニングセンターのライムちゃん v1

- 目的: 失敗から見立てを分類し、その弱点を再現・増幅する問題を作って学習し、克服を確かめる公式 AI「トレーニングセンターのライムちゃん」の処理と、共有 I/F の仕様を定めます。
- 状態: 実装済み（`tools/lime_chan/`、テスト付き）。Core（合法手・適用・終局判定・探索）と USI 対局（同一計算量の A/B）は接続済みです。学習の実体は未接続で、公式 AI としての Registry 登録と汎用 Preset（#302）も未接続です（後述「未接続の部分」）。
- 最終確認日: 2026-12-18

> **本ページは日本語正本（canonical document）です。** 内容の正は本ページとします。

## 要約

ライムちゃんは、対局や Benchmark で出た失敗を `FailureRecord` として保存し、根本原因の候補を求めます。次に、その弱点を合法手の近傍・対称変換・敗率の高い局面の探索で増幅し、学習バッチを通常局面と混ぜて学習します。学習後は、学習に使わなかった変種、League、古い失敗の回帰集合で確かめ、すべて通ったものだけを昇格させます。

- 失敗は、克服しても消さずに回帰集合（Hall of Fame）へ残します。
- 昇格は 5 つの集合（学習の難例、held-out の変種、未見の相手、通常の League、古い失敗の回帰）と、同一計算量の A/B で判定します。
- 学習の難例だけの改善は、成功とみなしません。
- 数値の閾値は、Issue #310 の設計から決めた仮の値です（後述「仮の値」）。同じ行に Issue 番号を書きます。
- 一般的な失敗駆動の手法（#302）は汎用 Preset として扱い、ライムちゃんはそれを組み合わせて使います。ライムちゃん自身は Preset として登録しません。

## 中核ループ

```
Play / Benchmark -> Failure（FailureRecord）-> 根本原因の候補（analysis）
  -> 弱点の増幅（generation: 近傍、対称変換、敗率探索、exploiter）
  -> 学習（curriculum の比率で、通常局面と混ぜる）
  -> 再テスト（loop: 失敗率）と League 勝率
  -> 克服? No: 次の周期で、より難しい問題へ / Yes: 回帰集合へ入れ、gate で昇格判定
```

1 周期は `loop.run_focused_cycle` が行います。学習、再テスト、League の測定は、呼び出し側が関数として渡します。

## 失敗の記録（FailureRecord）

`tools/lime_chan/schema.py` の `FailureRecord` が、Issue #310 の Dataset schema を満たします。

| 項目 | 内容 |
| --- | --- |
| failure_id / cluster_id | 失敗の ID と、クラスタの ID |
| game / ply / state | ゲーム名、手数、局面の文字列 |
| actual_move / result | 実際に指した手と結果 |
| stronger_alternatives / counterexample | より良い候補手と反例 |
| severity / confidence_at_failure / disagreement | 深刻度、失敗時の確信度、評価器の割れ具合（すべて 0 から 1） |
| root_cause_tags | 根本原因の候補の分類（1 つ以上） |
| source / source_model | 由来（self_play、league、benchmark、sage、generated、external）と、モデル・設定・checkpoint の識別子 |
| split | training、heldout、regression のいずれか |
| status | unresolved、resolved、reopened のいずれか |
| mutation_parent / difficulty / judge_id | 変種の親、難易度、判定元 |
| earliest_detectable_mistake | 最初に検出できた悪手の手数 |
| reproduction / provenance | 再現条件（予算、seed、版）と由来の記録 |

状態の遷移は `transition_status` で決めます。新規は unresolved、検査に通ると resolved、resolved の失敗が再び誤ると reopened です。

### 根本原因の分類

基本の分類は次の 12 個です（`BASE_TAXONOMY`）。ゲーム固有の分類は `allowed_tags` に渡して追加します。

tactical_oversight、horizon_search、evaluation_error、move_ordering_budget、opening_weakness、endgame_weakness、time_management、uncertainty_calibration、opponent_exploit、distribution_shift、representation、catastrophic_regression

## 根本原因の候補（analysis）

`root_cause_candidates` は、`FailureEvidence`（深い探索と浅い探索の手、評価器の手、確信度、評価の急落、持ち時間の割合、学習分布からの外れ、予算の使い切り、局面の段階、既知の癖）から、分類ごとのスコアと理由を求めます。下限（`root_cause_min_score`）以上の候補だけを、スコアの高い順に返します。候補が無いときは、理由つきの既定候補（evaluation_error、スコア 0）を返します。

- 単純に最終の敗着だけを責めません。`earliest_detectable_mistake` は、自分の評価の列から最初に大きな急落が起きた手数を返します。

## Hard-negative の採掘

`mine_hard_negatives` は、次の理由で局面を選び、優先度の高い順に並べます。

| 理由 | 優先度 | 条件 |
| --- | --- | --- |
| high_confidence_error | 4（最高） | 誤り、かつ確信度が高い |
| shallow_wrong_deep_right | 2 | 浅い探索は誤り、深い探索は正しい |
| expert_split | 2 | 評価器の割れ具合が閾値以上 |
| close_but_important | 2 | 最善手と次善手の評価差が小さい |
| similar_but_reversed | 2 | 見た目が似ているが正解が逆（呼び出し側が判定して渡す） |

優先度が同じなら、得点（重みの和と深刻度の和）、失敗 ID の順です。

## 敵対的な局面の生成（generation）

- **合法手による近傍** `legal_neighbors`: 合法手を整列し、上限を超えるときは seed で決まる部分集合を選びます。終局の局面と、合法手が無い局面からは作りません。親と同じ局面、既出の局面は捨てます。
- **対称変換** `symmetry_variants`: 変換名の順に適用し、合法でない局面、親と同じ局面は捨てます。先後反転の扱い（手番の視点を揃えるか）は呼び出し側が決めます。
- **敗率最大化の探索** `adversarial_search`: 種の局面も評価対象にし、各段で得点の高い beam 件だけを広げます。評価回数が予算に達したら止めます。予算が 0 なら評価しません。同じ入力なら同じ結果になります。
- **敵対度** `adversarial_score`: 後悔（上限で頭打ち）、不確実性、敗率の重み付き和で、0 から 1 の値にします。

### exploiter

`make_exploiters` は、未解決の失敗があるクラスタから、ライムちゃんを倒すことだけを目的にした一時的な相手の仕様（`ExploiterSpec`）を作ります。公式リーグへは入れません（`official_entry` は常に False）。寿命（周期の数）を過ぎた仕様は `is_expired` で使わないと判定します。

## 学習のカリキュラムと忘却防止

- **区分の比率**: general_replay、recent_failures、historical_hard、generated_adversarial、random_audit。`split_batch` は、バッチの件数を比率から整数で割り振ります（合計は必ずバッチの大きさに一致します）。
- **自動調整** `adjust_curriculum`: 成功率が上限以上なら難易度を 1 つ上げ、通常の再生から敵対例へ比率を移します。通常の再生の比率は下限（general_replay_min）を下回りません。成功率が下限以下なら、逆に動かします。
- **回帰集合** `RegressionSuite`: 克服した失敗を resolved で入れ、消しません（Hall of Fame）。再発すると reopened にして再発回数を増やします。`sampling_weights` は再発したものほど重く、克服済みのものも 0 にしません。
- **定期ベンチマーク** `benchmark_due`: 周期の倍数の周期で、全体のベンチマークを行います。

## 昇格の判定（gate）

`promotion_decision` は、次の全部を満たしたときだけ promote にします。

1. 5 つの集合（`GATE_SETS`）がすべて揃っている。足りなければ「判定不能」として不採用
2. どの集合も、基準より許容幅（regression_tolerance）を超えて悪化していない
3. held-out の変種で、最低の改善量（heldout_min_gain）以上に改善している（学習の難例だけの改善は成功にしない）
4. 同一計算量の A/B が採用になる（`same_compute_ab`）

`same_compute_ab` は、両方の計算量が一致し、対局数が最少（ab_min_games）以上で、得点率（勝ち + 引き分けの半分）が最低勝率（ab_min_win_rate）以上のとき採用です。

### 1 周期の採否（loop）

`run_focused_cycle` は、学習後の失敗率が下がらなければ採りません（克服できなかった）。League 勝率が 0.5 未満なら採りません（League を悪化させた改善は採用しない）。採用した周期だけ checkpoint を返します。証拠（`EvidenceEntry`）には、見立て、変更内容、失敗率の前後、League 勝率、採否と理由、使った計算量を残します。

## 評価指標（metrics）

| 指標 | 関数 | 判定できない場合 |
| --- | --- | --- |
| 再発率（低いほど良い） | `recurrence_rate` | 新しい失敗が無いと None |
| 高確信の誤り率 | `high_confidence_error_rate` | 高確信の標本が無いと None |
| 回復速度（小さいほど速い） | `recovery_speed` | 周期数の一覧が空だと None |
| 克服 1 件あたりの計算量 | `compute_per_fixed_weakness` | 克服が 0 件だと None |

「難問の正答率だけ上がった」は成功として扱いません。昇格の判定は、通常の League と held-out の両方を見ます。

## 版管理（versioning）

`CheckpointLedger` は、設定の識別子（正規化した JSON の sha256）、親の版、変更内容、要素ごとの ablation（要素を外したときの指標の差）を記録します。系譜は初版から指定版まで古い順に返します。

## 公式 AI manifest

`tools/lime_chan/manifest.py` の `build_manifest` が、manifest（`official/lime_chan/manifest.json`）の内容を作ります。ID は `lime_chan`、種別は `official_ai`、`registered_as_preset` は常に False です。`validate_manifest` が、ID・名前、汎用 Preset の参照（接頭辞 `preset.failure_driven.`）、5 つの昇格集合、変更履歴を検査します。

## Training Center の成果物の共有 I/F

`tools/lime_chan/exchange.py` が、次の 7 種類の成果物を定めます（`ARTIFACT_KINDS`）。hard_position_pack、failure_cluster、regression_test、adversarial_opponent、relabeled_candidate、difficulty_metadata、root_cause_metadata。

- 成果物は JSON Lines（1 行 1 件）で書き出し、読み込み時に検査します。壊れた行は行番号つきで拒否します。
- 消費側 AI は `ConsumerProfile` で、種類ごとの重み（0 から 1）、難易度の範囲、分類の条件を決めます。重みが 0 の種類や条件に合わない成果物は使いません。他の AI へ強制的に学習させることはしません。

## 賢者メリースライムとの連携（#16）

- 問い合わせ `SageExpertRequest`（局面と候補手）に対し、`answer_sage_request` は、類似度、既知の弱点の分類、反例、難しい局面の確信度、回帰の警告を `SageExpertResponse` で返します。類似度は呼び出し側が渡せます（省略時は局面の一致なら 1、違えば 0）。
- 賢者メリースライム自身の失敗は、`source` を `sage` にして `failure_from_sage` で取り込みます。取り込んだ記録は、ライムちゃんの Training Center で同じように扱えます。
- Expert の正本は、Issue #310 の本文に従い #16 とします。#443 との対応は未確定です（欠落リストの未確認項目）。

## 仮の値

既定値は `manifest.py` の `DEFAULT_SETTINGS` にまとめ、各行に Issue 番号を書いています。実測で調整します。

| 設定 | 既定値 | 意味 |
| --- | --- | --- |
| root_cause_min_score | 0.5 | 根本原因の候補の採用下限（#310） |
| high_confidence_threshold | 0.8 | 高確信の下限（#310） |
| close_margin_cp | 30 | 僅差とみなす評価差（#310） |
| disagreement_threshold | 0.5 | 評価器の割れ具合の下限（#310） |
| eval_drop_threshold_cp | 300 | 評価の急落の閾値（#310） |
| regret_cap_cp | 300 | 後悔の上限（#310） |
| adversarial_weights | 0.4 / 0.3 / 0.3 | 後悔、不確実性、敗率の重み（#310） |
| neighbor_limit | 8 | 1 回の近傍生成の上限（#310） |
| curriculum_mix | 0.4 / 0.2 / 0.15 / 0.15 / 0.1 | 学習バッチの区分の比率（#310） |
| general_replay_min | 0.3 | 通常の再生の比率の下限（#310） |
| difficulty_up_rate / difficulty_down_rate | 0.8 / 0.3 | 難易度を上げる・下げる成功率（#310） |
| ab_min_games / ab_min_win_rate | 200 / 0.55 | A/B の最少対局数と最低の得点率（#310） |
| heldout_min_gain / regression_tolerance | 0.02 / 0.01 | held-out の最低改善量と、悪化の許容幅（#310） |
| benchmark_period | 5 | 全体ベンチマークの周期（#310） |
| exploiter_lifetime_cycles / exploiter_max_count | 3 / 4 | exploiter の寿命と上限（#310） |
| SHALLOW_DEPTH / DEEP_DEPTH | 1 / 3 | 失敗の採掘と後悔の比較に使う探索の深さ（#310） |
| PROBE_NODES | 20000 | 1 回の探索のノード上限（#310） |
| CP_SCALE | 400 | 評価値を敗率に換算する尺度（センチポーン。#310） |
| MINE_PLIES | 12 | 採掘の局面を作る手数（#310） |
| SPLIT_TRAINING_END / SPLIT_HELDOUT_END | 0.7 / 0.85 | 親単位の split の境界（#310） |
| MATCH_MAX_PLIES / MATCH_OPENING_PLIES | 320 / 8 | 対局の手数上限と定跡の手数（#310） |

学習バッチの大きさ（64）、League の採用下限（0.5）、beam の幅（4）、難易度の上限（10）、比率の調整の量（0.05）も、Issue #310 の仮の値です（同じ行に Issue 番号を書いています）。

## 実接続（Core・League・測定）

Issue #310 の中核ループのうち、Core と USI 対局に接続した部分です。実装は `tools/lime_chan/core_adapter.py`、`tools/lime_chan/pipeline.py`、`tools/lime_chan/measure.py` と、C++ の `tools/lime_chan/core/lime_core_cli.cpp` です。

- **Core adapter**（`lime_core_cli`、CMake ターゲット。依存は kadoka_shogi_core と kadoka_shogi_alpha_beta）: 子プロセスとして 1 行 1 コマンドで動きます。語はタブで区切ります（SFEN が空白を含むため）。応答は 1 行で、`ERR` で始まれば失敗です。コマンドは `legal`、`apply`、`terminal`、`check`、`search` です。
- **変種の生成**（`generate_adversarial`）: 種は失敗の局面です。子は合法手の近傍（`legal_neighbors`、上限は neighbor_limit）と、左右反転（合法なものだけ）です。得点は `probe_adversarial` が求め、`adversarial_score` で合成します。後悔は深さ 3 と深さ 1 の評価値の差、不確実性は既定の評価関数と駒の価値だけの評価関数の差（後悔の上限で割る）、敗率は深さ 3 の評価値を換算した値です。
- **失敗の採掘**（`mine_failures`）: 乱数で作った局面で、深さ 1 と深さ 3 の最善手が割れた局面を `FailureRecord` にします。`actual_move` は深さ 1 の手、`stronger_alternatives` は深さ 3 の手です。`split` は失敗 ID の sha256 から決めるので、同じ親は同じ split になります（training 70%、heldout 15%、regression 15%）。
- **失敗率**（`failure_rate`）: 記録の局面で、設定の探索が `actual_move` を再び選ぶ割合です。
- **League A/B**（`run_match`、`ab_from_summary`）: `tools/usi_match/usi_match.py` を子プロセスで実行します。両エンジンに同じ `go nodes` を与え、同一計算量にします。候補は a、基準は b です。得点率は summary の `score` です。
- **5 集合の測定**（`measure.py`）: training_adversarial は training split の「1 − 失敗率」、heldout_mutation は heldout split の「1 − 失敗率」、old_regression は regression split の「1 − 失敗率」、normal_league は候補対基準の得点率、unseen_opponent は別の評価関数の相手に対する候補と基準の得点率です。値は高いほど良いものとして `promotion_decision` に渡します。
- **学習**（`train_not_connected`）: 学習の実体が無いので、必ず `PipelineError` を送出します。値を作って偽の結果を返しません。そのため focused cycle は実行されず、測定の `focused_cycle.status` は `not_connected` になります。

### 選んだ方と退けた案（D-52）

精度が高くなる方を選びました。各行は、選んだ方、退けた案、理由です。

| 判断 | 選んだ方 | 退けた案と理由 |
| --- | --- | --- |
| 後悔の求め方 | 深さ 3 と深さ 1 の評価値の差 | 最善手と次善手の差は MultiPV が無く求められない。乱数の探索は不安定 |
| 不確実性 | 評価関数を変えたときの評価値の差 | 同じ探索の乱数は、同じ入力なら同じ結果になるので割れを表さない |
| 対称変換 | 左右反転（合法なものだけ） | 先後反転は手番の視点を変えるので、比較の意味が変わる |
| 再テストの失敗 | 設定の探索が `actual_move` を再び選ぶこと | 正解の手は無いので、一致の基準が作れない |
| held-out の割り方 | 親（失敗 ID）の sha256 で split を決める | 変種の割り方は、変種が親を共有して漏れるため、親単位の方が漏れが少ない |
| 同一計算量 | 両エンジンに同じ `go nodes` | 時間指定は実行環境で揺れるため、比較が不安定 |
| 候補と基準 | 深さ 3（候補）対深さ 1（基準） | 学習の候補が無いので、同じ設定同士では差が出ない。探索の深さを変えた候補で、測定の経路だけを確かめる |
| 学習の接続 | 接続せず、必ず未接続の例外を送出 | `kadoka_training_smoke` は固定 CSV の線形回帰で将棋の局面を学習できない。代用すると偽の成果になる |

## 測定の注意

- 失敗の定義は基準（深さ 1）の最善手に依存します。そのため failure 系の 3 集合は、基準自身の失敗を候補が避けられるかを測るだけで、汎化の証拠になりません。
- held-out の変種は作っていません。split は親単位だけです。
- 200 局の A/B は、実測では行っていません（後述「実測」は 20 局）。

## 実測

本環境（CPU 4 コア、GPU なし）で、`tools/lime_chan/measure.py` を 1 回実行した結果です（開始局面は平手、乱数の局面 400、手数 12、1 手 20000 ノード、1 組 20 局、並列 4）。

- 採掘: 局面 400 から失敗 323 件（training 231、heldout 53、regression 39）。
- 集合の値（候補 深さ 3 ／ 基準 深さ 1。高いほど良い）: training_adversarial 1.0 対 0.0、heldout_mutation 1.0 対 0.0、old_regression 1.0 対 0.0。失敗の定義が基準の手に依るため、この 3 つは基準自身の失敗を避けられるかを示すだけです。normal_league 0.35 対 0.5、unseen_opponent 0.35 対 0.5（別の評価関数の深さ 2 の相手）。
- A/B（同一計算量、候補 a 対 基準 b）: 20 局で候補 2 勝、基準 8 勝、引き分け 10。判定保留（対局数が最少の 200 に満たない）。
- 昇格の判定: reject（normal_league と unseen_opponent が基準より悪化、A/B は判定不能）。
- focused cycle: not_connected（学習の実体が無い）。

この結果は、探索の深さを増やすだけでは同じ計算量の League で勝てないことを示します。学習が無い版の測定なので、ライムちゃんの改善の証拠ではありません。測定の経路（採掘、Core、usi_match、判定）が実際に動いたことの記録です。

## 未接続の部分（未達）

次の項目は、この版では接続していません。理由と、残りの作業を書きます。

- **学習（train）と focused cycle**: 未達です。学習に使える将棋モデルと GPU が、この環境にありません。`tools/reference_trainer/smoke` の `kadoka_training_smoke` は、固定の CSV（x1、x2、target）で線形回帰を回す煙試験で、将棋の局面を学習できません。残作業は、局面と教師（安全な手の評価）から学習する実体を用意し、`train_not_connected` の代わりに接続することです。
- **exploiter の学習**: 未達です。学習が無いので、`make_exploiters` が作る仕様は、学習されない一時的な相手の定義に留まります。
- **200 局の A/B**: 未達です。A/B の経路（usi_match）は接続済みですが、1 局が 320 手の持将棋になりやすく、200 局は本環境の時間内に終わりません。実測は 1 組 20 局です（後述「実測」）。判定は、対局数不足で判定保留になります。
- **Registry と固定条件の League 対局**: 未達です。公式 AI としての登録と、League への参加は行っていません（#16 の participant registry を使う接続が残っています）。
- **汎用 Preset（#302）**: 未達です。`preset.failure_driven.*` の参照先は未実装です。`manifest.py` の `GENERIC_PRESET_REFS` の行に #302 を書いた接続点として置いています。
- **held-out の変種**: 未達です。held-out は親単位の split だけで、変種は作っていません。
- **失敗の集合の偏り**: 失敗の定義は基準の最善手に依存するため、failure 系の集合は汎化の証拠になりません（「測定の注意」）。

## テスト観点

テストは `tests/lime_chan/` にあります（`python3 -m unittest discover -s tests/lime_chan -p "*_test.py"`）。`core_pipeline_test.py` は、テストの開始時に lime_core_cli と kadoka_usi_engine を cmake で作り、Core の合法手・適用・探索、左右反転、採掘、短い実対局を検査します。

- 失敗記録: 必須項目、範囲、未知の分類、辞書との往復、状態遷移
- 版管理と manifest: 設定の識別子、系譜、ablation、Preset との分離、manifest ファイルと組み立て関数の一致
- 根本原因と hard-negative: 規則ごとの候補、同点の順、候補が無い場合の既定、優先度
- 生成: 終局・手詰め・上限・重複・seed の決定性、対称変換の合法性、予算 0 と空の種、得点の範囲、exploiter の寿命
- 学習と昇格: 比率の合計、通常の再生の下限、回帰の再発と回復、5 集合の判定不能、held-out の改善、A/B の計算量と引き分け、周期の採否

## 関連

- [AI 構築キューと並列担当の手順](../development/AI_BUILD_QUEUE.md)
- [欠落リスト: トレーニングセンターのライムちゃん](../development/gap_lists/lime-chan.md)
- [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)
- [悪手ラベル生成器 v1](../training/BAD_MOVE_LABEL_GENERATOR_V1.md)
