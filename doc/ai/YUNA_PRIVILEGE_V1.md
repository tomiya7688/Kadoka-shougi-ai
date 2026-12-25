# 神意ゼミの劣等生 ユナ: 特権 Teacher から本番 Student への契約（V1）

- 目的: 学習時だけ使える特権情報・計算量・Expert を Teacher に与え、その判断を本番で観測可能な入力だけを持つ Student へ移す仕組みの契約を定めます。
- 状態: 一部実装（Issue #316。契約と検査の層を実装。実モデルの学習と対局による強さ測定は未実施）
- 最終確認日: 2026-12-25

> 要約: ユナは、可視性クラス（DEPLOY_VISIBLE、TRAIN_PRIVILEGED、POST_GAME_ONLY、TEACHER_INTERNAL、TARGET_ONLY）を全要素に付け、本番推論の入力型 `DeployInput` を DEPLOY_VISIBLE だけから作れる型で遮断します。Teacher の判断は分布・価値・信頼度・不一致を持つ target として Student に渡し、特権の生値は渡しません。漏洩は、非本番要素を乱数化・消去したとき出力が変わるかで検査します。強さの合否は、同一の本番計算量の基準 AI に対する Elo 増分とリーク検査で判定します。数値の閾値は実測後に決めます（#316）。

この文書の日本語版が正本です。汎用の Privileged Teacher / Distillation の公開範囲は [Preset 契約](PRESET_CONTRACT_V1.md) と #302 で扱い、この文書はユナ個体の契約だけを扱います。

## 非対称性の範囲

| 特権              | Teacher にだけ与えるもの                         | Student の制約           |
| --------------- | ---------------------------------------- | --------------------- |
| 計算量（compute）    | 長い探索、多くの simulation、大きい model、複数 GPU/CPU | 本番の時間・VRAM・CPU の上限で動く |
| Expert          | 複数の公式 AI や外部エンジンの助言                      | 助言を直接要求しない（I/F で委譲のみ） |
| 再解析（reanalysis） | 対局終了後の結果、深い探索、別の候補手の評価                   | 未来の結果を本番推論に渡さない       |
| 情報（information） | 研究用の完全情報や隠れ状態（麻雀などの不完全情報ゲームのみ）           | 公開情報と自分の情報だけを使う       |

## 可視性とデータの分離

- すべての要素（特徴量・target）は `Visibility` を持ちます。
- `DeployInput` はコンストラクタを非公開にし、`bind_deploy_input` だけが作れます。`bind_deploy_input` は、要素数・順序・名前・長さ・有限性に加えて、DEPLOY_VISIBLE 以外の要素を拒否します。
- 本番モデルは `StudentModel` の `infer(const DeployInput&)` だけを受け取り、`schema()` で入力の形（モデル署名）を公開します。
- `PrivilegedSample` は、可視性タグ付きの要素、Teacher の `TeacherTarget`、来歴 `SampleMetadata` を持ちます。
- `export_deploy_only` は、本番要素だけで `DeployDataset` を作り、除外した非本番要素の件数を記録します。target と来歴は移します。

## Teacher target

`TeacherTarget` は、単一の best move ではなく次を持ちます。

| 項目           | 内容                   |
| ------------ | -------------------- |
| soft_policy  | 候補手の確率分布（合計1）        |
| value        | 手番視点の評価値（-1 から 1）    |
| wdl          | 勝・分・負の確率（合計1）        |
| confidence   | Teacher の信頼度（0 から 1） |
| disagreement | Teacher 間の不一致（0 以上）  |

蒸留損失は、`confidence / (1 + disagreement)` で重みを割り引いた、policy の KL と value の二乗誤差の重み付き和です（`distillation_loss`）。

## Student の出力と不確かさ

- `StudentOutput` は policy、value、confidence、uncertainty（0 から 1）、蒸留元の来歴、Teacher と Student の差の見積もり、上位 Expert への委譲推奨を持ちます。
- 不確かさは、方策の正規化エントロピーと Teacher 間の不一致の平均です（`student_uncertainty`）。知らない情報を断定させず、不確かさとして出します。
- 不確かさが閾値を超えたら、`should_consult_expert` が委譲を推奨します。閾値は呼び出し側が与えます。

## Expert I/F（賢者メリースライム）

- `ExpertPort::advise(const DeployInput&)` は、本番入力だけを受け取り `ExpertAdvice` を返します。
- Expert は本番入力だけを受け取るため、Expert の呼び出しも漏洩の対象外です。賢者メリースライムの実装への接続は未実装です（#316, #16）。

## Teacher 合議・再解析・curriculum

- `committee_target` は、複数 Teacher の target を `較正度 × 過去の強さ × 領域適合 × 信頼度` の重みで平均します。不一致は policy の L1 距離の半分と value の散らばりの和として残します。探索量（search_budget）は記録のみで重みには使いません。重みに使うかは実測後に決めます（#316）。
- `reanalyze_sample` は、POST_GAME_ONLY の `final_result` を持つサンプルだけを再解析できます。元の教師を来歴に残し、relabel の教師と版を追記します。入力は変えません。
- curriculum は、`target_difficulty`（方策エントロピーと不一致の和）が段階の上限以下の target だけを選びます（`select_curriculum_indices`）。上限は `curriculum_limit` で線形に広げます。開始値と終了値は呼び出し側が与えます（#316 で実測後に決める）。

## 不完全情報の belief target

- `belief_target` は、公開情報と整合する hidden state の標本だけを重みつきで平均します。整合しない標本が1つでもあれば拒否します。
- 麻雀への具体的な適用は未実装です（#316）。

## 漏洩検査

`check_privilege_leakage` は、非本番の可視性クラスごとに次を行います。

