# ヒトモドキ v1（対局履歴を読む公式 AI）

- 目的: 着手列を因果 Transformer で読み、現在盤面だけの AI と比べて履歴が実戦に寄与する場面を測れるようにします。Issue #315 の完了条件を、実装とテストで対応づけます。
- 状態: 実装済み（v1）。自分の対局の生成、A/B・長文脈・事前学習の実測、明示 AVX2 カーネルまで実施済みです。探索込みの強さは測定が決着しなかったため未達です（後述）。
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
- GPU と CPU: `learning_core.device` を使い、GPU が無ければ CPU で動く。
- 注意の softmax: AVX2 の指数関数（相対誤差約 2e-7）。精度を優先し、torch の softmax を呼ぶ案は推論の経路を torch に戻すため退けた。

## 初期値（#315 で実測後に定める）

| 項目              | 初期値        | 備考                                |
| --------------- | ---------- | --------------------------------- |
| 埋め込み幅・層数・注意ヘッド数 | 64・2・4     | `SequenceSpec` の既定値（#315）         |
| 直近 N 手          | 8          | `train.LAST_N`（#315）              |
| 履歴欠落の確率         | 0.2        | `train.train` の `dropout_p`（#315） |
| 保留の割合           | 5 局に 1 局   | `league.HOLDOUT_EVERY`（#315）      |
| 採用の NLL 改善の下限   | 0.0        | `league.ADOPT_MARGIN`（#315）       |
| 評価の重み・温度        | 0.5・200 cp | `search.root_prior`（#315）         |
| 不確かさの閾値         | 0.8        | `search.should_deepen`（#315）      |
| 文脈付き候補の件数       | 5          | `expert_if.TOP_CANDIDATES`（#315）  |

## 実測結果（自分の対局、CPU）

対局は `python3 -m hitomodoki.selfplay --cycles 3 --games-per-cycle 60 --epochs 2 --device cpu` で、このモデル自身の方策だけで生成しました（他 AI の棋譜は入れません）。3 周で 180 局、上限 160 手です。測定は `python3 -m hitomodoki.cli --games games.jsonl --self-id hitomodoki --epochs 2 --device cpu --checkpoint-dir ...` と `python3 -m hitomodoki.measure --checkpoint full.pt --match-games 20 --lam 1.0` です。

| 条件（保留 36 局・5594 局面） | NLL    | 一致率（top1） | 価値の MSE |
| ------------------- | ------ | --------- | ------- |
| position_only       | 7.7805 | 0.55%     | 0.0580  |
| last_n（直近 8 手）      | 7.7712 | 1.11%     | 0.0568  |
| full（全履歴）           | 7.7662 | 1.00%     | 0.0568  |
| full_clock（全履歴＋時間）  | 7.7627 | 1.07%     | 0.0568  |
| full_trace（全履歴＋評価）  | 7.7662 | 1.00%     | 0.0568  |

- 注記: 自分の対局には探索の評価（`eval_cp`）が無いため、full_trace は full と同じ入力になり、差は 0 です。評価の効果は、探索込みの棋譜を増やした後に測ります（#315）。
- 履歴の入れ替え（history shuffle）: full の NLL は 7.7662 → 7.7767、一致率は 1.00% → 0.80% です。履歴の順序に依存しています。
- 長い文脈（長さ 2・4・8・16 手）: 一致率は 0.00%・0.69%・0.35%・0.35%、1 回の順伝播は 597・801・876・1983 ms です（CPU の torch 経路）。
- 事前学習の効果（自分の対局だけで次の手を予測）: NLL 7.7662 → 6.8290、一致率 1.00% → 1.16%、価値の MSE 0.0568 → 0.0575（わずかに悪化）です。
- 探索込みの強さ（1 手先読み、λ=1.0 対 方策だけ）: 20 局すべて引き分け（上限 160 手）で、勝率は 0.5 でした。方策がほぼ無作為（一致率約 1%）のため、対局が決着しません。強さの差は判定できず、未達です。
- SIMD の速度（AVX2、この環境）: 行列ベクトル積（13689×64）は 3.18 ms（torch 24.5 ms）、最大誤差 3.8e-6 です。1 手の推論は 6.30 ms（torch 352 ms）、最大誤差 7.2e-7 です。

## 残件と依存

- 探索込みの強さ: 未達です。方策が弱く、20 局が上限まで引き分けになったため、対局の数と手数の上限を増やして再測定する必要があります（#315 の作業として残します）。
- 盤面スナップショット（Engine の履歴付き局面）: #217 に依存します。現在は C++ の局面ツールで盤面を作ります。
- C++ ParticipantRegistry への取り込み: #16 に依存します。登録記録は Python 側で作ります（sha256 の ID）。
- メリースライム側の呼び出し: #16 に依存します。返却の形式は `expert_if` で定めました。
- GPU の実機確認: この環境には GPU が無く（torch は CPU 版）、実機では確認していません（理由: GPU が無いため。#315 で GPU の環境が使える時に確認します）。
