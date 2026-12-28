# MuZero / World Model の Preset 設計（Issue #221）

- 目的: MuZero 系（learned latent dynamics と planning を組み合わせる手法）の Raw Model、探索、Engine 接続、比較方法と、Preset 契約（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)）への登録を定めます。
- 状態: 参照実装あり（3部分の分離、潜在探索、Engine 接続、比較対局）。長時間学習での強さの評価は未実施（#221）。
- 最終確認日: 2026-12-28
- 関連文書: [PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)、[Trainer v1](../training/TRAINER_V1.md)

> 要約: representation / dynamics / prediction を別々のインターフェースに分けた Raw Model（`tools/muzero`）を、Core の `Engine` に接続します。比較基準は、同じ representation と prediction を実局面に使う既知ルール探索です。`muzero` は内蔵カタログ（`preset_cli`）にも登録します。仮の値には #221 を付けます。

## 出典と決めた根拠

Issue #221 の本文は、目的（latent dynamics で reward / policy / value を予測し探索と組み合わせる）、完了条件（3部分の分離、Full Engine 接続、既知ルール search との比較）、対象の適性（Shougi / Chess / Othello は研究比較、Tetris は実験、Mahjong は追加設計）だけを示します。入出力・設定値・対応ゲームは「本文に記載なし」です（[ISSUES_251-203](../ai_catalog/ISSUES_251-203.md) の #221）。設計書（doc/ai の個別ページ）も未作成です。

このため、次の順で決めました。

1. 手法名と目的: Issue #221 の表題と本文の目的を使う。
2. 設計書: 該当する個別設計は無いため、既存の Preset 契約（PRESET_CONTRACT_V1）を正本とする。
3. 既存の登録例: `tools/preset_catalog/cli/preset_cli.cpp` の `builtin_catalog` にある `mcts-puct` と同じ形（manifest + 軽量 config + 重い config）で登録する。

## 登録の内容

| 項目 | 決めた値 | 理由 |
| --- | --- | --- |
| id | `muzero` | 既存の Technique ID（`alpha-beta`、`mcts-puct`）と同じく手法名の小文字・ハイフン形式にする。Named Official AI の ID（`official-` 始まり）とは分ける |
| version | `1` | 既存の登録例と同じ |
| kind | `technique` | Preset 契約で、登録できるのは technique のみ（`register_preset` の検査） |
| compatible_games | `shogi` | 対象ゲームの決定は Issue 本文に無い。現在の内蔵カタログの対応ゲーム（shogi）と同じにする。他ゲームへの拡張は #221 の追加設計で決める |
| required_capabilities | `legal_moves`、`position_encoding` | 計画（planning）は合法手の列挙を使い、representation は局面の符号化を使う。`mcts-puct` と同じ組み合わせ |
| learning | `trainable` | MuZero の representation / dynamics / prediction は学習で得る。`mcts-puct` と同じ扱い |
| config（軽量） | `{"simulations":50,"unroll_steps":3,"latent_size":64}` | 仮の値（#221）。本文に値が無い。同じ行に #221 を書く |
| heavy_config | `{"simulations":800,"unroll_steps":5,"latent_size":256}` | 仮の値（#221）。`simulations` は `mcts-puct` の `playouts` と同じ役割。同じ行に #221 を書く |

学習の注意: `preset_cli train muzero ...` は Trainer v1 の統計を保存するだけで、MuZero のネットワークを学習しません（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md) の「未実装」と同じ扱い）。

## Raw Model と探索の仕様

