# ヒトモドキ v1（対局履歴を読む公式 AI）

- 目的: 着手列を因果 Transformer で読み、現在盤面だけの AI と比べて履歴が実戦に寄与する場面を測れるようにします。Issue #315 の完了条件を、実装とテストで対応づけます。
- 状態: 実装は完了しています。ただし「学習が強さに効く」ことは示せていません（未達。後述の実測を参照）。明示 AVX2 カーネル、自分の対局の周回、合法手の方策は実装とテスト済みです。
- 最終確認日: 2026-12-18
- 関連: [Issue #315](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/315)、[賢者メリースライムの構成](../specifications/SAGE_COMPOSITION_V1.md)（#16）、[Preset の契約](PRESET_CONTRACT_V1.md)、[学習器の基盤](../training/LEARNING_CORE_V1.md)、[賢者メリースライムの強さの目標](../specifications/SAGE_STRENGTH_TARGET.md)

## 要約

ヒトモドキは、着手列（USI）を 1 手 1 トークンの系列として読む因果 Transformer で、次の手（方策）と局面の価値を返す公式 AI です。
比較の軸は 5 条件（現在盤面だけ、直近 8 手、全履歴、全履歴＋時間、全履歴＋評価）で、同じ大きさのモデルを同じ学習設定で比べます。
学習は自分の AI が参加した対局だけで行い、他 AI の棋譜は与えません。
実装は `tools/hitomodoki/`（対局記録・探索・League・診断・自己対局・測定）、明示 AVX2 カーネル `tools/hitomodoki/native/hitomodoki_simd.cpp`、局面ツール `native/hitomodoki_position_tool.cpp`、`tools/learning_core/sequence.py`（因果系列 Transformer、KV キャッシュ）にあります。テストは `tests/hitomodoki/hitomodoki_test.py`（31 件、`ctest -R hitomodoki_test`）です。

## 構成

```
対局記録（USI・盤面・時間・評価）
  -> usi_tokens（着手 ID 13689 種＋PAD・MASK・START）
  -> game_record（位置ごとの特徴量。非公開情報は入れない）
  -> train（A/B 5 条件、学習、自己教師あり事前学習）
  -> learning_core.sequence（因果 Transformer、窓つきの因果マスク、KV キャッシュ）
  -> search（SequenceSession、根の事前分布、不確かさ）
  -> expert_if（賢者メリースライムへの返却）
  -> native（AVX2 の gemv・注意・指数関数。実行時に検出し、無ければスカラー）
  -> selfplay（自分のモデルだけで対局を生成し、League の学習へ戻す）
  -> measure（事前学習、探索対局、SIMD の速度）
```

## 完了条件と実装の対応

| 完了条件（#315）                               | 実装                                                                                                                  | テスト                                                                                                                   |
| ---------------------------------------- | ------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------- |
| 公式AI manifest                            | `manifest.official_manifest`、`manifest.validate_manifest`                                                           | `test_manifest_and_separation`                                                                                        |
| sequence schema/tokenizer                | `usi_tokens`、`game_record.validate_record`、`encode_positions`                                                       | `UsiTokenTest`、`test_partial_history_fallback`                                                                        |
| Transformer baseline                     | `learning_core.sequence.CausalSequencePV`                                                                           | `test_each_condition_trains`                                                                                          |
| position-only A/B                        | `train.CONDITIONS`（`position_only`、`last_n`、`full`、`full_clock`、`full_trace`）、`cli.run_ab`                          | `test_position_only_ignores_history`                                                                                  |
| Policy/Value                             | 方策は 13689 着手の全 softmax、価値は tanh（`CausalSequencePV`）                                                                 | `test_training_reduces_loss`                                                                                          |
| long-context benchmark                   | `diagnostics.long_context_benchmark`、`cli.run_ab` の `long_context`                                                  | `test_latency_benchmarks_run`                                                                                         |
| causal/future leakage test               | `causal_mask`（窓つき）、`CausalSequencePV.forward`                                                                       | `test_no_future_token_leakage`                                                                                        |
| hidden-information leakage test          | `game_record.observation`、`encode_positions`（非公開情報を入れない）                                                            | `test_hidden_information_not_used`                                                                                    |
| partial-history fallback                 | `train.build_samples` の切り出し（履歴欠落の augmentation）、`truncate_record`                                                   | `test_partial_history_fallback`                                                                                       |
| incremental inference / cache            | `CausalSequencePV.step`、`search.SequenceSession`、`diagnostics.incremental_matches_full`                             | `test_kv_cache_matches_full`                                                                                          |
| search integration                       | `search.SequenceSession.fork`、`choose_move`、`root_prior`、`uncertainty`、`should_deepen`、`value_for_root`             | `test_fork_independent`、`test_legal_distribution_rules`、`test_choose_move_states`、`test_root_prior_and_side`          |
| search-inclusive latency benchmark       | `diagnostics.search_latency`（葉あたり、キャッシュと全再計算）                                                                       | `test_latency_benchmarks_run`                                                                                         |
| self-supervised pretraining experiment   | `train.pretrain_own`、`diagnostics.pretrain_experiment`                                                              | `test_pretrain_own_only`                                                                                              |
| history shuffle/truncation diagnostics   | `diagnostics.history_shuffle_test`、`diagnostics.truncation_curve`                                                   | `test_history_diagnostics`                                                                                            |
| AI Pool / League登録                       | `league.run_league_cycle`、`league.run_league_loop`、`manifest.participant_entry`、`train.save_checkpoint`、`cli` の登録出力 | `test_league_cycle_own_only`、`test_league_loop_and_rules`、`test_participant_registration`、`CliTest`                   |
| 賢者メリースライム Sequence Expert I/F            | `expert_if.SequenceExpertResponse`、`expert_if.make_expert_response`                                                 | `test_expert_response`                                                                                                |
| 汎用 Transformer/Game Sequence Preset との分離 | `manifest.generic_preset_manifest`（ID `game-sequence-transformer`）。学習器の `learning_core` はヒトモドキを参照しない                | `test_manifest_and_separation`                                                                                        |
| 明示 SIMD（推論のホットパス）                        | `native/hitomodoki_simd.cpp`（AVX2・FMA の gemv、注意の内積、指数関数の softmax、実行時検出とスカラー版）、`native.SimdStep`                     | `NativeTest.test_gemv_and_attention_match_torch`、`test_simd_step_matches_torch`、`measure.simd_step` と `simd_gemv` の速度 |
| 自分の対局だけで学習するリーグ                          | `selfplay.generate_games`（自モデルの方策で対局）、`selfplay.league_loop`、`league.run_league_cycle`                              | `test_selfplay_own_games`、`test_league_cycle_own_only`                                                                |
| 探索込みの対局（1 手先読み）                          | `selfplay.choose_search_move`、`selfplay.play_match`、局面の進行は `kadoka_hitomodoki_position`（`undo` を含む）                 | `NativeTest.test_position_tool_rules`、`measure.search_match`                                                          |

## 判断記録（1 行ずつ）

- 系列の単位: 1 手を 1 トークンにし、盤面の変化は位置の特徴量に入れる（精度を優先し、盤面と手を別トークンにする案は退けた。系列が 2 倍以上長くなり、全履歴の計算量が上がるため）。
- 方策の出力: 13689 着手の全 softmax にする（精度を優先。因数分解（移動元・先・成り）の出力は精度が落ちるため退けた）。
- 位置の特徴量: 盤面は記録の `board_codes`（局面の公開情報）から作る。自分の対局の生成では C++ の局面ツールで盤面を作る（Engine の履歴付き局面の取り込みは #217 に依存する）。
- 時間と評価: 条件の差として分けて入れる（全履歴だけの効果と、時間・評価の効果を別々に測るため）。
- 評価の出どころ: 自分の探索で得た値だけを使う（他 AI の評価を混ぜると、非公開の探索情報が入るため）。
- 事前学習: 因果モデルでは未来を見られないため、masked move は使わず、次の手の予測と結果の予測を使う（masked move は因果の条件に反するため退けた）。
- 事前学習の棋譜: 自分の対局だけを使う（全 AI の棋譜を与えない規則を、関数の中で強制するため）。
- 履歴欠落: 20% の確率で、ランダムな局面から始まる切り出しを学習に混ぜる（初期値、#315。履歴が無くても崩れないようにするため）。
- 明示的な SIMD: 実装する。推論のホットパス（行列ベクトル積、注意の内積、指数関数）を AVX2 と FMA の C++ 拡張にし、実行時に CPU を調べて無ければスカラー版へ戻す（torch 任せは D-51 の明示 SIMD の規則に反するため退けた）。
- 採用条件: 保留データで NLL が下がり、一致率が下がらない時だけ採用する（閾値 margin は 0 とし、実測で変えない。#315）。
- 自己対局の方策: 温度 1.0 で着手を選ぶ（探索の強さを上げる前の基準。温度を下げると棋譜が偏るため退けた）。
- 手数上限: 500（#315。SequenceSpec の max_len 512 から START を除いた最大）。160 では 180 局中 172 局が上限引き分けで、学習の信号が無かったため変えた。
- 方策の学習: 合法手の中の softmax で学習する（推論の探索も合法手だけを使うため。全 13689 着手の softmax は非合法手の確率を下げる仕事に学習を使うため退けた）。
- 周回の保留: 新しい対局の 5 局に 1 局を保留にし、学習には一度も使わない（過去の対局は毎周回の学習に入れる。前の周回の対局で学習だけを見ると過学習を見落とすため退けた）。
- GPU と CPU: `learning_core.device` を使い、GPU が無ければ CPU で動く。
- 注意の softmax: AVX2 の指数関数（相対誤差約 2e-7）。精度を優先し、torch の softmax を呼ぶ案は推論の経路を torch に戻すため退けた。

## 初期値（#315 で実測後に定める）

| 項目                            | 初期値        | 備考                                                                                                              |
| ----------------------------- | ---------- | --------------------------------------------------------------------------------------------------------------- |
| 埋め込み幅・層数・注意ヘッド数               | 64・2・4     | `SequenceSpec` の既定値（#315）                                                                                       |
| 直近 N 手                        | 8          | `train.LAST_N`（#315）                                                                                            |
| 履歴欠落の確率                       | 0.2        | `train.train` の `dropout_p`（#315）                                                                               |
| 保留の割合                         | 5 局に 1 局   | `league.HOLDOUT_EVERY`（#315）                                                                                    |
| 採用の NLL 改善の下限                 | 0.01 nat   | `league.ADOPT_MARGIN`（#315。事前に定めた閾値）                                                                            |
| 手数上限                          | 500        | `selfplay.MAX_PLY`。SequenceSpec の max_len 512 から START を除いた最大（#315）。160 では 180 局中 172 局が上限引き分けで、学習の信号が無かったため変えた |
| 方策の目標: 駒割り 1 点の重み β・詰みの点・温度 τ | 1.0・30・1.0 | `targets.BETA`・`MATE_BONUS`・`TAU`（#315）                                                                         |
| 評価の重み・温度                      | 0.5・200 cp | `search.root_prior`（#315）                                                                                       |
| 不確かさの閾値                       | 0.8        | `search.should_deepen`（#315）                                                                                    |
| 文脈付き候補の件数                     | 5          | `expert_if.TOP_CANDIDATES`（#315）                                                                                |

## 方策の目標の作り直し（#315）

- 原因の切り分け: 旧い周回では、目標がランダムに近い対局の着手（one-hot）だった。合法手の上の保留 NLL は一様（約 3.7）から改善せず、バッチ 4・4 エポックの対照でも改善しなかった。目標に好みの情報が無いため、学習は一様分布を超えられなかった。
- 採用: 方策の目標を、合法手ごとの 1 手先読みの結果（`log 確率 + β × 駒割りの増減 + 詰みの点`、温度 τ の softmax）にする。対局の着手もこの分布からサンプルする（`targets.search_policy`）。駒割りと終局は局面ツールの盤から求め、他 AI の棋譜は使わない。
- 退けた案: (a) 価値の目標だけを駒割りから作る案は、今の探索（方策の目標）に効かないため退けた。(b) 他 AI の棋譜の教師は、全 AI の棋譜を与えない規則に反するため退けた。(c) 探索の価値を学習済みの価値ヘッドで使う案は、価値が学習されず（保留の価値の二乗誤差 0.40〜1.03）、役に立たないため退けた。
- 価値の目標は勝敗（対局の結果）のままにする。

## 判定の閾値（事前に定める、#315）

- 採用（周回ごと）: 保留の合法手 NLL が基より 0.01 nat 以上下がり、一致率（合法手）が下がらないこと。
- 学習が効いたか（方策だけ、同じ条件）: 最終の重み対 初期の重みを 40 局（色を交互、引き分けは 0.5）。得点率が 0.60 以上なら効いた、0.40 以下なら効いていない、その間は判定不能。
- 保留の対局（学習に一度も使わない新しい 40 局。最終の重みで作る）: 初期の重みと最終の重みの合法手 NLL を比べ、差が 0.01 nat 以上で、一致率が下がらなければ効いた。
- 探索込み（λ=1、最終の重み）対 初期の重みの方策だけ、20 局: 得点率 0.60 以上なら探索込みの強さが効いた。
- 「学習が強さに効いた」と書くのは、保留の判定と方策だけの対局の判定の両方が効いた時だけにする。

## 実測結果（自分の対局、CPU）

対局は、このモデル自身の方策だけで作りました（他 AI の棋譜は入れません）。GPU は使っていません（この環境は torch CPU 版のみ。GPU の実機確認は #315 の残件）。

### 周回の学習（`selfplay`、6 周回、1 周回 60 局、エポック 3）

| 周回  | 過去の局 | 新しい局（保留 12） | 基の重みの保留 NLL（合法手） | 学習後の保留 NLL（合法手） | 採否   |
| --- | ---- | ----------- | ---------------- | --------------- | ---- |
| 1   | 0    | 60          | 3.994            | 3.967           | keep |
| 2   | 60   | 60          | 3.677            | 3.689           | keep |
| 3   | 120  | 60          | 3.594            | 3.605           | keep |
| 4   | 180  | 60          | 3.665            | 3.679           | keep |
| 5   | 240  | 60          | 3.648            | 3.659           | keep |
| 6   | 300  | 60          | 3.594            | 3.607           | keep |

- 6 周回すべてで学習後が採用されず、保留の NLL は改善しませんでした。方策は合法手の中で一様に近く（一様は約 3.7）、学習の信号を取り出せていません。
- 一致率（合法手の中）は 3.7%〜9.4% で、周回ごとに上がっていません。
- 対照実験: 360 局で、バッチ 4・4 エポック（学習の更新を増やす）にすると、保留の NLL は 3.87 で、改善しませんでした（所要 30 分）。バッチの大きさは主因ではありません。
- 価値の二乗誤差は 0.40〜1.03 で、全部 0 と予測する場合（約 0.5）より悪いことがあります。価値の学習も信号を取れていません。

### 手数上限の切り分け

- 上限 160 では、180 局中 172 局が上限引き分けでした（原因は上限。ランダムに近い対局は 160 手で終わらない）。
- 上限 500 では、360 局中 221 局が勝敗で終わり、139 局が上限引き分けでした（平均 381 手）。最初の 180 局で学習したモデルによる上限 500 の試行 8 局では、4 局が 169〜383 手で終局しました。
- 上限は SequenceSpec の max_len 512 に合わせた値です（#315）。

### 探索込み対方策のみ（同じ重み、λ=1.0、20 局、色を交互にする）

- 結果: 探索側 2 勝・10 敗・8 引き分け（すべて 500 手の上限到達）、得点率 0.30、平均 389.8 手です。
- 探索（1 手先読み）は、今の価値の学習では役に立たず、方策だけより弱い結果でした。

### 旧い測定（上限 160、全着手の一致率。新しい指標で置き換え）

- 180 局の A/B（full: NLL 7.766、一致率 1.00%。position_only: NLL 7.781、一致率 0.55%）、事前学習（NLL 7.766 → 6.829）、SIMD の速度は、旧い指標で測ったものです。全着手の一致率は合法手の探索の強さを示さないため、判断には使いません。
- SIMD（AVX2）: gemv（13689×64）3.18 ms 対 torch 24.5 ms（最大誤差 3.8e-6）。1 手の推論 6.30 ms 対 torch 352 ms（最大誤差 7.2e-7）。

## 残件と依存

- 未達（#315）: 学習が強さに効くこと。自分の対局だけの周回では、保留の NLL も探索込みの強さも改善しませんでした。原因の候補は、ランダムに近い対局からは方策の目標がほとんど得られないこと、価値の信号が弱いこと、1 手先読みの価値が未学習であることです。次は、探索を使った方策の改善（方策目標の作り直し）と、長い周回が必要です。
- 盤面スナップショット（Engine の履歴付き局面）: #217 に依存します。現在は C++ の局面ツールで盤面を作ります。
- C++ ParticipantRegistry への取り込み: #16 に依存します。登録記録は Python 側で作ります（sha256 の ID）。
- メリースライム側の呼び出し: #16 に依存します。返却の形式は `expert_if` で定めました。
- GPU の実機確認: 未確認です。この環境には GPU が無く（torch は CPU 版）、CPU の結果だけで完了とはしません。GPU の環境で確認する作業は #315 に残します。