1. 値を乱数（一様分布 -1 から 1）で置き換えた試行を `trials` 回行う。
2. 値を空にする消去の試行を1回行う。
3. いずれかで出力が基準と変わったクラスを漏洩候補として記録する。

検査対象は、TRAIN_PRIVILEGED（隠れ情報）、POST_GAME_ONLY（未来の結果）、TEACHER_INTERNAL（Teacher 専用の特徴）、TARGET_ONLY です。出力の比較は完全一致です。

## 強さの合否と privilege ablation

- `privilege_ablation` は、特権なしの基準 Elo からの増分と、教師の計算時間（teacher-hour）あたりの増分を出します。構成は deep search only、committee only、post-game reanalysis only、combined teacher などを呼び出し側が与えます。
- `evaluate_strength_gate` は、次の順に判定します。
  1. リーク検査に合格していること。
  2. Student と基準 AI の両方の推論時間が本番の上限以下であること（同一の本番計算量）。
  3. Elo 増分が下限以上であること。

## 公式 AI の manifest

- `yuna_manifest` は、公式 ID `yuna` と、使う Technique ID（privileged_teacher_distillation など）と Issue 番号 316 を返します。
- `validate_manifest` は、公式 ID が Technique ID と同じ文字列でないことを検査します。Technique ID と公式 ID を分ける #302 の方針に従います。

## 完了条件の状態（Issue #316）

| 完了条件                                           | 状態  | 実装の場所または未達の理由                                                                                   |
| ---------------------------------------------- | --- | ----------------------------------------------------------------------------------------------- |
| 公式AI manifest                                  | 済   | `yuna_manifest` `validate_manifest` `manifest_to_json`                                          |
| Privilege Firewall                             | 済   | `DeployInput` と `bind_deploy_input`                                                             |
| visibility-aware dataset schema                | 済   | `PrivilegedSample` `DeployDataset` `export_deploy_only`                                         |
| deploy-only model signature                    | 済   | `StudentModel::schema` と `infer(const DeployInput&)`                                            |
| future/hidden/teacher leakage CI               | 済   | `check_privilege_leakage`。`kadoka_yuna_privilege_test` として ctest に登録され、ci.yml の Test ステップで実行される |
| privileged Teacher                             | 一部  | 契約（`TeacherTarget`、`committee_target`）のみ。探索 Teacher の接続は未実装                                     |
| deployable Student                             | 未   | 学習済みモデルがない。`StudentModel` の I/F のみ                                                              |
| rich-target distillation                       | 一部  | `distillation_loss`。実モデルでの蒸留は未実施                                                                |
| Student uncertainty                            | 一部  | `student_uncertainty` `should_consult_expert`。校正は未実測                                            |
| Teacher Committee                              | 一部  | `committee_target`。重みの実測による決定は未実施                                                               |
| post-game reanalysis                           | 一部  | `reanalyze_sample`。対局記録からの一括再解析は未実装                                                             |
| teacher-gap curriculum                         | 一部  | `select_curriculum_indices` `curriculum_limit`。閾値は未実測                                           |
| imperfect-information belief-compatible target | 一部  | `belief_target`。麻雀への適用は未実装                                                                      |
| privilege ablation benchmark                   | 一部  | `privilege_ablation`。対局による実測は未実施                                                                |
| same-deploy-compute strength gate              | 一部  | `evaluate_strength_gate`。対局の実測と閾値決定は未実施                                                         |
| AI Pool / League登録                             | 未   | 参加者 Registry（[PARTICIPANT_REGISTRY_V1](PARTICIPANT_REGISTRY_V1.md)）への登録は未実施                     |
| 賢者メリースライムExpert I/F                            | 一部  | `ExpertPort`。メリースライム側の実装への接続は未実施                                                                |
| 汎用Privileged Teacher Presetとの分離                | 一部  | `validate_manifest` で ID の混同を拒否。Preset 側の公開は #302 で扱う                                           |

## 未決事項（実測後に決める）

- 委譲の不確かさの閾値、curriculum の開始値と終了値、蒸留の損失係数、強さの合格に必要な Elo 増分の下限は、実測してから定めます（#316）。
- 教師の計算量の単位（時間・探索量）と、重みに探索量を使うかは未決です（#316）。
- GTX1080 級環境での推論時間の上限は未測定です（#316）。

## 仕様不足（#316）

未達の項目のうち、他の Issue や未決の仕様に依存して今回は実装しない項目を、依存先とともに記録します。推測の値や仮の値は置きません。

- deployable Student: 依存: 学習パイプラインで学習済みモデルを作ること。学習データと推論の契約は #498 と #500 に従う。
- privileged Teacher（探索 Teacher の接続）: 依存: 既存の Engine と Registry に探索 Teacher を接続する I/F。
- 対局記録からの一括再解析: 依存: #217 の履歴付き局面・合法手・終局判定。
- 強さの実測と閾値の決定（privilege ablation、same-deploy-compute gate）: 依存: 学習済み Student と対局実行の基盤。
- AI Pool / League 登録: 依存: [PARTICIPANT_REGISTRY_V1](PARTICIPANT_REGISTRY_V1.md) の登録 I/F。
- 賢者メリースライムの Expert 接続: 依存: #16。
- 麻雀への belief 適用: 依存: 麻雀の局面表現。Issue 本文に対応 Issue の番号はない。
- 汎用 Preset との公開範囲の分離: 依存: #302。

## 実装の場所

- ヘッダ: `tools/yuna_privilege/include/kadoka/yuna/privilege.hpp`
- 実装: `tools/yuna_privilege/src/privilege.cpp`
- テスト: `tests/kadoka_yuna_privilege_test.cpp`（ターゲット `kadoka_yuna_privilege_test`）
