# 案山子のユキナ v1（CNN・GNN 融合の部品）

- 目的: Issue #404（案山子のユキナ: CNNの盤面形状とGNNの関係表現を融合する強豪 Hybrid AI）の設計と、完了条件ごとの達成状況を定めます。
- 状態: CPU推論・着手決定・診断まで実装（学習、GPU推論、GUI画面は未接続）
- 最終確認日: 2026-12-28
- 関連文書: [シーソー v1](SEESAW_V1.md)（同じ Core 局面を使う参照 AI）、[AI 構成 Build Queue](../development/AI_BUILD_QUEUE.md)（#404 の位置づけ）

## 要約

案山子のユキナは、9x9 の CNN 枝と、盤面の関係グラフを読む GNN 枝を並列に持ち、同じ升の特徴を升ごとのゲートで融合して Policy/Value を出す Hybrid AI です。単なるアンサンブルではなく、着手前に内部表現を融合して共同で判断することを目指します。

実装したのは、関係グラフ、CNN 枝、GNN 枝、升整列ゲート融合、Policy/WDL、単独枝の ablation、FusionGain、不一致データ、参加者登録、Dashboard 用 JSON、CPU の推論時間計測です。重みは seed から作る未学習の値なので、棋力は示していません。

## 目的と非目標

- 目的: CNN と GNN の内部表現を同じ升で整列して融合し、同予算で単独枝より強いことを示せる構成を作ること（#404）。
- 非目標: 片方の枝だけで強くなる構成（片方の形骸化）。勝率のみを根拠にした設計変更。
- 既定値: 次元（CNN 128ch、GNN D=128、融合 D=192）は Issue 本文の初期設定の提案値です。実測前のため、`yukina_fusion.hpp` の定数として置き、実測後に見直します（#404）。

## 依存先と未接続の口

| 依存先 | 未接続の内容 | 接続する口 |
| --- | --- | --- |
| 熊のリン GraphSchema（#403、main に無い） | 共有スキーマへの差し替え。フォークはしません | `RelationGraph`・`NodeKind`・`RelationKind`（暫定） |
| 学習基盤と重み形式（main に無い） | 学習済み重みの読み込み、branch dropout | `YukinaNetwork` の重み列 |
| 対局 runner の結果 | 同予算・固定時間のレーティング | `fusion_gain`・`yukina_dashboard_json` の `ratings` |
| GPU 推論 backend | GTX1080 の実測 | `LatencySplit` と `kadoka_yukina_benchmark` |
| Dashboard 画面（#323）、Merry（#16） | 表示とルーティング | `yukina_dashboard_json`・`Evaluation` |
| 行動の共有符号化（main に無い） | Policy 出力の共有 index | 着手は USI 文字列 |

## ネットワーク（`network.hpp`）

- 入力の向き: 手番側が下段に来るように盤面を 180 度回し、駒と持駒を自他で表します。先後で同じ重みを使えます（反転の試験あり）。
- CNN 枝: 43 面、3x3 の stem と残差ブロック。既定は 128ch x 6 です。
- GNN 枝: ノード特徴 29 次元。関係 5 種を順方向と逆方向に分け、受け手ごとの平均を関係別の重みで足します。既定は D=128 x 4 層です。逆方向を加える理由は、升から駒へ情報が戻らないと駒ノードが周囲を知れないためです。
- 非升ノード: 辺で升へ伝える方式と、駒・持駒ノードの attention pool を全升へ足す方式を `NonSquarePooling` で比べます。
- 融合: 両枝を D=192 へ射影します。`Fusion`（升ゲート、本命）、`Late`、`CnnOnly`、`GnnOnly` を選べます。
- Late の定義: 両枝の全升平均を結合した 1 本のベクトル `z` と、学習対象の升位置ベクトル `p_s` の積 `z * p_s` を升特徴にします。升ごとに枝を混ぜる案は Fusion との差が消え、平均をそのまま使う案は着手を区別できないため退けました。Cross fusion（案 C）は v0 の本命でなく完了条件にも無いため作っていません。
- Policy/WDL: 合法手だけを対象に、移動元と移動先の升特徴の内積と駒種・成り・打ちの偏りを softmax します。WDL は全升平均から出します。
- 枝の欠損: 融合方式で片方が使えなければ残りの単独枝へ切り替え、`fallback` を立てます。両方無ければ例外です。
- 着手決定 `decide`: 単一局面の推論が基本です。`search_width` があれば Policy 上位の手を子局面の `勝ち - 負け`（相手から見た値を反転）で比べ、詰みは勝ちにします。停止理由は完了・上限・取消・合法手なしです。上限や取消では、そこまでの最良手を返します。履歴に依存する千日手は見ません（#404）。

