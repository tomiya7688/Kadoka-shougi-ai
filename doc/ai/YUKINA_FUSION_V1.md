# 案山子のユキナ v1（CNN・GNN 融合の部品）

- 目的: Issue #404（案山子のユキナ: CNNの盤面形状とGNNの関係表現を融合する強豪 Hybrid AI）の設計と、完了条件ごとの達成状況を定めます。
- 状態: 部品の一部のみ実装（学習・対局・Policy/WDL は未着）
- 最終確認日: 2026-12-25
- 関連文書: [シーソー v1](SEESAW_V1.md)（同じ Core 局面を使う参照 AI）、[AI 構成 Build Queue](../development/AI_BUILD_QUEUE.md)（#404 の位置づけ）

## 要約

案山子のユキナは、9x9 の CNN 枝と、盤面の関係グラフを読む GNN 枝を並列に持ち、同じ升の特徴を升ごとのゲートで融合して Policy/Value を出す Hybrid AI です。単なるアンサンブルではなく、着手前に内部表現を融合して共同で判断することを目指します。

現時点で実装したのは次の3つです。

1. 升整列ゲート融合（`SquareGatedFusion`）: 射影済みの CNN 特徴と GNN の SquareNode 特徴を、升ごとのゲート `z_s = sigmoid(W[c_s; g_s] + b)` で `f_s = z_s * c_s + (1 - z_s) * g_s` と融合します。ゲートの升平均を診断に出します。
2. FusionGain と不一致記録（`fusion_gain`・`make_disagreement_record`）。
3. 盤面の関係グラフ（`build_relation_graph`）: Core 局面から、升・駒・持駒のノードと、配置・利き・守り・飛び筋・持駒の打てる升の辺を純粋関数で作ります。

学習・Policy/WDL・対局 runner・Rin GraphSchema（#403）は未着のため、本文書の対象外です。

## 目的と非目標

- 目的: CNN と GNN の内部表現を同じ升で整列して融合し、同予算で単独枝より強いことを示せる構成を作ること（#404）。
- 非目標: 片方の枝だけで強くなる構成（片方の形骸化）。勝率のみを根拠にした設計変更。
- 既定値: 次元（CNN 128ch、GNN D=128、融合 D=192）は Issue 本文の初期設定の提案値です。実測前のため、`yukina_fusion.hpp` の定数として置き、実測後に見直します（#404）。

## 依存先（main に無いもの）

| 依存先 | 状態 | 本実装での扱い |
| --- | --- | --- |
| 熊のリン GraphSchema（#403） | 未着 | 関係の種類とノードの種類は暫定定義（`NodeKind`・`RelationKind`）。#403 のマージ後に共有スキーマへ置き換え、フォークしません（#404） |
| Policy/WDL（学習基盤） | 未着 | 融合後の特徴の出力先は作りません。`SquareGatedFusion::fuse` までを対象にします（#404） |
| 学習・対局 runner | 未着 | 学習・対局は実行しません。FusionGain の入力となる同予算の対局結果は外から与えます（#404） |
| Core 局面（#217 の履歴・合法手・終局判定） | main にあり | `Position`・`Piece`・`hand_count` を読み取りだけに使います |

## 升整列ゲート融合（実装済み）

`SquareGatedFusion` は、81 升の配置（升ID順、升あたり `dim` 個、行優先）を入力とします。ゲートの重みは `dim` 行 x `2dim` 列で、列は CNN 特徴の後に GNN 特徴を並べた順です。

- 飽和: バイアスを大きくすると CNN 枝だけを、小さくすると GNN 枝だけを使います（試験あり）。
- 不正入力（次元0、大きさの不一致、非有限値）は `std::invalid_argument` で拒否します。

## FusionGain と不一致記録（実装済み）

- `fusion_gain`: `Rating(Yukina) - max(Rating(CNN-only), Rating(GNN-only))` を返します。正なら融合が単独枝の最良を上回ります。同予算での比較が前提です。固定時間での比較は呼び出し側が同条件にします（#404）。
- `make_disagreement_record`: CNN 枝と GNN 枝の最善手（USI 形式）が異なる局面を1件の記録にします。どちらかが候補を持たない場合は判定しません。保存先は本関数の対象外です（#404）。

## 盤面の関係グラフ（実装済み）

`build_relation_graph` は Core の `Position` から次のグラフを作ります。

### ノードのID

