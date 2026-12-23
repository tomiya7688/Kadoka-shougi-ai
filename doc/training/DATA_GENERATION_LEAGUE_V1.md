# データ生成リーグ v1

- 目的: 公式リーグとは別に、軽量な評価関数・ランダマイザー・特殊な生成方針の60参加者で、有用な棋譜を大量に作るデータ生成リーグの全体設計を定めます。
- 状態: 提案（設計のみ。実装と実測は未実施です）
- 最終確認日: 2026-12-23
- 親ページ: [教師データの出所と過学習の防止 v1](TRAINING_DATA_SOURCES_V1.md)
- 関連: [参加者仕様](DATA_GENERATION_PARTICIPANTS_V1.md)、[生成ジョブと品質](DATA_GENERATION_QUALITY_V1.md)、[専門戦型と分岐の生成](DATA_GENERATION_SPECIALTY_V1.md)、Issue #500

> **この文書は日本語正本です。**

## 要約

データ生成リーグは、勝率を最大化する公式リーグとは別に、CPU時間あたりの有用な非重複局面と、戦型・戦術・結果の多様性（coverage）を最大化する棋譜生成の仕組みです。

- 参加者は60個体です。基本48個体は、12の評価器 family に4つの選択プリセットを組み合わせたものです。特殊12個体は、定跡の逸脱、犠牲、反撃などの生成方針を持ちます。
- 参加者は学習を必須としない軽量な設定個体です。公式リーグの参加者数には加算しません。
- 生成した棋譜は、既存の対局履歴、Dataset Registry、Dataset Recipe に出所（provenance）付きで接続します。
- 生成者の着手は正解ラベルではありません。品質は、独立した軽量検査と層化サンプルの強い教師による再評価で判定します。
- 生成側でデータを採用・不採用に決めません。各公式AIの recipe に、品質と出所を渡します。

## 範囲

- 対象: 60参加者の構成と ID 規則、共通の着手契約、対局配分の大枠、依存先、実装順、完了条件、承認が必要な値。
- 対象外（子文書）:
  - 評価特徴、尺度校正、選択器 R0〜R3、特殊12個体の判定規則は [参加者仕様](DATA_GENERATION_PARTICIPANTS_V1.md) に書きます。
  - 生成ジョブ、品質の軸、需要連動、寄与測定、派生棋譜の分割は [生成ジョブと品質](DATA_GENERATION_QUALITY_V1.md) に書きます。
  - 専門戦型の対策棋譜と、長期戦・代替手の分岐は [専門戦型と分岐の生成](DATA_GENERATION_SPECIALTY_V1.md) に書きます。
- 対象外（別作業）: 外部棋譜の取得先の一覧（ライセンス確認後）、公式AIの学習器の選定、60個体の増減（pilot の結果による別承認）。

## 参加者構成

