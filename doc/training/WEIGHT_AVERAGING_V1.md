# 重みの平均（EMA・SWA）v1

- 状態: 一部実装（v1）。平均の計算・成果物の区別・比較判定の純粋関数は実装済み。評価runner・保存形式・学習loop組込みは未実装
- 最終確認日: 2026-12-25
- 関連: [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)、[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)
- 対応Issue: #252（親: #205）

## 要約

学習中のcheckpointの振動を抑えるため、重みの指数移動平均（EMA）と等重み平均（SWA）を計算する `WeightAverager` を提供します。平均は学習の再開に使う状態とは別の成果物として扱い、通常の latest・best と混同しないようにします。平均の計算はI/Oを行わず、重みを `std::vector<double>` で受け取ります。また、SWA・EMA・latest・best の評価値を受け取り、欠損の検出と指標ごとの最良候補の判定を行う純粋関数を提供します（`averaging_comparison.hpp`）。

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

## 比較判定（純粋関数）

評価値は呼び出し側が `CandidateMetrics` に入れて渡します。評価 runner は含みません。

| 指標（`ComparedMetric`） | 向き |
| --- | --- |
| `validation_loss` | 低いほど良い |
| `league_rating` | 高いほど良い |
| `old_generation_regression` | 低いほど良い |
| `calibration_error` | 低いほど良い |

- `missing_metrics` は未設定の指標名を返します。比較に必要な5指標（validation loss、league rating、old-generation regression、policy entropy、calibration）の欠損を見つけるために使います。
- `best_candidate` は指標を設定した候補だけを対象に最良の候補の種類を返します。対象がない場合と同順位の場合は何も返しません。
- policy entropy は「高いほど良いか低いほど良いか」の仕様が無いため、順位付けに使いません。欠損検査と記録だけを行います。仕様不足のため、向きは未定です。
- 候補の種類（`CandidateKind`）は swa・ema・latest・best の4種です。同じ種類を重複して渡すと `invalid_argument` になります。

## 未実装（依存先つき）

- 平均重みの保存形式。平均重みだけを持つ推論用 artifact の形式が必要です（依存: 推論用 artifact 形式）。現状の関数は名前と役割の判定だけを行います。
- 学習loopへの組込み。trainer が重みを取り出して `update` を呼び、平均成果物を保存する経路が必要です（依存: Trainer v1 と CheckpointManager への平均成果物の保存 API）。
- 比較評価の実行。league rating などの値を実際に集めて SWA・EMA・latest・best を比べる処理です（依存: league rating の評価 runner と評価結果の記録）。判定の純粋関数は実装済みです。
- policy entropy の向き。高いほど良いか低いほど良いかの仕様が無いため（仕様不足）、順位付けの対象外にしています。仕様が決まったら `ComparedMetric` に追加します。
- 評価結果に基づく減衰率と採用の調整。評価結果を次の学習設定へ戻す経路が必要です（依存: 比較評価と評価結果の記録）。

## 仕様不足（#252）

実装者が推測で決めず、未決定のまま残している項目です。決まるまで該当の機能は実装しません。

- policy entropy の向き（高いほど良いか低いほど良いか）が未定です。現状は欠損検査と記録だけに使い、順位付けの対象外にしています。
- 比較に使う評価指標の採用閾値（どの差から採用するか）が未定です。
- EMA の減衰率の既定値が未定です。league rating などの評価結果で決める方針のため、既定値は置いていません。
- SWA の開始 step（どの step から平均に入れるか）と、平均に入れる間隔が未定です。
- 平均成果物の保存先ディレクトリと、CheckpointManager の保存 API への組込み方法が未定です。

## 検証

- `weight_averaging_test`（CTest 登録）で次を検査します。
  - EMAが漸化式どおりに更新されること。
  - SWAが渡された重みの等重み平均になること。
  - 構成と入力の不正が拒否され、平均が変わらないこと。
  - 平均前の読出しが拒否されること。
  - 平均成果物の名前が best と別になり、推論用判定が平均成果物だけで真になること。
- `averaging_comparison_test`（CTest 登録）で次を検査します。
  - 未設定の指標が名前つきで報告され、全指標がそろった候補では欠損がないこと。
  - 指標の向きに従って最良の候補が選ばれること。
  - 同順位・対象なし・空の入力では最良が決まらないこと。後から現れた真に良い値は同順位にならないこと。
  - 非有限値と候補の種類の重複が `invalid_argument` で拒否されること。
