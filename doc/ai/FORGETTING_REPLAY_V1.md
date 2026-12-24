# Forgetting-aware Replay v1

- 状態: v1（指標・分類・優先選択を実装。監査の定期実行と学習ループへの接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [Issue #271](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/271)（親 #205）、[再評価 Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)

## 要約

過去sampleの監査履歴から「以前は正解していたのに、今は忘れたか悪化した」sampleを見つけ、再学習の対象として優先します。監査は教師手と次善手の評価差（margin）で正解を判定し、連続する監査の遷移から忘却の回数を数えます。最初から一度も正解していない局面は単純なhard exampleとして除外します。

## 目的

学習の世代が進むと、以前できていた局面が再び誤るcatastrophic forgettingが起きます。定期監査で過去sampleの状態を記録し、悪化したsampleを優先してreplayへ戻すことで、単純に誤りの多い局面を集める方式と区別します。

## 監査データ

`AuditRecord` は1回の監査を表します。

| フィールド | 意味 |
| --- | --- |
| `audit_epoch` | 監査した学習epoch。同じsample内で一意 |
| `source_id` | 元データの出所（dataset・revisionなど）。空は不可 |
| `loss` / `value_error` / `policy_loss` | 損失・value誤差・policy損失。0以上の有限値 |
| `confidence` | 信頼度。有限な0から1 |
| `margin` | 教師手と次善手の評価差。有限値 |

`SampleAuditHistory` は `sample_id` と監査の列をまとめます。計算時に `audit_epoch` の昇順へ並べ替えるため、入力の順序は結果に影響しません。

`loss`・`value_error`・`policy_loss`・`confidence` は指標の記録に保持しますが、正解の判定には使いません。正解の判定は `margin` だけで行います。

## 指標

`ForgettingReplayPolicy` の `correct_margin`（既定0）以上の `margin` を正解とします。既定の0は、教師手が次善手以上であることを意味します。

| 指標 | 算出 |
| --- | --- |
| forgetting event count | 連続する監査で正解から不正解へ変わった回数 |
| historical best margin | 最新の監査より前の最大 `margin`。監査が1回なら現在値 |
| current margin | 最新の監査の `margin` |
| current regression | `max(0, historical best margin - current margin)` |
| source diversity | 監査に現れた異なる `source_id` の数 |

## 分類と対象

| 状態 | 条件 | 対象 |
| --- | --- | --- |
| `never_correct` | 一度も正解していない | 対象外（単純なhard example） |
| `forgotten` | 以前は正解し、現在は不正解 | 対象（最優先） |
| `regressed` | 現在は正解だが、`current regression` が `min_regression` を超える | 対象 |
| `stable` | 上記以外の正解 | 対象外 |

`min_regression` の既定は0です。つまり、過去最良から少しでも下がった正解sampleを悪化とみなします。値を大きくすると、小さな揺れを対象から外せます。

## 選択順

`select_forgetting_replay` は対象だけを次の順に並べ、先頭から `count` 件を返します。

1. 状態（`forgotten` を `regressed` より先）
2. current regression（大きい順）
3. forgetting event count（大きい順）
4. source diversity（大きい順）
5. sample_id（昇順。同一入力なら結果が固定される）

source diversity は指標として記録し、同順位の決め手に使います。source単位で件数を割り当てるquotaは未実装です（依存: 複数sourceの監査データ）。quotaを先に入れると、source間で指標の大小を比べる前に件数が偏りを決めてしまうため、データが揃うまで見送りました。

## 入力の検証

次の入力は `std::invalid_argument` で拒否します。

- `sample_id` または `source_id` が空
- `loss`・`value_error`・`policy_loss` が負または非有限
- `confidence` が有限な0から1の範囲外
- `margin` が非有限
- 同じsampleで `audit_epoch` が重複
- 選択の入力で `sample_id` が重複
- `min_regression` が負または非有限、`correct_margin` が非有限

## 実装

- ヘッダ: `tools/forgetting_replay/include/kadoka/replay/forgetting_replay.hpp`
- 実装: `tools/forgetting_replay/src/forgetting_replay.cpp`
- 検証: `tests/kadoka_forgetting_replay_test.cpp`（CMake target `kadoka_forgetting_replay_test`）。外部依存は標準ライブラリのみです。

## 未実装（依存）

- 過去sampleを定期的に監査する仕組み（依存: 学習ループの監査フックと、監査結果の保存先）。仕様不足: 監査の間隔（epochの単位と開始位置）が本文に無いため、判定規則は未定義
- 選ばれたsampleの priority replay への投入比率（仕様不足: 本文に比率の指定が無い）
- 監査結果を `AuditRecord` へ変換する処理（依存: 学習ループの出力形式）
- 選ばれたsampleをpriority replayのbatchへ入れる処理（依存: Trainer の replay 入力と、再評価バッチの後続）
- 複数の継続学習手法との比較（依存: #270）