| ID | 種類 | 内容 |
| --- | --- | --- |
| 0 から 80 | Square | 升。ID は Core の盤面添字 `（段-1）*9+（筋-1）` と一致します。 |
| 81 | Hand | 先手の持駒 |
| 82 | Hand | 後手の持駒 |
| 83 以降 | Piece | 盤上の駒。升ID の順に1駒1ノードです。 |

升ノードと持駒ノードは局面によらず固定IDです。駒ノードの数は局面ごとに変わります（平手は40）。

### 辺の種類

| 種類 | 始点 → 終点 | 意味 |
| --- | --- | --- |
| Occupy | 駒 → 升 | 駒がその升に居る |
| Attack | 駒 → 升 | 一手の利きで届く、空または敵の駒の升（桂・歩・銀・金系・玉・馬の縦横・龍の斜め） |
| Sliding | 駒 → 升 | 飛び筋（香・角・飛・馬の斜め・龍の縦横）で届く升。最初の駒で止まり、その升を含めます |
| Defense | 駒 → 駒 | 利きで届く味方の駒（守り） |
| Hand | 持駒 → 升 | 持駒が1枚以上ある色について、空の升（打てる候補） |

### 規則と既定の判断

- 利きの向きは Core の `engine/src/attack.cpp` と同じです。先手の前進は段が減る向き、後手は段が増える向きです。
- 利きは擬似合法です。王手放置などの合法性は見ません（#404）。
- Hand 辺は打ち歩詰め・二歩・行き所のない駒を考慮しません。打てる候補の絞り込みは本関数の対象外です（#404）。持駒の種類ごとの区別はしません（色単位）。理由は、種類ごとにすると局面ごとに辺の数が変わるうえ、合法性を考慮しない段階では情報を増やさないためです（#404）。
- 飛び筋の止まり方、守りの扱い（味方の駒で止まり、その駒を Defense で結ぶ）は、Core の `is_square_attacked` と全81升・両色で一致することを試験で確かめています。

## 完了条件の達成状況（Issue #404 の Acceptance）

| 完了条件 | 状態 | 根拠・残り |
| --- | --- | --- |
| shared Rin GraphSchema | 未達（暫定） | #403 未着。`NodeKind`・`RelationKind` は暫定。#403 後に置換 |
| CNN branch | 未達 | 学習基盤（Policy/WDL）未着 |
| GNN branch | 未達 | メッセージパッシングは未実装。関係グラフの構築のみ |
| square alignment | 部分達成 | 升IDを Core の添字と一致させた（関係グラフ、試験あり）。CNN 側の配置との接続は未実装 |
| gated fusion | 達成（部品） | `SquareGatedFusion`。試験あり |
| Policy/WDL | 未達 | 学習基盤未着 |
| CNN/GNN ablations | 未達 | 学習・対局 runner 未着 |
| FusionGain | 達成（関数） | `fusion_gain`。対局結果の供給は未着 |
| disagreement dataset | 部分達成 | 記録の判定まで。保存先は未実装 |
| GTX1080 benchmark | 未達 | 実測は学習・推論の runner 未着のため未実施 |
| Raw/Integrated/Full | 未達 | 対局の枠組み未着 |
| Pure/Reference | 未達 | 参加者 Registry 未登録 |
| Yukina Dashboard | 未達 | #323 の GUI 未着 |

## 仕様不足（推測せず未決のまま残すもの）

- 関係の種類の正式な集合（Rin GraphSchema）: #403 の本文と schema が main に無いため、本文書の5種類は暫定です。
- 持駒ノードの粒度（色単位か、駒種単位か）: Issue 本文に記載がありません。本実装は色単位です。
- 合法性を考慮した Hand 辺・Attack 辺の扱い: Issue 本文に記載がありません。本実装は擬似合法です。
- 融合後の出力次元（D=192）と CNN 次元の接続方法: 提案値のみで、射影層の仕様がありません。
- Disagreement の保存形式と上限: 保存先の仕様がありません。

## 検証

- `kadoka_yukina_relation_graph_test`: 平手の節点数と辺の数、升IDの配置、飛び筋の長さと止まり方、馬・龍の利き、歩の向き（手番ごと）、持駒の辺、Core の `is_square_attacked` との全81升・両色の一致（4局面）を確かめます。
- `kadoka_yukina_fusion_test`: 既存のゲート融合・FusionGain・不一致記録の試験です。