| 項目 | 仕様 | 比べた案と理由 |
| --- | --- | --- |
| 分離 | `RepresentationModel`、`DynamicsModel`、`PredictionModel` の3インターフェース。参照実装 `ReferenceModel` は3つを1層の線形変換で持ちます | 1つの推論関数にまとめる案は、部分ごとの差し替えができないため退けました。深いネットワークは CPU の参照実装には重いため、後から差し替えます |
| 観測 | 手番側から見た 81升×駒14種×敵味方と持ち駒の疎な特徴（後手番は盤を180度回します） | 先後別の観測は、同じ形を2回学ぶ必要があるため退けました |
| 行動 | 移動元（升81＋打ち駒7）、移動先81、成り2の組。logit は3要素の和です | 組ごとの出力（約1.4万）は、参照実装には大きすぎるため退けました |
| 潜在探索 | 根は実際の合法手だけ。内部節点は行動空間全体の方策上位 `max_children` 件で、ルールを呼びません | 内部でも合法手を生成する案は、dynamics の比較にならないため退けました |
| 報酬と価値 | 終局させた手の報酬を ±1、終局局面の価値を 0 とします。親から見た Q は「報酬 − 子の価値」です。割引率は 1 です | 終局局面の価値も ±1 にする案は、結果を二重に数えるため退けました |
| 探索の Q | 勝敗の範囲が既知なので、Q を [-1,1] から [0,1] へ写し、未訪問は 0.5 とします | 木で観測した最小値と最大値で正規化する案は、未学習の小さな差が広がり、未訪問の手を展開しなくなるため退けました（1手詰めの試験で確認） |
| 学習の単位 | `TrainingSample`（開始局面の観測と、深さ `unroll_steps` までの実手順）。価値の二乗誤差、合法手上の方策の交差エントロピー、報酬の二乗誤差を SGD で同時に更新します | EfficientZero の一貫性損失と reanalyze は、本文の完了条件に無いため入れていません |
| Engine 接続 | `PlanningEngine`（`kadoka::shogi::Engine` の派生）。`node_limit` は展開回数、`time_limit` は時間上限です | 専用の探索窓口を作る案は、既存の対局系から使えないため退けました |
| 既知ルール探索 | 同じ `PlanningEngine` で dynamics を渡さない形です | alpha-beta を基準にする案は、評価と探索の両方が変わるため退けました。`play_match` は任意の `Engine` を受けるので、追加の比較もできます |

`max_children`=32、`c_puct`=1.25、学習率 0.01、比較 CLI の局数などは仮の値です（#221）。

## 比較方法

`muzero_compare`（`--games`、`--simulations`、`--latent`、`--unroll`、`--train-games`、`--epochs`、`--max-ply`、`--seed`）は、自己対局で参照モデルを学習し、潜在探索と既知ルール探索を対局させます。2局ごとに同じランダム開始手順（4手）で先後を入れ替えます。出力は勝ち数、引分、1手あたりの展開回数と秒です。

小規模な実測（2026-12-28、`--games 4`、他は既定値、1コア指定、他の処理も動く環境）は次のとおりです。

| 探索 | 勝ち（4局、引分4） | 1手の展開回数 | 1手の秒 |
| --- | --- | --- | --- |
| 潜在探索 | 0 | 50 | 0.080 |
| 既知ルール探索 | 0 | 50 | 0.053 |

この規模では全局が引分で、強さの差は分かりません。参照実装の潜在探索は、展開ごとに行動空間全体を採点するため、ルール探索より遅くなりました。

## 実装範囲

| 完了条件（#221） | 状態 |
| --- | --- |
| representation / dynamics / prediction を分離する | 実装済み |
| Full Engine 探索と接続する | 実装済み（`Engine` 派生） |
| 既知ルール search と計算効率・強さを比較する | 比較の仕組みは実装済み。強さの結論は長時間学習の後に出します（#221） |
| 内蔵カタログへの登録と CLI 表示 | 実装済み |

未接続の口は1つです。`preset_cli train muzero` は Trainer v1 の統計を保存するだけで、`ReferenceModel::train` を呼びません。共通 Trainer（#211）で接続します。

## 他の手法との関係

- 他の手法の登録（#232、#229、#230、#244、#245、#241）は、この設計の対象外です。
- #226（DreamerV3 型）と #331（潜在 World Model の公式 AI）は、World Model の別の系統です。今回は扱いません。
- 「まだない世界」（#301）は公式 AI です。この Preset を使う必要はありません（PRESET_CONTRACT_V1 の「World Model は誰でも使える」に従う）。

## 未解決事項（#221）

1. 仮の値（Preset の設定と上記の値）の調整。
2. 長時間学習での強さの比較。潜在探索の内部節点は、千日手と反則を知りません。
3. 重みの保存と読込（Preset checkpoint への対応）。
4. 対応ゲームの追加（Chess、Othello、Tetris、Mahjong）。`Action` と観測はゲームごとに定義し直します。

## 検証

- `muzero_test`（分離、学習、Engine 接続、比較対局）。
- `preset_cli show muzero` と `preset_cli show muzero --heavy` が成功すること（CTest の `preset_cli_muzero_test`、`preset_cli_muzero_heavy_test`）。
- 文書の検査: `python3 tools/check_docs.py doc`、`python3 tools/check_links.py doc/ai/MUZERO_PRESET_V1.md`。
