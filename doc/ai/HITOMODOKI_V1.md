# ヒトモドキ v1（対局履歴を読む公式 AI）

- 目的: 着手列を因果 Transformer で読み、現在盤面だけの AI と比べて履歴が実戦に寄与する場面を測れるようにします。Issue #315 の完了条件を、実装とテストで対応づけます。
- 状態: 実装済み（v1）。実棋譜での強さの実測と、Engine 由来の盤面生成は残件です（後述）。
- 最終確認日: 2026-12-18
- 関連: [Issue #315](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/315)、[賢者メリースライムの構成](../specifications/SAGE_COMPOSITION_V1.md)（#16）、[Preset の契約](PRESET_CONTRACT_V1.md)、[学習器の基盤](../training/LEARNING_CORE_V1.md)、[賢者メリースライムの強さの目標](../specifications/SAGE_STRENGTH_TARGET.md)

## 要約

ヒトモドキは、着手列（USI）を 1 手 1 トークンの系列として読む因果 Transformer で、次の手（方策）と局面の価値を返す公式 AI です。
比較の軸は 5 条件（現在盤面だけ、直近 8 手、全履歴、全履歴＋時間、全履歴＋評価）で、同じ大きさのモデルを同じ学習設定で比べます。
学習は自分の AI が参加した対局だけで行い、他 AI の棋譜は与えません。
実装は `tools/hitomodoki/`（対局記録・探索・League・診断）と `tools/learning_core/sequence.py`（因果系列 Transformer、KV キャッシュ）にあり、テストは `tests/hitomodoki/hitomodoki_test.py` です。

## 構成

```
対局記録（USI・盤面・時間・評価）
  -> usi_tokens（着手 ID 13689 種＋PAD・MASK・START）
  -> game_record（位置ごとの特徴量。非公開情報は入れない）
  -> train（A/B 5 条件、学習、自己教師あり事前学習）
  -> learning_core.sequence（因果 Transformer、窓つきの因果マスク、KV キャッシュ）
  -> search（SequenceSession、根の事前分布、不確かさ）
  -> expert_if（賢者メリースライムへの返却）
```

## 完了条件と実装の対応

| 完了条件（#315）                               | 実装                                                                                                                  | テスト                                                                                                          |
| ---------------------------------------- | ------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------ |
| 公式AI manifest                            | `manifest.official_manifest`、`manifest.validate_manifest`                                                           | `test_manifest_and_separation`                                                                               |
| sequence schema/tokenizer                | `usi_tokens`、`game_record.validate_record`、`encode_positions`                                                       | `UsiTokenTest`、`test_partial_history_fallback`                                                               |
| Transformer baseline                     | `learning_core.sequence.CausalSequencePV`                                                                           | `test_each_condition_trains`                                                                                 |
| position-only A/B                        | `train.CONDITIONS`（`position_only`、`last_n`、`full`、`full_clock`、`full_trace`）、`cli.run_ab`                          | `test_position_only_ignores_history`                                                                         |
| Policy/Value                             | 方策は 13689 着手の全 softmax、価値は tanh（`CausalSequencePV`）                                                                 | `test_training_reduces_loss`                                                                                 |
| long-context benchmark                   | `diagnostics.long_context_benchmark`、`cli.run_ab` の `long_context`                                                  | `test_latency_benchmarks_run`                                                                                |
| causal/future leakage test               | `causal_mask`（窓つき）、`CausalSequencePV.forward`                                                                       | `test_no_future_token_leakage`                                                                               |
| hidden-information leakage test          | `game_record.observation`、`encode_positions`（非公開情報を入れない）                                                            | `test_hidden_information_not_used`                                                                           |
| partial-history fallback                 | `train.build_samples` の切り出し（履歴欠落の augmentation）、`truncate_record`                                                   | `test_partial_history_fallback`                                                                              |
| incremental inference / cache            | `CausalSequencePV.step`、`search.SequenceSession`、`diagnostics.incremental_matches_full`                             | `test_kv_cache_matches_full`                                                                                 |
| search integration                       | `search.SequenceSession.fork`、`choose_move`、`root_prior`、`uncertainty`、`should_deepen`、`value_for_root`             | `test_fork_independent`、`test_legal_distribution_rules`、`test_choose_move_states`、`test_root_prior_and_side` |
| search-inclusive latency benchmark       | `diagnostics.search_latency`（葉あたり、キャッシュと全再計算）                                                                       | `test_latency_benchmarks_run`                                                                                |
| self-supervised pretraining experiment   | `train.pretrain_own`、`diagnostics.pretrain_experiment`                                                              | `test_pretrain_own_only`                                                                                     |
| history shuffle/truncation diagnostics   | `diagnostics.history_shuffle_test`、`diagnostics.truncation_curve`                                                   | `test_history_diagnostics`                                                                                   |
| AI Pool / League登録                       | `league.run_league_cycle`、`league.run_league_loop`、`manifest.participant_entry`、`train.save_checkpoint`、`cli` の登録出力 | `test_league_cycle_own_only`、`test_league_loop_and_rules`、`test_participant_registration`、`CliTest`          |
| 賢者メリースライム Sequence Expert I/F            | `expert_if.SequenceExpertResponse`、`expert_if.make_expert_response`                                                 | `test_expert_response`                                                                                       |
| 汎用 Transformer/Game Sequence Preset との分離 | `manifest.generic_preset_manifest`（ID `game-sequence-transformer`）。学習器の `learning_core` はヒトモドキを参照しない                | `test_manifest_and_separation`                                                                               |

## 判断記録（1 行ずつ）

- 系列の単位: 1 手を 1 トークンにし、盤面の変化は位置の特徴量に入れる（精度を優先し、盤面と手を別トークンにする案は退けた。系列が 2 倍以上長くなり、全履歴の計算量が上がるため）。
- 方策の出力: 13689 着手の全 softmax にする（精度を優先。因数分解（移動元・先・成り）の出力は精度が落ちるため退けた）。
- 位置の特徴量: 公開盤面は呼び出し側が渡す（盤面の生成は Engine 側の履歴付き局面（#217）に依存し、この版では未実装のため、残件として扱う）。
- 時間と評価: 条件の差として分けて入れる（全履歴だけの効果と、時間・評価の効果を別々に測るため）。
- 評価の出どころ: 自分の探索で得た値だけを使う（他 AI の評価を混ぜると、非公開の探索情報が入るため）。
- 事前学習: 因果モデルでは未来を見られないため、masked move は使わず、次の手の予測と結果の予測を使う（masked move は因果の条件に反するため退けた）。
- 事前学習の棋譜: 自分の対局だけを使う（全 AI の棋譜を与えない規則を、関数の中で強制するため）。
- 履歴欠落: 20% の確率で、ランダムな局面から始まる切り出しを学習に混ぜる（初期値、#315。履歴が無くても崩れないようにするため）。
- 明示的な SIMD: 実装しない。ホットパスは torch の行列演算（内部で SIMD を使う）で、Python 側の処理は着手 ID の変換だけのため（C++ の SIMD 実装は、対局の Runtime が Python に無い時に検討する）。
- 採用条件: 保留データで NLL が下がり、一致率が下がらない時だけ採用する（閾値 margin は 0 を初期値とし、実測後に定義する。#315）。
- GPU と CPU: `learning_core.device` を使い、GPU が無ければ CPU で動く（この環境は CPU のみ）。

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

## 残件と依存

- 盤面スナップショットの生成（Engine の履歴付き局面）: #217 に依存。この版は呼び出し側が公開盤面を渡す。
- 実棋譜での A/B、長い文脈の実測、探索込みの強さ: 実棋譜（自分の League 対局）の投入後に `tools/hitomodoki/cli.py` で実施する。この版の動作確認は合成データで行った。
- C++ ParticipantRegistry への取り込み: 登録記録は Python 側で作る（sha256 の ID）。C++ 側の取り込みは #315 の後続作業とする。
- メリースライム側の接続: 返却の形式は `expert_if` で定めた。メリースライム側の呼び出しは #16 の作業で行う。
- GPU の実機確認: 学習器の device 選択を使う。この環境には GPU が無いため、CPU で動作を確認した。
