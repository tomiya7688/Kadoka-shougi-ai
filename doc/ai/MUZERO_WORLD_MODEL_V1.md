# MuZero / EfficientZero 系 Learned World Model（Issue #221）

- 目的: MuZero 系の learned latent dynamics を、representation / dynamics / prediction に分けて学習し、Full Engine 探索と接続して既知ルール search と比較する方式を定めます。
- 状態: 一部実装（Raw Model の境界と合成・検証、replay・教師値・unroll・損失値の純粋ロジック、#221）。学習、Full Engine 接続、既知ルール search との比較は未実装です。Preset 登録だけは別の枝にあり、本文書の対象外です。
- 最終確認日: 2026-12-25
- 関連文書: [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)、[ISSUES_251-203 の #221 項目](../ai_catalog/ISSUES_251-203.md)

> 要約: MuZero 系は、ルールそのものを再構成せず、探索に必要な reward / policy / value を潜在空間（latent）で予測する dynamics を学習します。Issue #221 の本文には、入出力の型、学習の単位、探索への接続先、比較の方法、設定値が書かれていません。潜在状態の型と学習の単位は本文書で決め（「決定した仕様（#221）」）、残りは「仕様不足（#221）」に列挙します。

この文書の日本語版が正本です。

## 完了条件（Issue #221）

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| Raw Model として representation / dynamics / prediction を分離する | 一部完了 | 3 部分の共通境界（インターフェース）と合成・次元検証を `tools/learned_world_model` に実装。潜在状態の型と学習の単位は決定済み。観測の符号化は未決（仕様不足 1） |
| Full Engine 探索と接続する | 未完了 | 接続先の Strategy 契約が未確定のため（仕様不足 3。#210 の探索 family 契約に依存） |
| 既知ルール search と計算効率・強さを比較する | 未完了 | 比較には学習済みモデルと対局基盤が必要。長時間の対局は本作業の範囲外のため（仕様不足 4、5） |

## 適性（Issue 本文）

- Shougi / Chess / Othello: ルールが既知なので、主力化ではなく研究比較の価値を持ちます。
- Tetris: learned dynamics と long-horizon planning の実験価値が高いです。
- Mahjong: stochastic / hidden information に対応する追加設計が必要です。

## 実装範囲（#221）

- 場所: `tools/learned_world_model/include/kadoka/learned_world_model/raw_model.hpp` と `src/raw_model.cpp`。試験は `tests/learned_world_model_test.cpp`（CMake の `kadoka_learned_world_model_test`）。
- 内容: `RepresentationModel`（観測 → 潜在状態）、`DynamicsModel`（潜在状態と行動 → 次の潜在状態と reward）、`PredictionModel`（潜在状態 → policy の logit と value）の共通インターフェースと、`RawModel` による合成です。`RawModel` は初期推論（representation → prediction）と再帰推論（dynamics → prediction）を提供し、観測・潜在状態・行動の範囲、戻り値の長さと有限性を検証します。
- `unroll.hpp` と `src/unroll.cpp` は、replay（`ReplayBuffer`）、教師値（`make_unroll_sample`）、展開（`unroll_model`）、損失値（`unroll_loss`）を提供します。試験は `tests/learned_world_model_unroll_test.cpp` です。
- 勾配計算と学習本体、探索（latent MCTS）、Full Engine 接続、比較は含みません。次元は `RawModelShape` の引数として与えるため、既定値は置いていません。

## 決定した仕様（#221）

Issue 本文に無いため、主担当の判断として次の案を選びました。対象は 1 人または 2 人零和で、完全情報の対局です。

| 項目 | 選んだ案 | 理由 | 退けた案 |
| --- | --- | --- | --- |
| 潜在状態の型 | 長さ `latent_dim` の平らな double の列 | 既存の実装と同じで、ネットワークの形に依存しません | 盤面形状を持つ tensor 型（使う側がまだありません）、float や量子化（学習器 #211 が決まる前の最適化です） |
| unroll の長さ K | 既定値 5（仮の値、#221） | MuZero 論文の値です | 終局まで展開（計算量が手数で増えます）、1 段だけ（多段の誤差を学べません） |
| policy の target | 探索の訪問回数を正規化した分布 | MuZero と同じで、指した手 1 つより情報があります | 指した手の one-hot、外部棋譜の手（D-47 で判断の根拠にしません） |
| value の target | 終局までの reward の和（割引なし、その局面の手番視点。相手の reward は引きます） | 盤面ゲームの勝敗と、Tetris の途中報酬を同じ式で扱えます。bootstrap 用の古いモデルが要りません | n 手先の value による bootstrap、reanalyze（学習本体が必要です） |
| reward の target | その遷移で行動した側の即時 reward。勝敗は最後の手の reward（勝ち 1、負け -1、引き分け 0） | dynamics の出力と同じ向きです | 盤面ゲームで reward を学ばない（Tetris と共通にできません） |
| 終局後の段 | value と reward は 0、policy は損失から除外。行動は呼び出し側が指定 | 論文の absorbing state の扱いです。乱数を純粋ロジックに持ち込みません | 終局で展開を打ち切る（段数がサンプルごとに変わります） |
| 損失 | policy は交差エントロピー、value と reward は二乗誤差。重みは各 1（仮の値、#221）。段 0 はそのまま、段 1 以降の和は 1/K 倍。段 0 の reward は除外 | 論文の勾配の縮小と同じ比率を損失値で表します | 再構成の損失や EfficientZero の自己教師あり損失（v1 では含めません）、categorical な value 表現 |
| replay の単位 | 終局した 1 対局。上限は対局数で、古い順に捨てます。局面の抽出は全局面から一様で、呼び出し側が通し番号を選びます | 教師値が終局を必要とします。乱数と seed を呼び出し側が管理できます | 局面単位の保持（unroll の列が切れます）、優先度付き抽出（学習誤差が必要です） |

replay の対局数の上限には、既定値を置きません。

## 仕様不足（#221）

次の仕様は未決です。

1. 観測の符号化形式: 局面から観測の列を作る方法と、既存の局面符号化（`position_encoding` capability）との対応を決める必要があります。行動の添字と policy の要素の対応も決めます。
2. 学習本体: 勾配の計算、最適化器、checkpoint は、学習器の共通 Trainer 契約（#211）が必要です。
3. Full Engine 探索への接続先: 探索 family の共通 Strategy 契約（#210）が必要です。latent 空間での探索（latent MCTS）と、実局面への検証（Full Engine での合法手確認）の境界も決めます。
4. 比較の方法: 既知ルール search（同じ budget の PUCT / alpha-beta）と比べる指標（強さ、1 手あたりの計算時間、simulation 数あたりの勝率）、対局数、seed、budget の単位を決める必要があります。
5. 設定値: 軽量と重い設定の値（simulation 数、潜在次元、replay の対局数など）は、本文に値が無いため決めていません。unroll の長さと損失の重みは仮の値（#221）で、比較実験の後に見直します。
6. 対応ゲームの順序: Shougi / Chess / Othello / Tetris のどれを先に行うかを決める必要があります。Mahjong は確率的で非公開の情報があるため、追加設計が必要です。

## 依存関係（本文と既存文書による判断）

- #210（探索 family の共通 Strategy 契約）: 接続先の契約が決まるまで、Full Engine 接続は実装できません。
- #211（学習 family の共通 Trainer 契約）: 学習器の入出力と checkpoint の形式に依存します。
- #301、#226、#331: 文書 [mada-nai](../development/gap_lists/mada-nai.md) では、World Model の扱いが研究枠と強さ枠で二重になるため、関係が未確定と書かれています。決定が必要です。
- #222（Sampled MuZero）と #232（Gumbel MuZero）は探索の比較対象ですが、本文書では依存として扱いません。

## 既存の枝の扱い

- 枝 `origin/claude/issue-221-nw13-1797794129` には、`muzero` の Preset 登録（`preset_cli` への登録と `MUZERO_PRESET_V1.md`）があります。設定値は仮の値で、#221 を同じ行に記録しています。この枝は本作業の取り込み対象（`ai-issue-221-*`）に含まれないため、取り込んでいません。取り込みの可否は主担当が決めてください。
- 本文書は main に無い設計書として新規に作成します。Preset 登録と本文書の内容が食い違う場合は、本文書を優先して直します。

## 未解決事項

1. 仕様不足 1〜6 の決定（上記）。
2. #210、#211 の契約が決まった後の、Raw Model と Full Engine 接続の設計（ADR の作成を含む）。
3. 比較実験の実施方法。学習と対局は長時間になるため、1 件ずつ順に実行し、budget を明記します。

## 検証

- 本文書の検査: `python3 tools/check_docs.py doc`、`python3 tools/check_links.py doc/README.md`。
- 実装の試験: `kadoka_learned_world_model_test`（境界と合成）と `kadoka_learned_world_model_unroll_test`（replay、教師値、展開、損失値）。学習や対局の試験は含みません。
