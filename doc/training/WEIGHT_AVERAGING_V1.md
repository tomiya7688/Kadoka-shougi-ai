# 重みの平均（EMA・SWA）v1

- 状態: 一部実装（v1）。平均の計算と成果物の区別は実装済み。比較評価と保存形式は未実装
- 最終確認日: 2026-12-23
- 関連: [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)、[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)
- 対応Issue: #252（親: #205）

## 要約

学習中のcheckpointの振動を抑えるため、重みの指数移動平均（EMA）と等重み平均（SWA）を計算する `WeightAverager` を提供します。平均は学習の再開に使う状態とは別の成果物として扱い、通常の latest・best と混同しないようにします。平均の計算はI/Oを行わず、重みを `std::vector<double>` で受け取ります。

## 目的

- 長時間のSelf-play学習で、checkpointごとの強さや損失が振動する問題を抑える候補を比べられるようにします。
- 比較対象は、SWA、EMA、通常の latest、best です。
- 平均重みは推論用の成果物であり、optimizer・scheduler・乱数などの resume state を含みません。

## 更新式

| 方式 | 1件目 | 2件目以降 |
| --- | --- | --- |
| EMA | 重みをそのまま平均にする | `avg = decay * avg + (1 - decay) * w` |
| SWA | 重みをそのまま平均にする | n件目に `avg += (w - avg) / n` |

- `decay` は (0,1) の開区間の有限値です。0 は平均にならず、1 は更新されなくなるため拒否します。
- `decay` に既定値は置きません。適切な値は league rating などの評価結果で決めます。
- SWAは `update` に渡された重みだけを等しく平均します。どの step の重みを渡すか（開始 step など）は呼び出し側が決めます。

## 入力の検査

- `parameter_count` は1以上です。`update` の重み件数はこの値と一致している必要があります。
- 重みに NaN や無限大が含まれる場合は拒否します。
- 拒否された `update` は平均と件数を変えません。
- 1件も受け付けていない状態で `averaged()` を呼ぶと `logic_error` になります。

## 成果物の区別

| 役割（`ArtifactRole`） | 内容 | 推論用 |
| --- | --- | --- |
| `resume_state` | optimizer・scheduler・乱数などを含み、学習の再開に使う | いいえ |
| `best_checkpoint` | CheckpointManager が保存する best。完全な学習状態を含む | いいえ |
| `averaged_checkpoint` | EMAまたはSWAの平均重み | はい |

- 平均成果物のファイル名は `averaged-ema-eEPOCH-sSTEP-GENERATION.ckpt` または `averaged-swa-eEPOCH-sSTEP-GENERATION.ckpt` です。CheckpointManager の snapshot 名（`接頭辞-eEPOCH-sSTEP-GENERATION.ckpt`）と同じ形で、接頭辞が best と異なるため同じ step でも別ファイルになります。
- 推論用の判定は `is_inference_artifact` で行います。resume state を推論に使わないための判定です。

## 未実装（依存先つき）

- 平均重みの保存形式。平均重みだけを持つ推論用 artifact の形式が必要です（依存: 推論用 artifact 形式）。現状の関数は名前と役割の判定だけを行います。
- 学習loopへの組込み。trainer が重みを取り出して `update` を呼び、平均成果物を保存する経路が必要です（依存: Trainer v1 と CheckpointManager への平均成果物の保存 API）。
- 比較評価。league rating、old-generation regression、policy entropy、calibration で SWA・EMA・latest・best を比べる処理です（依存: league rating の評価 runner と評価結果の記録）。
- 評価結果に基づく減衰率と採用の調整。評価結果を次の学習設定へ戻す経路が必要です（依存: 比較評価と評価結果の記録）。

## 検証

- `weight_averaging_test`（CTest 登録）で次を検査します。
  - EMAが漸化式どおりに更新されること。
  - SWAが渡された重みの等重み平均になること。
  - 構成と入力の不正が拒否され、平均が変わらないこと。
  - 平均前の読出しが拒否されること。
  - 平均成果物の名前が best と別になり、推論用判定が平均成果物だけで真になること。
