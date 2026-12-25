# 学習器（Trainer）v1

- 目的: path-aware の学習sample（[Training Sample v1](TRAINING_SAMPLE_V1.md)）を読み、keyごとの最小の統計へ集計し、checkpoint へ保存・復元する手順を定めます。
- 状態: 実装済み（テスト付き、CMake に登録済み）
- 最終確認日: 2026-12-25
- 関連: [Training Sample v1](TRAINING_SAMPLE_V1.md)、[経路履歴 v1](../ai/mine_learning/PATH_HISTORY_V1.md)、[学習器の共通I/Fと reference trainer（v1）](REFERENCE_TRAINER_V1.md)、[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)、[Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)

## 要約

Trainer v1 は、学習sampleを読み、現在局面（と経路）ごとに件数・手番視点の結果の平均・選んだ手の件数を集計する最小の学習器です。keyの作り方は2種類あります。

- `history_aware`: 現在局面と着手列を両方使います。同じ局面でも経路が違えば別のkeyになります。
- `position_only`: 現在局面だけを使います。着手列は無視します。

統計は整数の和と件数だけで持つため、取り込み順に依りません。統計は checkpoint の `weights` へ決定的なバイト列として入れ、`CheckpointManager::save_latest` で保存します。読込時は、keyの作り方と dataset 版が一致する checkpoint だけを受け付けます。

## 範囲

- 対象: sampleの検証付きの取り込み、keyの作成、統計の更新、JSON Lines からの集計、統計の直列化、checkpoint への保存と読込。
- 対象外: モデルの重み更新や予測、学習率、GPU、大規模データ、Dataset Pool の登録と分割（[Dataset Registry v1](DATASET_REGISTRY_V1.md) の範囲）。
- 対象外（既知の制約）: `initial_position_sfen` は key に含めません（後述の未解決事項を参照）。

## 実装の場所

| ファイル                                                        | 役割                                            |
| ----------------------------------------------------------- | --------------------------------------------- |
| `tools/trainer_v1/include/kadoka/trainer_v1/trainer_v1.hpp` | `TrainerV1`、`KeyStatistics`、取り込み・保存・読込の関数の宣言  |
| `tools/trainer_v1/src/trainer_v1.cpp`                       | key の作成、統計の更新、直列化、checkpoint 連携の実装            |
| `tests/trainer_v1_test.cpp`                                 | 経路の区別、統計、取り込み順、不正入力、JSON Lines、checkpoint の検査 |

- CMake: `kadoka_shogi_trainer_v1`（依存: `kadoka_shogi_training_sample`、`kadoka_shogi_checkpoint_manager`）
- テスト: ctest 名 `trainer_v1_test`

## key の定義

key は統計を分ける単位です。同じ入力からは必ず同じ文字列を作り、異なる入力からは異なる文字列を作ります（長さ付きで並べるため、区切り文字を含む文字列でも曖昧になりません）。

| モード             | 正準表現                                   | 用途           |
| --------------- | -------------------------------------- | ------------ |
| `history_aware` | `h` ＋ 現在局面（長さ付き）＋ 着手数 ＋ 各着手（長さ付き、順序あり） | 経路を区別する学習    |
| `position_only` | `p` ＋ 現在局面（長さ付き）                       | 局面だけで集計する比較用 |

- `history_aware` では、同じ `position_sfen` でも `moves_usi` が違えば別のkeyになります。着手列の順序が違う場合も別のkeyです。
- `position_only` では、同じ `position_sfen` なら `moves_usi` に関係なく同じkeyになります。

## 統計

keyごとに次を持ちます。

| 項目              | 内容                                  |
| --------------- | ----------------------------------- |
| `count`         | 取り込んだsampleの件数                      |
| `result_sum`    | 手番視点の `result` の合計（整数）              |
| `chosen_counts` | `chosen_move` ごとの件数（`move_usi` の昇順） |

