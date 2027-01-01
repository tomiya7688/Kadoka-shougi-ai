# Retrieval-Augmented Game AI（外部Memory検索）v1

- 目的: 過去の局面・探索結果・失敗・相手の観測を外部Memoryに置き、現在の状態に近いものを補助情報として検索する記憶層の設計を定めます。
- 状態: 実装中（純粋な記憶層と検索の第1単位を実装済み。検証・永続化・書き込み元の接続は後続単位）
- 最終確認日: 2026-12-25
- 親ページ: [設計書の目次](../README.md)
- 関連: [Issue #268](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/268)（親 #205、関連 #213）、[定跡の候補供給（Opening Provider）](../training/OPENING_PROVIDER_V1.md)、[AIリーグ Rating Store v1](LEAGUE_RATING_STORE_V1.md)

## 要約

モデルの重みに全知識を入れず、現在の局面に近い記憶を外部Memoryから引いて補助情報にします。引いた記憶は正解として扱いません。各記憶は由来・作成時点（年齢）・評価値・信頼度を持ち、検索結果にもそれを残します。検証（search や value による確認）を通るまで、検索結果は `unverified`（未検証）のままです。

信頼度は、作成時の初期値を、実際に役に立ったかの結果で更新します。結果が積み重なるほど、初期値より結果の割合が効きます。

実装は `tools/retrieval_memory`（標準ライブラリのみ）にあります。対局や探索からの書き込み、search・value による検証、永続化、埋め込みの生成は後続単位です。

## 範囲と対象外

- 対象: 記憶の5種類（exact transposition、approximate state embedding、tactical motifs、historical failures、opponent-specific observations）、由来と年齢と評価値と信頼度の保持、信頼度の経験による更新、検証状態の記録、条件つき検索（種類・年齢・信頼度・類似度・件数の上限）。
- 対象外（依存先の欠落を含む）:
  - 検証: search・value で記憶の候補を確かめる処理（未実装。依存: search 結果と value の検証の接続）。
  - 永続化と索引: 記憶の保存形式と大量件数の索引（未実装。依存: 保存形式の決定）。
  - 書き込み元: 対局記録・探索結果から記憶を作る処理（未実装。依存: 対局ループと探索結果の出力口）。
  - 埋め込み: 局面から状態埋め込みを作る処理（未実装。依存: 状態埋め込みの仕様）。
  - 評価値の単位: League の Rating と由来の評価値を同じ単位にすること（未実装。依存: 評価値の単位の統一）。rating は由来の値として保持するだけで、比較や換算はしません。

## 要件

- 検索結果は正解・最善手ではなく、補助情報である。
- 各記憶は由来（source）、作成時点、評価値（rating、任意）、信頼度（confidence）を保持し、検索結果に残す。
- 過去の成否の結果で信頼度を更新できる。
- 同じ条件・同じ記憶の集まりなら、結果の順序が常に同じになる（同点は id の昇順）。
- 年齢は実時間ではなく、呼び出し側が渡す世代番号で求める（再現性のため）。

## 設計

### 構成要素と責務

| 要素                            | 責務                                                                    |
| ----------------------------- | --------------------------------------------------------------------- |
| `MemoryKind`                  | 記憶の種類。exact_transposition は局面キー、approximate_state は埋め込み、他の3種は tag で引く |
| `MemorySource`                | 由来（search_result・game_record・training_sample）                         |
| `MemoryEntry`                 | 1件の記憶。作成時の信頼度（prior_confidence）と現在の信頼度、成功回数と記録回数、検証状態を持つ              |
| `MemoryStore`                 | 記憶の保存、結果の記録（record_outcome）、検証状態の記録（set_verification）                 |
| `RetrievalQuery` / `retrieve` | 条件つきの検索。類似度の降順、信頼度の降順、id の昇順で整列して上限件数まで返す                             |
| `RetrievedMemory`             | 検索結果の1件。正解を示す項目を持たない                                                  |

### 類似度と一致

| 種類                                                         | 一致の判定                     | 類似度                     |
| ---------------------------------------------------------- | ------------------------- | ----------------------- |
| exact_transposition                                        | 局面キーが一致する                 | 1                       |
| approximate_state                                          | 埋め込みの次元が同じで、余弦類似度が0より大きい  | 余弦類似度（0以上1以下に収める。負の値は0） |
| tactical_motif / historical_failure / opponent_observation | 問い合わせの tag と記憶の tag が一致する | 1                       |

一致は類似度が0より大きいことです。`min_similarity` は、それに加えて守る下限です。

### 信頼度の更新（経験による調整）

作成時の初期値を `p0`、記録回数を `n`、役に立った回数を `s` とすると、信頼度は次の式で求めます。

信頼度 = (p0 × 重み + s) / (重み + n)

重みは `kConfidencePriorWeight = 2.0` です。根拠は、Laplace 平滑化と同じく、初期値を2件分の経験として扱うことです。記録が0件なら初期値そのものになり、初期値は結果が積み重なるまで残ります。例えば初期値0.5で4件の成功を記録すると、信頼度は (0.5 × 2 + 4) / (2 + 4) = 5/6 になります。

### 検索の既定値

| 項目               | 既定値 | 根拠                                |
| ---------------- | --- | --------------------------------- |
| `max_results`    | 8   | 補助情報として多すぎない件数。呼び出し側が指定できる        |
| `min_confidence` | 0   | 絞り込みは呼び出し側が決める                    |
| `min_similarity` | 0   | 一致は類似度0より大きいことで決まるため、追加の下限は既定では無効 |

### 検証状態

検証状態は `unverified`（既定）、`verified`、`rejected` の3つです。`verified` は検証で一致したことを表し、正解の証明ではありません。検索は状態を変えず、そのまま返します。状態の書き込みは `set_verification` で行い、検証の処理自体は後続単位です。

## 動作フロー

```mermaid
flowchart LR
    Writer["書き込み元（対局・探索。未実装）"] -->|add| Store["MemoryStore（保存と経験の更新）"]
    Store -->|record_outcome| Store
    Query["呼び出し側（探索・評価）"] -->|retrieve| Retrieve["retrieve（条件つき検索）"]
    Retrieve --> Store
    Retrieve -->|補助情報（未検証）| Verifier["検証（search・value。未実装）"]
    Verifier -->|set_verification| Store
```

線の意味: 実線は呼び出しの方向です。書き込み元と検証は未実装です。

## インターフェース

- 呼び出し元: 探索・評価（未接続）。
- 呼び出し先: 標準ライブラリのみ。
- API: `kadoka::retrieval::MemoryStore`（add、record_outcome、set_verification、entries）、`kadoka::retrieval::retrieve`。宣言は [memory_store.hpp](../../tools/retrieval_memory/include/kadoka/retrieval/memory_store.hpp)。
- 永続化: なし（未実装。依存: 保存形式の決定）。
- 互換性: 新規の追加であり、既存の API に影響しない。

## 失敗時・運用

- 不正な入力（信頼度や評価値の範囲外、種類に必要な項目の欠落、作成時点より未来の記憶がある検索、未知の id）は `std::invalid_argument` で拒否します。
- 埋め込みの次元が違う記憶は、類似度を求めず一致させません。例外にはしません。
- 記憶は削除しません。削除と世代の整理は、保存形式を決めるときに定めます（依存: 保存形式の決定）。

## 検証

- 正常系: 完全一致、余弦類似度の順序、tag による一致と種類の絞り込み、年齢と信頼度の絞り込み、経験による信頼度の更新（5/6、5/7）、同点の整列と上限。
- 異常系: 必要項目の欠落、範囲外の信頼度と評価値、作成時の件数や検証状態の指定、未来の作成時点、未知の id。
- 検証で確認すること: 検索結果は `unverified` のままであり、正解を示す項目はない。
- テスト: `tests/kadoka_retrieval_memory_test.cpp`（CTest の `kadoka_retrieval_memory_test`）。
- 完了条件（この単位）: 上の正常系と異常系がテストで通ること。
- 完了条件（後続単位）: 検証の接続、永続化、書き込み元の接続、埋め込みの生成、評価値の単位の統一。いずれも未実装です。

## 仕様不足（#268）

後続単位に進むために決める必要があるが、現時点の Issue と設計書に定めがない項目です。推測で決めず、ここに残します。

| 項目 | 不足している内容 | 依存先・決める時期 |
| --- | --- | --- |
| 保存形式と索引 | 記憶の永続化形式（ファイル形式、文字コード、件数の上限、大量件数の索引方式） | 保存形式の決定（永続化の単位） |
| 状態埋め込み | 埋め込みの次元、生成方法、正規化の有無、局面からの変換規則 | 状態埋め込みの仕様 |
| 検証の基準 | search・value による確認で `verified` と `rejected` にする閾値と手続き | search 結果と value の検証の接続 |
| 評価値の単位 | 由来の評価値と League の Rating を同じ単位にする規則。現在は由来の値として保持するだけ | 評価値の単位の統一（#213 側の仕様） |
| 書き込み元 | どの対局・探索結果から、どの条件で記憶を作るか。重複の扱い | 対局ループと探索結果の出力口 |
| 世代番号 | 呼び出し側が渡す世代番号の単位と進め方（対局数、反復数など） | 書き込み元と検索側の呼び出し規則 |
| 相手の識別子 | opponent-specific observations の相手を表す tag の命名規則 | 相手の識別の仕様 |
| 記憶の整理 | 削除、件数の上限を超えた時の扱い | 保存形式の決定 |

## 関連資料

- 実装: [memory_store.hpp](../../tools/retrieval_memory/include/kadoka/retrieval/memory_store.hpp)、[memory_store.cpp](../../tools/retrieval_memory/src/memory_store.cpp)
- テスト: [kadoka_retrieval_memory_test.cpp](../../tests/kadoka_retrieval_memory_test.cpp)
- 関連機能: [定跡の候補供給（Opening Provider）](../training/OPENING_PROVIDER_V1.md)、[AIリーグ Rating Store v1](LEAGUE_RATING_STORE_V1.md)