| 区分 | 参加者（ID の token） | 数 | 役割 |
| --- | --- | --- | --- |
| 基本（評価器 family） | `dg_material`、`dg_king_safety`、`dg_mobility`、`dg_control`、`dg_tactical`、`dg_balanced`、`dg_attack`、`dg_defense`、`dg_promotion`、`dg_development`、`dg_drop`、`dg_endgame` | 12 family × 4 プリセット = 48 | 固有の特徴を強めた軽量評価で、多様な手を作る |
| 特殊 | `dg_opening_mix`、`dg_opening_break`、`dg_sacrifice`、`dg_counterattack`、`dg_exchange`、`dg_contact_avoid`、`dg_comeback`、`dg_conversion`、`dg_rare_move`、`dg_disagreement`、`dg_frontier`、`dg_weight_mix` | 12 | 特定の生成方針（定跡、犠牲、反撃など）を持つ |
| 対照（60 に含めない） | uniform random、balanced 決定論、既存 RandomAvoid（[#207](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/207)） | 別枠 | 品質と多様性の比較に使う |

- 4 プリセットは、R0（argmax）、R1（softmax、狭い帯）、R2（softmax、広い帯）、R3（重大悪手を除いた一様抽出）です。詳細は [参加者仕様](DATA_GENERATION_PARTICIPANTS_V1.md#選択プリセット) に書きます。

### ID 規則

- 表示用の名前は `dg_<family>_r<0..3>`（基本）と `dg_<name>`（特殊）です。この名前は設定の label として保存します。
- 正式な ID は、[競技個体 Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md) の `sha256:` ID です。設定の内容から計算するため、同じ設定は同じ ID になります。
- 決めた値: `kind` は `experimental`、`layer` は `raw`、`family` は `dg_<family>` とします（特殊は `dg_<name>`）。根拠は、学習を必須としない軽量個体であり、既存の enum の中で統合や full の層を使わないことです。確定は承認時に行います（#500）。
- 設定 hash は [Kadoka Best 構成 manifest v1](../ai/KADOKA_BEST_MANIFEST_V1.md) と同じ正規化とハッシュ規則を使います。

## 共通の着手契約

全参加者は次の順で手を決めます。

1. Core で合法手を列挙します。
2. 軽量特徴で全合法手を静的に評価します。
3. 上位候補と危険・犠牲候補に、浅い相手応手の検査を行います。
4. 選択器（プリセット）で1手を選びます。
5. 合法性を確定して返します。

共通の規則は次のとおりです。

- 証明済みの即詰みと確実な反則を区別します。浅い推定の駒損は、絶対悪手として扱いません。
- 全候補が危険な時は、最も危険の小さい合法手（least-bad）を選びます。
- 検査していない候補は `unknown` と記録します。安全と断定しません。
- 予算内に合法な fallback 手を必ず保持します。
- 再現性の基準は固定の評価回数（node 数）です。CPU 時間は別に記録します。
- 既存の `SearchLimits`、`Engine`、対局 Runtime を再利用します（[探索要求 v1](../specifications/SEARCH_REQUEST_V1.md)、[ヘッドレス対局 Runtime](../specifications/HEADLESS_MATCH_RUNTIME.md)）。
- 重い外部エンジンは、対局中に必須にしません。
- 千日手、連続王手、終局は、元の履歴を使って既存の裁定で判定します（[千日手の裁定](../specifications/REPETITION_ADJUDICATION.md)）。

## 対局配分の大枠

- 60 体の組合せは 1770 ペア（60 × 59 ÷ 2）です。先後を入れ替えると 3540 局/seed になります。
- 自己対局の 60 局を追加すると、3600 局/seed になります。
- 初期は均等に対戦させます。次に、戦型、進行度、持駒、玉の危険、評価差、rare cell の不足に応じて配分を変えます。各 family の最低 quota は維持します。
- 開始局面の配分は、初期案として通常 70%、序盤 prefix 20%、archive からの分岐 10% です（#500。pilot の後に承認します）。
- 生成の CPU 配分は、通常 70%、公式AIの需要 20%、探索 10% です（#500。開始局面の配分とは独立です）。

## 依存と実装状況

| 部品 | 状態 | 依存と備考 |
| --- | --- | --- |
| 競技個体 Registry | 実装済み（[PARTICIPANT_REGISTRY_V1](../ai/PARTICIPANT_REGISTRY_V1.md)） | 60 個体の登録と ID 生成に使う |
| 着手選択器（argmax、top-k、randomizer） | 実装済み（[MOVE_SELECTOR_V1](MOVE_SELECTOR_V1.md)） | R1〜R3 の softmax と一様抽出は未実装（依存: 選択器の拡張、#500） |
| 軽量特徴 M、K、U、C、T、A、P、D、H、E | 未実装（依存: 既存評価器の照合と尺度校正 fixture、#500） | 既存評価器があれば再利用する |
| 相手応手 1ply の検査 | 未実装（依存: 合法手列挙と `SearchLimits` の接続） | 未検査の候補は `unknown` と記録する |
| 局面 descriptor と cell archive | 未実装（依存: [#228](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/228) の cell 定義） | rare_move、frontier、cell 増分の前提 |
| 頻度 snapshot | 未実装（依存: 局面 descriptor の確定） | 希少性は snapshot 基準で比べる |
| 並列の先後ペア headless runner | 未実装（依存: [ヘッドレス対局 Runtime](../specifications/HEADLESS_MATCH_RUNTIME.md) の並列化） | 中断と再開は job key で行う |
| 生成ジョブの commit と重複排除 | 未実装（依存: [Dataset Registry v1](DATASET_REGISTRY_V1.md)） | 詳細は [生成ジョブと品質](DATA_GENERATION_QUALITY_V1.md) |
| 生成棋譜の recipe 接続 | 未実装（依存: [Dataset Recipe Resolver](../specifications/DATASET_RECIPE_RESOLVER.md) への出所の追加、#428） | 公式AI ごとの recipe は各 AI の設計に従う |
| 親単位の train、validation、test 分割 | 未実装（依存: [Dataset Splitter v1](DATASET_SPLITTER_V1.md) はゲーム単位のため、親 ID による分割の追加） | 派生棋譜の漏洩を防ぐ |
| 需要連動（DemandSpec） | 未実装（依存: 各公式AI の需要仕様） | 詳細は [生成ジョブと品質](DATA_GENERATION_QUALITY_V1.md) |
| 専門戦型の定義 | 未実装（依存: 各専門AI の確定設計） | 生成側では戦型を独自に定義しない |

## 実装順と状態

| 順 | 内容 | 状態 | 依存 |
| --- | --- | --- | --- |
| 1 | 既存評価器、selector、registry の照合。共通設定 schema と fixture | 未着手 | なし |
| 2 | 12 family × 4 プリセットの登録。先後ペアの headless runner | 未着手 | 1 |
| 3 | 特殊12個体、archive と頻度 snapshot、対局配分 | 未着手 | 2、#228 |
| 4 | provenance、重複、品質レポート、Dataset Recipe への接続 | 未着手 | 3、Dataset Registry |
| 5 | pilot。CPU 効率、多様性、下流の学習比較。設定の確定 | 未実施 | 1〜4、承認 |

## 完了条件

Issue #500 の完了条件を、次のとおり書き移します。

- [ ] 60 設定の登録、再現性、合法性（[参加者仕様](DATA_GENERATION_PARTICIPANTS_V1.md)）
- [ ] 全 family の固有特徴が着手分布に反映される fixture（[参加者仕様](DATA_GENERATION_PARTICIPANTS_V1.md#評価特徴)）
- [ ] 先後ペア、中断再開、履歴の復元、重複排除（[生成ジョブと品質](DATA_GENERATION_QUALITY_V1.md#生成ジョブ)）
- [ ] 品質、多様性、速度のレポート（[生成ジョブと品質](DATA_GENERATION_QUALITY_V1.md#品質の軸)）
- [ ] source 別の学習選択と、外部教師を絶対化しないこと（[生成ジョブと品質](DATA_GENERATION_QUALITY_V1.md#保存と出所)）
- [ ] pilot での対照比較、閾値と配分の承認（[生成ジョブと品質](DATA_GENERATION_QUALITY_V1.md#寄与測定)）

上の項目はすべて未達です。実装と pilot の後に、チェックを入れます。

## 承認が必要な値（#500）

次の値は、既存の類似実装の桁に合わせた初期案です。実測または校正の後に承認します。

| 値 | 初期案 | 承認の条件 |
| --- | --- | --- |
| R1〜R3 の帯と温度 | R1 は Δ0.5 / T0.2、R2 は Δ1.5 / T0.7、R3 は Δ3.0 | 正規化 score を歩1相当に校正できた時だけ適用する。未校正の時は R1〜R3 を起動しない |
| 検査の予算 | 上位8手に1ply、危険・犠牲候補は最大4手を追加 | pilot で、固定の評価回数とhard deadline を決める |
| 開始局面の配分 | 通常70%、序盤 prefix 20%、archive 分岐10% | pilot の後 |
| CPU 配分 | 通常70%、需要20%、探索10% | pilot の後 |
| 品質の閾値 | 未設定 | 実測の後（Issue #500 で承認） |

## 判断記録

- 基本48個体の正式 ID は、family の名前ではなく設定 hash から作ります。根拠は、既存の Registry の規則（同じ設定は同じ ID）に合わせるためです。
- 全データを全 AI に入れる学習は避けます（[D-23](../development/USER_DIRECTIVES.md)）。生成データは recipe ごとに選びます。
- 生成リーグは、公式リーグと分けて管理します（[D-48](../development/USER_DIRECTIVES.md)）。

## 関連文書

- [教師データの出所と過学習の防止 v1](TRAINING_DATA_SOURCES_V1.md)
- [リーグ多様性メトリクス](../specifications/LEAGUE_DIVERSITY_METRICS.md)
- [悪手ラベル生成器 v1](BAD_MOVE_LABEL_GENERATOR_V1.md)
- [Preset と公式 AI の契約](../ai/PRESET_CONTRACT_V1.md)
- [定跡の候補供給（Opening Provider）](OPENING_PROVIDER_V1.md)
- [ノットマイナス v1](../ai/tree/NOT_MINUS_V1.md)（Random Family の比較）
