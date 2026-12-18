# タダシサノウタ v1（合法・違法の反応だけで行動を学ぶ研究 AI）

- 目的: 駒の動きや禁則を教えず、審判の合法・違法の二値だけで行動の重みを学習させる仕組みを定めます。
- 状態: 実装中（Issue #318。第一段の縦切り実装。完了条件の一部のみ達成）
- 最終確認日: 2026-12-18

> 要約: タダシサノウタは、方策モデルが盤面から候補手を提案し、審判（Core の合法手判定）が合法なら +1、違法なら -1 を返す閉ループで学習します。学習の入力は盤面の駒識別・持ち駒・手番だけで、駒の動きや禁則、合法手一覧、勝敗、評価値は与えません。v1 の実装は、審判の窓口、行動語彙、観測、方策モデル、二値報酬の学習器、評価（提案の合法率・precision・recall・種類別）、checkpoint の保存・読込・リセットまでです。リーグ接続、反事実・OOD の検査、稀なルールの検査、安全フォールバックは未実装で、#318 に残します。

この文書の日本語版が正本です。

## 構成

| 部品 | 場所 | 役割 |
| --- | --- | --- |
| 審判（判定専用） | `tools/tadashi/judge/main.cpp`（`kadoka_tadashi_judge`） | JUDGE（1/0）・LIST（評価専用の合法手一覧）・PLAY（局面生成）を1行1要求で返す |
| 行動語彙 | `tools/tadashi/vocab.py` | 移動 13122（from×to×成り）と駒打ち 567 の番号と USI の相互変換 |
| 観測 | `tools/tadashi/observation.py` | SFEN から駒の識別（one-hot）・持ち駒の枚数・手番のベクトル（2364 次元）を作る |
| 環境 | `tools/tadashi/env.py` | 学習用の `TrainingEnvironment`（JUDGE の 1/0 のみ）と評価用の `EvalOracle`（LIST・PLAY）を分ける |
| 方策モデル | `tools/tadashi/model.py` | 多層パーセプトロン。デバイスは CUDA があれば使い、無ければ CPU |
| 学習器 | `tools/tadashi/trainer.py` | 候補手の抽出、二値報酬、局面ごとの平均を基準にした方策勾配、checkpoint |
| 評価器 | `tools/tadashi/evaluate.py` | 抽出した候補の合法率、合法手一覧との precision・recall、種類別の合法率 |
| 実行入口 | `tools/tadashi/run.py` | 局面供給、未学習の評価、学習、checkpoint の保存と読み直し、評価、metrics.json |
| manifest | `tools/tadashi/tadashi_sanouta_v1.manifest.json` | 公式 AI の宣言（入力・報酬・禁止する報酬源・League の状態） |
| 検査 | `tests/tadashi_test.py`（ctest の `tadashi_test`） | 語彙、観測、審判、報酬、学習、checkpoint、評価の検査 |

## 学習と評価の分離

- モデルへ渡すのは観測ベクトルと、審判の 1/0 だけです。`TrainingEnvironment` は `judge_batch` と `close` 以外の公開メソッドを持ちません（テストで確認）。
- 合法手一覧（LIST）は、評価の正解と局面生成にだけ使います。`EvalOracle` は学習器に渡しません。
- 局面は、平手から合法手をランダムに進めて作ります（環境側の処理）。学習用と評価用は別の乱数の種を使い、評価は学習に使わなかった局面で行います（未見局面の最小版）。
- 報酬は `reward_from_bit(bit)` だけで作ります。引数は 1 つで、勝敗・駒得・評価値は受け取りません。

## Issue #318 の完了条件との対応

| 完了条件 | 状態 | 実装箇所・根拠 |
| --- | --- | --- |
| 公式 AI manifest | 達成（League 登録は別行） | `tools/tadashi/tadashi_sanouta_v1.manifest.json` |
| explicit rule feature なしの model input | 達成（Level 1 のみ。Level 2 の座標補助は未実施、#318） | `observation.py`、`rule_features: []`、`test_no_rule_argument` |
| legal/illegal feedback training | 達成 | `trainer.py` の `reward_from_bit`・`train_step`・`train` |
| self-generated candidate learning | 達成 | `trainer.py` の `train_step`（方策から候補を抽出） |
| legal precision + recall benchmark | 達成（抽出ベースの計測。全合法手に対する網羅は #318 後続） | `evaluate.py` の `precision`・`recall` |
| rule 別 benchmark | 部分（移動・成り・駒打ちの種類別のみ。二歩・打ち歩詰め等の個別規則は未実施、#318） | `evaluate.py` の `by_category` |
| counterfactual legality suite | 未達（#318） | 未実装。局面差分のペア生成が必要 |
| OOD / procedural suite | 未達（#318） | 未実装。学習と別の乱数の種による未見局面のみ実施 |
| rare-rule coverage | 未達（#318） | 未実装。規則別の出現数の計測が必要 |
| raw legality League mode | 未達（#318） | 未実装。League の対局接続が必要 |
| safe fallback mode | 未達（#318） | 未実装。再推論と fallback の裁定が必要 |
| raw proposal telemetry | 部分（局面ごとの集計のみ。提案 1 件ごとの記録は未実施、#318） | `run.py` の `metrics.json`（`untrained`・`trained`・`curve`） |
| League 登録 | 未達（#318） | 未実装。manifest の `league` 欄に未実装と明記 |
| emergent play metrics | 未達（#318） | 未実装。League 対局の観測が前提 |
| 勝敗を core reward へ混ぜない保証 | 達成（型と構造による保証。全経路の網羅検査ではない） | `reward_from_bit` の引数、`TrainingEnvironment` の公開メソッド、manifest の `forbidden_reward_sources`、テスト |
| pure_legality_learning_v1 | 未達（#318、#317 の方針に従う後続） | 未実装 |
| checkpoint / save / load / reset | 達成 | `trainer.py` の `save_checkpoint`・`load_checkpoint`・`reset_policy`（形式名 `kadoka.tadashi.checkpoint.v1`） |