- 平均は `result_sum / count` で求めます。`result` は手番側から見た値（1・0・-1）なので、そのまま平均します。
- 学習器全体は、総件数（`accepted_count`）と、keyごとの統計を持ちます。
- 取り込みは `add` ごとに `validate` を行い、不正な sample は統計を変えずに `std::invalid_argument` を送出します。

## 取り込みの流れ

1. `add_json_lines(trainer, path)` は `load_json_lines` で全行を検査付きで読みます。
2. 1行でも不正なら例外にし、学習器は変えません。
3. 読めた sample を順に `add` します。

## checkpoint 連携

| フィールド                                                                  | 内容                                                                |
| ---------------------------------------------------------------------- | ----------------------------------------------------------------- |
| `weights`                                                              | 統計の直列化バイト列（後述）。モデルの重みではありません                                      |
| `training_config_hash`                                                 | `trainer_v1/key=history_aware` または `trainer_v1/key=position_only` |
| `dataset_version`                                                      | 保存時に呼び出し側が渡す版（空不可）                                                |
| `epoch`                                                                | 常に `0`                                                            |
| `step`                                                                 | 取り込んだsampleの総数                                                    |
| `metrics`                                                              | `samples`（総数）と `keys`（key の数）                                     |
| `rng_state` / `optimizer_state` / `scheduler_state` / `dataset_cursor` | 使わないため空                                                           |

- `save_trainer_checkpoint(manager, trainer, dataset_version)` は `CheckpointManager::save_latest` で保存し、作成したパスを返します。
- `load_trainer_checkpoint(path, mode, dataset_version)` は `load_checkpoint` で `training_config_hash` と `dataset_version` を照合し、統計を復元します。`step` と統計の総数が一致しない場合も拒否します。
- `build_trainer_checkpoint_state(trainer, dataset_version)` は、`save_trainer_checkpoint` と同じ学習状態を作ります（保存先を決めない）。Preset の checkpoint（[Preset 契約](../ai/PRESET_CONTRACT_V1.md)）から再利用するために公開しています（#302）。`training_config_hash(mode)` は、keyの作り方に対応する設定の識別子を返し、Preset checkpoint の config_hash にも使います。

### 統計の直列化

先頭から、次の順で8バイト big-endian の整数と長さ付き文字列を並べます。

1. 識別子 `TRV1`（4バイト）と版（`1`）
2. keyの作り方（`0` は history_aware、`1` は position_only）
3. 総件数、key の数
4. key ごとに、key 文字列、件数、`result_sum`（2の補数）、chosen の数、各 chosen（手、件数）

復元時は、識別子・版・keyの作り方・key の接頭辞・件数の正・`result_sum` の範囲（件数以内）・chosen 件数の和・総件数の和・重複・末尾の余分なバイトを検査し、不正なら `std::runtime_error` にします。

## テスト観点

`tests/trainer_v1_test.cpp` は次を確認します。

- 同一局面・異履歴は `history_aware` で別のkey、`position_only` で同じkeyになること。着手列の順序も区別されること。
- 件数、平均（合計1・件数4で0.25）、chosen_move の件数が正しいこと。
- 取り込み順を逆にしても統計と直列化が一致すること。
- 不正な sample（結果の範囲外、chosen_move が候補に無い、空のモデル識別子、手番の不整合）を拒否し、統計が変わらないこと。
- JSON Lines を読んで集計すること。不正行を含むファイルでは何も取り込まないこと。
- checkpoint の保存→読込で統計が一致すること。keyの作り方や dataset 版が違えば拒否すること。直列化の破損と末尾の余分なバイトを拒否すること。

一時ディレクトリは RAII で作成し、テスト終了時に削除します。

## 未解決事項

- `initial_position_sfen` を key に含めていません。仕様どおり `position_sfen` と `moves_usi` だけを使います。開始局面が違う同一着手列を区別する必要が出た場合は、key の版を上げて対応します。
- 統計は学習の中身（重み）ではないため、推論や予測への利用はこの版の対象外です。
