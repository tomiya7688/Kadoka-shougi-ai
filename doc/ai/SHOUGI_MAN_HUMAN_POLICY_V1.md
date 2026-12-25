# Shougi man Lv1〜Lv4（Human Policy AI）v1

- 目的: 棋力帯ごとの人間棋譜だけから「人間が打ちやすい手」を学ぶ Human Policy の、データ処理と評価の純粋層を定めます。
- 状態: v1 一部実装（純粋なデータ処理と評価指標まで。棋譜の取得・学習・GUI・Pure 登録は未完了）
- 最終確認日: 2026-12-25
- 関連: [Issue #361](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/361)、[対局記録](../specifications/GAME_HISTORY_RECORD.md)、[データセット解決](../specifications/DATASET_RECIPE_RESOLVER.md)

## 要約

Shougi man は、棋力帯（Lv1〜Lv4）ごとに人間同士の棋譜を分け、その棋力帯の人間の実着手を教師として Policy を Lv ごとに学習する AI です。この文書は、人間同士の対局の抽出、棋力境界による Lv 割り当て、対局者単位の分割、学習 dataset への項目の絞り込み、対局者の重複検出、Top-k 一致率と交差エントロピーを定めます。

純粋なデータ処理は `tools/human_policy/human_policy.py`（標準ライブラリのみ）にあり、検査は `tests/human_policy_test.py` にあります。棋譜の取得（Lishogi など）、利用条件の確認、学習、held-out での実測は未実施で、後述の「仕様不足（#361）」に理由を書きます。

## 中心原則

- 教師は人間棋譜の実着手だけです。self-play、エンジン対局、Floodgate 等の AI 棋譜、エンジンの最善手ラベルは混ぜません。
- Lv は独立した dataset と Policy で扱います。共通モデルへ target_level を入れる方式は主設計にしません。
- 棋力の境界は、取得後の分布を見て決めます。この実装は境界の値を持たず、呼び出し側が与えます。
- 異なる系統（strength_system）の棋力は同一尺度として比べません。境界は系統ごとに与えます。
- 学習 dataset には対局者の識別子を残しません。識別子は重複検出のためだけに使います。

## 構成

| ファイル | 役割 | 依存 |
| --- | --- | --- |
| `tools/human_policy/human_policy.py` | 検査・抽出・Lv 割り当て・分割・漏洩検出・Top-k と交差エントロピー | 標準ライブラリ |
| `tests/human_policy_test.py` | 上の関数の期待値と不正入力の検査（検査用の境界は仮の値） | 標準ライブラリ |

## 関数の要点

- `validate_game`: 対局記録の必須項目と値を検査します。
- `filter_human_vs_human`: 両対局者が `human` で `human_verified` が真の対局だけを採用します。欠落は人間とみなしません（安全側）。
- `assign_level`: 呼び出し側が与えた昇順の境界で Lv（1 始まり）を決めます。棋力なしは `None` です。
- `split_by_level`: 両対局者が同じ Lv の対局だけを Lv 別に入れます。Lv が跨る対局（mixed_level）と棋力なし（no_rating）は採用しません。これは 4 帯の混入を防ぐための既定値です。
- `to_dataset_record`: `player_key_*` を含めず、学習 dataset の項目だけを残します。
- `validate_cuts_by_system`: 系統名・境界の型（bool と非有限値を除く数値）・狭義昇順を検査します。
- `summarize_level_datasets`: Lv 別の件数（件数 0 の Lv を含む）、系統別の Lv 件数、総数、除外件数、使った境界を返します。
- `to_jsonl_line`: 学習 dataset の1件を、キー順を固定した JSON 1行にします。
- `build_level_datasets`: 上記の入口です。境界の検査、Lv 別分割、件数の要約、Lv 別の JSONL テキスト（対局 0 件の Lv は空文字）を返します。ファイルへは書き出しません。
- `player_overlap`: 学習と held-out の対局者の重複を返します。空集合なら漏洩なしです。
- `policy_metrics`: 同一局面の候補手分布と実着手から、Top-k 一致率（既定 k = 1, 3, 5）と平均 -log(p) を返します。実着手が候補手に無い時は `ValueError` です。

## 完了条件の状態（#361）

| 完了条件 | 状態 | 根拠・必要な依存 |
| --- | --- | --- |
| human game source 確定 | 未完了 | 仕様不足（#361）1 を参照 |
| 利用条件確認 | 未完了 | 仕様不足（#361）1 を参照 |
| gentle fetcher | 未完了 | 仕様不足（#361）2 を参照 |
| human-vs-human filter | 完了（純粋層） | `filter_human_vs_human`。実データの account_kind は取得器が決める |
| rating distribution 調査 | 未完了 | 実データが必要（仕様不足（#361）1） |
| Lv1〜Lv4 境界決定 | 未完了 | 実データの分布が必要。境界は仮に置かない |
| Lv 別 dataset 生成 | 部分（純粋層まで） | `build_level_datasets`（分割・件数集計・JSONL 形式）。取得器と境界が無いため実 dataset は未生成。ファイル書き出しは仕様不足（#361）5 |
| Lv 別 Human Policy 学習 | 未完了 | 学習は今回の範囲外。仕様不足（#361）3 を参照 |
| held-out human move benchmark | 部分（指標のみ） | `policy_metrics`、`player_overlap`。held-out の実データが無い |
| self-evaluation との学習境界 | 未完了 | 仕様不足（#361）4 を参照 |
| #323 visualization | 未完了 | #323 の GUI 側の仕様が必要 |
| Pure/Reference 登録 | 未完了 | Pure/Reference の登録仕様が必要 |

## 仕様不足（#361）

1. **棋譜源と利用条件**: 最有力は Lishogi だが、対局の取得項目（account_kind、rating、rank、time control）の API 仕様と利用条件が未確認です。必要な依存: 利用条件の確認結果と、取得項目の一覧。確認するまで実データは取得しません。
2. **gentle fetcher**: 並列数 1、間隔、jitter、429/5xx の backoff、Retry-After、checkpoint、kill switch の具体値が未定です。必要な依存: 取得元の利用規約上の上限。仮の値は置きません。
3. **学習と評価の実行条件**: Lv 別の Policy の形式（分類器の種類、入力表現、合法 mask の扱い）と、学習の上限（時間・計算資源）が未定です。今回の作業では学習を行いません。必要な依存: 利用者の承認と学習の計画。
4. **self-evaluation との境界**: 自己対局の評価を、Human Policy の教師とどう分けて保存するかの規則が未定です。必要な依存: 評価結果の保存形式（#323 系の結果ストア）。
5. **Lv 別 dataset の出力先と系統の扱い**: 実装範囲は純粋層（`build_level_datasets`）までです。実装範囲: 境界の検査、系統別 Lv 分割、Lv 別件数（件数 0 の Lv を含む）、系統別内訳、JSONL テキスト。残り: (a) 書き出し先のパスと、Lv 別ファイルの命名規則、(b) 系統をまたいで同じ Lv 番号を1つの dataset に入れてよいか。現行は系統ごとの境界で Lv を決めたうえで統合し、`by_system_level` で内訳を見えるようにしています。統合の是非は実データの分布を見て決めます。(c) 境界の数（現行の仕様は4帯だが、空の境界 list も許す）。いずれも取得器と実データが必要で、仮の値は置きません。

## 対象外

- 棋譜の取得、利用条件の確認、学習、held-out の実測。
- Shougi man の対局 AI（着手決定、Registry 登録、リーグ接続）。
- #323 の GUI と Pure/Reference 登録。
