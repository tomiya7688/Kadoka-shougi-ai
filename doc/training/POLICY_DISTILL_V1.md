# Policy Distillation の教師統合 v1

- 目的: 複数の教師（Full・Integrated・外部 AI）の着手分布を、重みつきの soft target に統合する計算の仕様を定めます。
- 状態: 実装中（統合の計算は実装済み。生徒モデルの学習と League 再評価は未実装）
- 最終確認日: 2026-12-23
- 関連: [Issue #241](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/241)（親 #205）、[学習器の共通 I/F](REFERENCE_TRAINER_V1.md)、[League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md)

## 要約

`tools/policy_distill/policy_distill.py` は、教師ごとの着手分布を強さ×確信度の重みで混ぜ、soft target（和 1 の確率分布）を作ります。教師どうしの意見の違い（各教師の元の分布と不一致の数値）は記録に残し、捨てません。生徒の損失（soft cross entropy）と勾配も計算します。学習の実行、生徒モデルの大きさの選択、League での再評価は含みません。

## 目的と範囲

- 解決する問題: Issue #241 の「teacher disagreement を保持する」「hard one-hot ではなく soft target を使う」「teacher strength/confidence で weight を付ける」を、学習器に渡す前の計算として満たします。
- 対象: 教師の入力の検査、着手の和集合、温度つき分布、教師の重み、soft target、不一致の要約、記録（JSON 用の辞書）、soft cross entropy と勾配。
- 対象外（未実装）:
  - 生徒モデルの学習と Small / Standard モデルの生成（依存: 学習器の共通 I/F #211・学習基盤 #428）。
  - League での蒸留後の再評価（依存: 対局の実行 #323、採用判定 [Adoption Gate](LEAGUE_LEARNING_ADOPTION_V1.md) への接続）。
  - 教師の強さ（例: League の Rating）から strength を作る換算（依存: League Rating の接続 #205）。呼び出し側が値を渡します。
  - Full / Integrated / 外部 AI の教師分布を作る処理（依存: 各 AI の出力）。

## 入力

`TeacherPolicy` は次の項目を持ちます。

| 項目             | 形                                  | 規則                                          |
| -------------- | ---------------------------------- | ------------------------------------------- |
| `teacher_id`   | 文字列                                | 空でなく、同じ統合の中で一意                              |
| `kind`         | `full` / `integrated` / `external` | この3つだけ                                      |
| `distribution` | 着手（USI 文字列）→ 確率                    | 確率は 0 以上の有限値、和は 1（許容差 1e-6）。分布に無い着手は 0 とみなす |
| `strength`     | 0 以上の有限値                           | 重みの元。値の決め方は呼び出し側                            |
| `confidence`   | 0 以上 1 以下                          | 重みの元。値の決め方は呼び出し側                            |

教師の分布は正規化しません。和が 1 でなければ拒否します（黙って直さない）。

## 計算

1. 着手一覧: 全教師の着手の和集合を昇順に並べます。
1. 重み: `w_i = strength_i × confidence_i` を合計で割ります（和は 1）。合計が 0 のときは失敗します。均等な重みへは切り替えません。
1. 温度: 各教師の分布に温度 `T` を掛けます（`p_i^(1/T)` を正規化）。
1. soft target: `target = Σ_i w_i × temper(p_i, T)`。和は 1 です。
1. 不一致: 教師の元の分布（温度を掛ける前）どうしの Jensen-Shannon ダイバージェンス（自然対数、0 以上 ln 2 以下）の平均と最大、各教師の最善手（最大確率の着手）の種類数を記録します。同率の最善手は着手一覧で先の着手を採ります。
1. 損失: 生徒の logits `z` に対して `L = -Σ target × log_softmax(z)`、勾配は `softmax(z) - target` です。

### 決めた値と根拠

- 温度の既定値 `T = 1.0`: 教師の分布をそのまま使います。根拠: 温度を変えた効果の実データでの比較は未実施です（依存: Issue #428 の調整）。値を変える場合は呼び出し側が明示します。
- 重みの式 `strength × confidence`: 強さと確信度のどちらかが 0 の教師は混ざりません。根拠: 強さの無い教師を既定で混ぜると、弱い教師の意見が学習に入るため。
- 分布の正規化をしない: 教師の出力が和 1 でないのは不具合の可能性が高いため、拒否します。

## 記録の形式

`build_distill_record` は次の辞書を返します（JSON に書けます）。

- `temperature`: 使った温度
- `actions`: 着手一覧
- `target`: soft target（着手一覧の順）
- `teachers`: 教師ごとの `teacher_id`・`kind`・`strength`・`confidence`・`weight`・元の `distribution`
- `disagreement`: `pair_count`・`mean_js`・`max_js`・`distinct_top_moves`

元の分布を保存するので、後から不一致を見直せます。

## テスト

`tests/policy_distill/policy_distill_test.py`（`python3 -m unittest tests/policy_distill/policy_distill_test.py`）は次を検査します。

- 重みが強さ×確信度の比になり、合計 0 のときは失敗する。
- 意見が割れた教師の混合が one-hot にならず、重みの加重平均になる。
- 分布に無い着手は 0 として混ざる。
- 温度を上げると target が平らになり、温度 0 は失敗する。
- 記録に各教師の元の分布が残り、同じ分布の教師の不一致は 0、教師1人は組が 0 になる。
- 不正な入力（種類・確率の和・確信度・識別子の重複・教師なし）は拒否される。
- 損失の勾配が数値微分と一致し、生徒が target と同じとき損失が target のエントロピーになる。

## 未実装（依存）

- 生徒モデルの学習への接続: 損失を学習器の損失（`tools/learning_core/trainer.py` の方策項）に組み込むのは、学習器の共通 I/F（依存: #211）と学習基盤（依存: #428）の後です。
- League での再評価: 蒸留後の生徒を League の対局で評価し、採用判定に渡すのは、対局の実行（依存: #323）の後です。
- Small / Standard モデルの大きさ: 依存: 学習器の共通 I/F（#211）。

## 仕様不足（#241）

Issue #241 の本文は方針（Kadoka案）だけを示し、次の値・手順が決まっていません。推測で決めず、ここに残します。決まるまで該当の実装は行いません。

1. Small / Standard モデルの大きさ（層数・チャネル数・パラメータ数）が未定です。依存: 学習器の共通 I/F（#211）。
2. multi-teacher student の構成（教師ごとの出力ヘッドを持つか、単一ヘッドで soft target だけを学習するか）が未定です。依存: #211。
3. 教師の `strength` の換算方法（League の Rating をどう正規化して使うか）が未定です。依存: #205。
4. 教師の `confidence` の算出方法（例: 最善手の確率、エントロピー、外部 AI の自己申告値のどれを使うか）が未定です。依存: 各 AI の出力形式。
5. 温度 `T` の既定値の根拠（現在は 1.0）。依存: #428 の調整実験。
6. 蒸留後の生徒を League で再評価したときの採用条件（勝率の閾値、対局数、棄却時の扱い）が未定です。依存: #323 と [League Learning Adoption Gate v1](LEAGUE_LEARNING_ADOPTION_V1.md) の値。
7. 外部 AI を教師に使うときの分布の取り方（上位何手を取るか、確率の換算）が未定です。依存: 外部 AI 接続の仕様。