## 設計項目（Issue 本文の残りの項目）

| 項目 | 状態 | 対応 |
| --- | --- | --- |
| 実装フェーズ 1（行動語彙・観測の契約） | 達成 | `vocab.py`・`observation.py` |
| 実装フェーズ 2（合法・違法のフィードバック環境） | 達成 | `judge/main.cpp`・`env.py` |
| 実装フェーズ 3（二値の合法性分類ベースライン） | 未達（#318）。学習器は方策勾配のみ | 分類ヘッドは未実装 |
| 実装フェーズ 4（自己生成候補の閉ループ） | 達成 | `trainer.py` |
| 実装フェーズ 5（ルールを均等にしたデータ生成） | 未達（#318）。局面は平手からのランダム進行のみ | `random_positions` |
| 実装フェーズ 6（カリキュラム） | 未達（#318） | 未実装。局面分布の段階化が必要 |
| 実装フェーズ 7〜9（反事実・OOD・稀なルール） | 未達（#318） | 完了条件の表を参照 |
| 実装フェーズ 10〜11（raw League・safe adapter） | 未達（#318） | 完了条件の表を参照 |
| 実装フェーズ 12〜13（telemetry・emergent dashboard） | 部分・未達（#318） | 完了条件の表を参照 |
| 実装フェーズ 14〜16（登録・pure 参照・cross-game） | 未達（#318、#317） | 完了条件の表を参照 |
| 拒否予算と学習曲線（v2） | 学習曲線は達成、拒否予算は未達（#318） | `metrics.json` の `curve`。予算による打ち切りは未実装 |
| 候補枯渇・同点・終局の裁定（v2） | 未達（#318） | 候補は重複ありの抽出で、枯渇の概念が無い |
| 未見駒配置・禁則別の合法提案率（v3） | 部分（種類別のみ。禁則別は未達、#318） | `by_category` |
| 生成棋譜の正解手模倣の禁止（v3） | 達成（学習経路に正解手が無い） | `TrainingEnvironment` の構造 |
| 履歴付き局面（#217）・千日手等の裁定 | 未達（#318、#217） | 局面は SFEN 1 行のみで、履歴を使わない |
| 既存 Registry・学習採用 gate の利用（v3） | 未達（#318） | 未接続 |

## 学習器の実行環境

- `tools/learning_core` は現在のリポジトリに存在しません。そのため学習器の共通部品は使わず、`tools/tadashi/model.py` が Torch を直接使い、CUDA があれば使い、無ければ CPU で動かします。
- この作業環境では CUDA が無く、GPU は未確認です（`metrics.json` の `gpu_status`）。
- 共通部品の作成は #318 の後続とします。

## 仮の値

| 値 | 既定値 | 理由 | 確定に必要な測定 | Issue |
| --- | --- | --- | --- | --- |
| 中間層の幅 | 256 | 近い既存 AI の規模を参考にした | 学習曲線と未見局面の合法率 | #318 |
| 中間層の数 | 2 | 同上 | 同上 | #318 |
| 1 更新の局面数 | 8 | 同上 | 学習の安定性 | #318 |
| 局面ごとの候補数 | 8 | 同上 | 合法の発見率 | #318 |
| 学習率 | 1e-3 | 同上 | 学習曲線 | #318 |
| 評価の提案回数 | 256 | 同上 | 推定の分散 | #318 |

## 実測（この作業環境、CPU、GPU 未確認）

同一条件（平手からのランダム進行 20 手、学習局面 64、評価局面 16（別の乱数の種）、1 更新 16 局面 × 候補 16、学習率 1e-3、200 更新、種 0）:

| 指標 | 未学習 | 学習後 |
| --- | --- | --- |
| 提案の合法率 | 0.0024 | 0.125 |
| precision（抽出ベース） | 0.0025 | 0.125 |
| recall（抽出ベース） | 0.0184 | 0.0042 |
| 移動の合法率 | 0.0051 | 0.125 |

- 学習曲線の合法率は、初期の約 0.4% から、約 80 更新で約 25% になり、その後は約 44% 付近で推移しました（抽出 16 件の集計）。
- 学習後の recall が下がったのは、候補が少数の合法手へ偏ったためです。これは完了条件「本当に合法な手を幅広く合法と認識できるか」に反する兆候で、#318 で次の検査として扱います。
- 駒打ちと成りは、学習後の提案に現れませんでした（種類別の合法率は None）。

これらは仮の条件での 1 回の観測で、性能の確定ではありません。

## 検査

- `ctest -R tadashi_test`（審判、語彙、観測、報酬、学習、checkpoint、評価）
- `python3 tools/check_docs.py doc`、`python3 tools/check_links.py AGENTS.md doc/README.md`、`python3 tools/check_shortcuts.py`、`python3 tools/check_directives.py`

## 関連

- [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)
- [手法移植の出典・ライセンス記録](../architecture/METHOD_PORTING_PROVENANCE.md)
- Issue #317（Pure / Reference 技術の AI）、#217（履歴付き局面）、#205（親 Issue）