## 参加者・不一致データ・Dashboard（`report.hpp`）

- 参加者: #317 の Pure 4 件と ablation 3 件（Reference として扱います）を Raw / Integrated / Full の 3 層で Registry に登録します（21 個体）。family は `yukina_pure` と `yukina` です。層ごとの挙動の差は #382 の探索統合で決まるため、今は同じ推論を使い、設定 hash で区別します（#404）。
- guided search の参加者は上位 8 手の読み直し、dual branch の参加者は `Late` を使います。8 は実測前の提案値です（#404）。
- 不一致データ: CNN 単独と GNN 単独の最善手が違う局面を、局面キーの重複なしで集めます。保存形式は版の行と 3 欄の TSV です。
- Dashboard JSON（`kadoka.yukina_dashboard.v1`）: 3 方式の最善手・WDL・融合との全変動距離、ゲート heatmap、両枝の升ごとの差、関係の寄与、区間時間、FusionGain（無ければ null）を出します。

## CPU の推論時間（参考値）

2026-12-28、クラウドの CPU 1 コア、Release、平手、3 回平均の値です。CNN 1588 ms、GNN 318 ms、融合 88 ms、Policy/WDL 0.2 ms でした。最適化していない素朴な実装の値で、GTX1080 の値ではありません（#404）。

## 升整列ゲート融合（実装済み）

`SquareGatedFusion` は、81 升の配置（升ID順、升あたり `dim` 個、行優先）を入力とします。ゲートの重みは `dim` 行 x `2dim` 列で、列は CNN 特徴の後に GNN 特徴を並べた順です。

- 飽和: バイアスを大きくすると CNN 枝だけを、小さくすると GNN 枝だけを使います（試験あり）。
- 不正入力（次元0、大きさの不一致、非有限値）は `std::invalid_argument` で拒否します。

## FusionGain と不一致記録（実装済み）

- `fusion_gain`: `Rating(Yukina) - max(Rating(CNN-only), Rating(GNN-only))` を返します。正なら融合が単独枝の最良を上回ります。同予算での比較が前提です。固定時間での比較は呼び出し側が同条件にします（#404）。
- `make_disagreement_record`: CNN 枝と GNN 枝の最善手（USI 形式）が異なる局面を1件の記録にします。どちらかが候補を持たない場合は判定しません。蓄積は `DisagreementDataset`、保存は `serialize_disagreements` が行います。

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
| shared Rin GraphSchema | 残り（接続） | #403 が main に無いため暫定定義 |
| CNN branch | 達成 | `YukinaNetwork`（未学習の重み） |
| GNN branch | 達成 | 関係別メッセージ伝播 |
| square alignment | 達成 | 両枝を同じ向きの升順へ整列 |
| gated fusion | 達成 | `SquareGatedFusion` |
| Policy/WDL | 達成 | 合法手の Policy と WDL（未学習） |
| CNN/GNN ablations | 達成 | `FusionMode`、関係の除去 |
| FusionGain | 達成 | `fusion_gain`。対局結果の供給は接続 |
| disagreement dataset | 達成 | 収集・重複除外・保存と復元 |
| GTX1080 benchmark | 残り（接続） | CPU の計測のみ。GPU backend が無い |
| Raw/Integrated/Full | 達成（登録） | 層別の個体 ID。層ごとの挙動差は #382 の接続 |
| Pure/Reference | 達成 | Registry 登録と推論の切り替え |
| Yukina Dashboard | 達成（データ） | JSON 出力。画面は #323 の接続 |

## 仕様不足（推測せず未決のまま残すもの）

- 関係の種類の正式な集合（Rin GraphSchema）: #403 の本文と schema が main に無いため、本文書の5種類は暫定です。
- 持駒ノードの粒度（色単位か、駒種単位か）: Issue 本文に記載がありません。本実装は色単位です。
- 合法性を考慮した Hand 辺・Attack 辺の扱い: Issue 本文に記載がありません。本実装は擬似合法です。Policy は合法手だけを使います。
- 不一致データの件数の上限: 指定が無いため設けていません。

## 検証

- `kadoka_yukina_relation_graph_test`: 平手の節点数と辺の数、升IDの配置、飛び筋の長さと止まり方、馬・龍の利き、歩の向き（手番ごと）、持駒の辺、Core の `is_square_attacked` との全81升・両色の一致（4局面）を確かめます。
- `kadoka_yukina_fusion_test`: 既存のゲート融合・FusionGain・不一致記録の試験です。
- `kadoka_yukina_network_test`: 4 方式の出力と決定性、枝の欠損、関係と pooling の切り替え、先後反転、停止理由、1 手詰め、参加者登録、不一致データの保存と復元、Dashboard JSON を確かめます。
