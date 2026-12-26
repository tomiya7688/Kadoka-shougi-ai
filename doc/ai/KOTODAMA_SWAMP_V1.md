# 言霊の毒の沼 v1

- 目的: 評価関数を足し合わせず、論理と推論規則だけで着手を決め、すべての決定を実行された論理から再現できる公式AIの v1 設計を定めます。
- 状態: v1 実装（Issue #445）。実装順の5項目はいずれも最小の形で実装済みです。実戦の棋力と昇格は未計測です（後述の状態表）。
- 最終確認日: 2026-12-25
- 関連: [ノットマイナス v1](tree/NOT_MINUS_V1.md)、[Participant Registry v1](PARTICIPANT_REGISTRY_V1.md)、[Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)

## 要約

言霊の毒の沼は、局面から型付き事実を取り出し、有限領域の Datalog（層化否定つき）で規則を適用し、合法手ごとの支持論証・反対論証を作って、grounded な論証比較と明示的な優先順位で1手を選びます。評価値の加重和とブラックボックスの最終判断は使いません。説明は後付けではなく、`DecisionTrace` に実際の導出を保存し、別実装の replay checker で同じ結論を再計算して確かめます。

「完全説明可能」は、決定の追跡可能性を指します。全局面の証明や、人間にとって常に短く分かる説明は保証しません。

## 範囲と対象外

- 範囲: 事実抽出、規則 DSL と推論器、論証比較、DecisionTrace、独立 replay checker、規則の帰納と版管理、束の同予算比較と昇格条件、Engine と Registry 登録。
- 対象外: 学習済みモデルの実戦利用（外部モデルを研究用の候補生成に使う経路は作っていません）、勝敗の数学的証明（#436 の役割）、評価プログラム合成（#319）、ファジィ推論（#440）。
- 数値は初期値です。設定で変えられるものは `KotodamaConfig`・`LearnConfig`・`InferenceLimits` にあり、値は Issue #445 の実装前の提案に基づく初期値です。

## 構成

| 部品 | ファイル | 役割 |
| --- | --- | --- |
| 論理と推論器 | `tools/kotodama_swamp/src/logic.cpp` | 規則 DSL、検証（範囲制限・層化）、3値の推論 |
| Core 事実抽出 | `src/core_facts.cpp` | 合法手・利き・王手・終局・千日手から型付き事実を作る |
| 論証と決定 | `src/decision.cpp` | 論証、grounded ラベル、候補の判定、trace の JSON、説明文 |
| 独立 replay checker | `src/replay_checker.cpp` | trace だけから結論を再計算、反事実の忠実性検査 |
| 学習と版管理 | `src/learning.cpp` | 規則の帰納・修復・合成、`RuleStore`、撤回の影響範囲 |
| 比較と昇格 | `src/evaluation.cpp` | 同予算の指標、昇格条件 |
| Engine | `src/engine.cpp` | 既存 `Engine` と Registry への接続 |

ルールのコア（`engine/`）は変更していません。合法手・利き・終局・千日手は Core の関数だけで調べます。

## 論理体系

- 事実 `Fact` は述語・引数・出典・確かさ（`exact` / `heuristic` / `hypothesis` / `unknown`）を持ちます。Core 由来の事実は `exact` です。
- 規則 `Rule` は `head :- body unless 例外` の形です。本体の正リテラルが変数を束縛し、否定と例外は束縛済みの変数だけを使います（範囲制限）。例外は連言で、成立すると規則を無効にします。
- 否定や例外が循環の中にある束は、層化できないため読み込み時に拒否します。正の再帰は許可し、固定点で止まります。事実数・反復数・代替導出数に上限があり、上限に達した場合は不完全として記録し、不在を偽にしません。
- 3値の扱い: 閉世界の述語で、検討済みの対象の不在だけが偽です。未検討の対象、閉世界でない述語、確かさが `unknown` の事実、上限で途中終了した推論の不在は「未確認」です。未確認を前提にした結論は `unknown` の事実になり、成立した論証になりません。
- 導出の確かさは、規則の妥当性と全前提の確かさの最小値です。規則の運用状態（`active` / `quarantine` / `retired`）は妥当性と直交し、`active` だけが推論に使われます。

規則 DSL の例です。

```text
rule R055_hangs prio=55 truth=heuristic : opposes(M) :- hangs_piece(M) unless is_capture(M), captured_ge_mover(M).
```

初期規則（`default_rules_text`）は10規則です。詰み（優先度100）、連続王手の千日手の回避（90）、自由な駒取り（60）、取られる駒の移動の反対（55）、交換の支持（50）、安全な王手（40）、安全な成り（30）、同一局面の反復を避ける反対（15、確かさは `hypothesis`）を含みます。

## 着手決定

1. Core 事実を合法手ごとに抽出します（節点上限・時間上限・中断旗を確かめ、超えた候補は未検討にします）。
2. 規則束で推論します。`supports(M)` / `opposes(M)` の導出ごとに論証を作ります。
3. 同じ着手で逆極性かつ優先度が同じか高い論証が攻撃します。確かさが `unknown` の論証は参加させず `unverified` にします。grounded ラベル（`in` / `out` / `undec`）を最小不動点で求めます。
4. 候補を次の順で比べます。数値の加算は行いません。
   - 判定の階級: `accepted`（成立した支持のみ）> `neutral`（論証なし）> `contested`（未確定の対立あり）> `unexamined`（未検討）> `rejected`（反対が成立）。
   - 成立した支持論証の優先度を降順に並べ、辞書式に比べます。
   - 未確認の論証が無い方を優先します。
   - 同順位は seed 由来の FNV-1a 値が小さい手を選び、同順位の集合を trace に記録します。
5. 全候補が `rejected` の時は、成立した反対の優先度が最も低い手の集合から選び、`fallback_all_rejected` と記録します。
6. 停止理由は `decided`、`decided_partial_budget`、`fallback_budget`、`fallback_all_rejected`、`no_legal_move` です。時間・節点が尽きても合法手を返します。

探索は1手先（相手の全合法応手の列挙）までです。2手先以降は未探索であり、trace の `unexplored` に毎回書きます。強制勝ちを主張する規則は、相手の全応手を確認した事実（例: `mate_in_one`）だけを前提にでき、確認していない前提は未確認になって断定されません。

## 説明契約

- `DecisionTrace` に局面・履歴・規則の全文とハッシュ・seed・上限・全事実と全導出（導出 DAG）・論証・候補ごとの判定と理由・未検討の候補・打切り・同順位の決定・最終着手を保存します。`trace_to_json` / `trace_from_json` で往復できます。
- 棄却した候補は理由を、未検討の候補はその旨を `reason` に記録します。
- `replay_trace` は推論器とは別の実装で次を再計算します。規則ハッシュ、導出1件ごとの束縛・前提・否定・例外・確かさ、grounded ラベル（特性関数の最小不動点）、候補の判定と最終着手、同順位の決定。局面からの Core 事実の再確認も行います。推論の完全性の確認には `infer` を再実行して比べるため、この1点だけは推論器と実装を共有します。
- 説明文（`explain_short` / `explain_full`）は trace だけから作ります。短い説明と完全な監査 trace は別の出力です。
- `check_explanation_fidelity` は反事実で確かめます。選択の根拠として引用された規則は、削除すると選択手の記録が変わること（代替導出が残る場合を除く）、引用されていない規則は削除しても変わらないことを検査します。

## 学習と版管理

- `learn_rules` は、貪欲な特殊化、反例にだけ成り立つ条件の例外追加、適合率を保てる条件の一般化で規則を帰納します。`compose` / `specialize` / `add_exception` / `generalize` / `change_priority` は個別にも使えます。
- 学習例の出典は `teacher` / `outcome` / `counter_attack` / `independent_search` を区別します。`teacher` は絶対正解にせず、強い出典の支持例が基準未満の規則は採用しません。
- `RuleRecord` は規則 AST・意味・適用範囲・由来・親・支持例・反例・経験的な適合率・論理的妥当性（学習規則は `unproven`）・採否と理由・版を持ちます。経験的有効性と論理的妥当性は別の項目です。
- `rule_record_to_json` は規則を規則 DSL の1行（状態と版を含む）として、他の項目を JSON の値として書きます。`rule_record_from_json` は規則行が1つでない・型が違う・キーが無い入力を `std::invalid_argument` で拒否します。ファイルへの保存は行いません（#445）。
- 反例は `classify_counterexample` で規則の適用条件と照合し、適用されない敗局は反証にしません。敗局は経験的な反例、独立探索などは論理的な反例です。修復候補は `propose_repairs` が作り、`repair_size` で最小性を棋力と独立に測ります。
- `split_by_game` は対局系列単位で学習用と保留用に分けます。
- `RuleStore` は検証後に版を atomic に公開し、旧版を残します。対局中の Engine は取得した束を固定します。旧版の trace は規則全文を持つため、公開後も再現できます。
- `propagate_retraction` は規則の撤回の影響範囲を導出 DAG から逆引きします。Core 事実から最小不動点で有効な事実を再計算するため、代替導出が残る結論は有効なまま、循環しているだけの結論は自己支持になりません。否定を介した影響（撤回で新しく成立する結論）は含みません。`counterfactual_without_rule` の再推論で確かめます。

## 評価と昇格

`evaluate_bundle` は、同じ局面・同じ節点予算・同じ seed で束を評価し、合法性・trace 欠落・replay 不一致・未確認の断定・未確定率・忠実性違反・規則数・推論費用・説明の大きさを数えます。`decide_promotion` は、これらがすべて0であり、独立 holdout で対局数が足り、勝率差が正の時だけ昇格を許可します。規則数の増加は成功とみなしません。

## 完了条件の対応状況（Issue #445）

| 項目 | 状態 | 根拠・理由 |
| --- | --- | --- |
| 述語・規則DSLとCore事実抽出 | 達成 | `logic.cpp`、`core_facts.cpp`。DSL の往復、検証、3値推論の試験あり |
| 引数の型宣言（型付き述語） | 達成 | `parse_type_env` の型宣言（`type` / `pred` 行）と `check_bundle_types` / `check_atom_types` で、引数の個数・定数の領域・変数の型の一貫性を検査。宣言の無い述語は拒否（#445）。規則 DSL 本文への埋め込みは未対応 |
| 有限量化 | 部分 | 本体の結合（存在）と否定・例外で表します。全称量化の専用構文は未実装（#445） |
| 推論器・論証比較・合法fallback | 達成 | `decision.cpp`。対立の未確定、時間切れ、全棄却、空候補の試験あり |
| grounded と辞書式優先の比較 | 部分 | 両者を組み合わせて実装済みですが、代替方式との比較実験は未実施（#445） |
| DecisionTraceと独立replay checker | 達成 | `replay_checker.cpp`。改ざん・欠落・未確認の断定の検出を試験。推論の完全性確認だけは `infer` を共有 |
| 反事実による説明の忠実性 | 達成 | `check_explanation_fidelity` と `counterfactual_without_rule` |
| ILP・反例修正・規則版管理 | 達成 | `learning.cpp`。規則記録は `rule_record_to_json` / `rule_record_from_json` で JSON 文字列に往復できます（試験 `test_rule_record_json`）。ファイルへの保存と `RuleStore` への格納は未実装（#445） |
| 毒の伝播（影響範囲の逆引き・SCC） | 部分 | 導出 DAG の最小不動点で循環に対応し、循環と代替導出の固有 fixture（`test_retraction_cycle_fixture`、#498）で確かめます。否定を介した影響の逆引きは再推論に任せます（#445） |
| 同予算比較・リーグ登録 | 部分 | 指標の集計と Registry 登録・対局の試験は実装済み。固定規則・ILP・例外推論・論証対立の実測比較は未実施（#445） |
| Elo・勝率・独立holdoutでのChampion昇格 | 未実装 | 昇格条件の関数だけを実装。実測の対局と昇格は未実施（#445） |
| 外部モデルによる研究用の候補生成 | 対象外 | 使っていません。使う場合は由来を `RuleRecord.origin` に明記します（#445） |
| #443 賢者メリースライムへの規則提供 | 未実装 | 任意連携。独立検証後に別作業で扱います（#445） |

## 型付き述語（Issue #445 の型検査）

- 型宣言は規則 DSL と別のテキストで与えます。`type 名前 = c1, c2` は有限領域（定数は英大文字と下線で始めず、英数字と下線だけ）、`pred 述語名(型1,型2)` は引数の型です。引数0は `pred 述語名` と書けます。`#` 以降は注釈です。
- `check_bundle_types` は頭部・本体・例外の全リテラルを検査します。引数の個数の違い、定数が位置の型の領域に無いこと、同じ変数が異なる型の位置に現れること、未宣言の述語を拒否します（#445）。
- `check_atom_types` は基底の事実に同じ検査をします（#445）。
- 既定の規則束には型宣言がまだ無いため、既定の経路（`default_bundle` と `decide`）は型検査を通しません。型宣言を付けるかどうかは呼び出し側が決めます（#445）。型宣言の既定の付け方は未決定です（仕様不足。#445 で決める）。
- 型検査は規則の論理的な妥当性を証明しません。範囲制限・層化・型の整合の確認だけです（#445）。

## 本増分の範囲（Issue #445 の続き）

- 対象: 型付き述語の検査（`logic.cpp`）と試験（`tests/kotodama_swamp_test.cpp` の `test_typed_signatures`）。
- 依存先: 本増分の依存先は main に無いものはありません。型検査は既存の `Literal` / `Atom` だけを使います。
- 未実行: 学習・対局の実行は runner が未着のため行っていません（#445）。`Rule{typed_head}`・`Argument{...}` の名前の統一は未対応です（#445）。
- #498 の固有 fixture（例外・矛盾・欠損・循環・全応手未検証の強制主張拒否・trace replay）のうち、例外・矛盾・欠損（未検討・閉世界外）・全応手未検証・trace replay は既存の試験（`test_inference_three_valued`・`test_conflict_and_unknown`・`test_replay_checker`）を流用します。循環は `test_retraction_cycle_fixture` を新規に追加しました（#498）。
- 仮の値: 本増分に新しい仮の値はありません。

## 検証

- `kotodama_swamp_test`（`tests/kotodama_swamp_test.cpp`）: DSL と検証、3値推論、詰み・駒取り・棄却、対立・未確認・全棄却、予算とfallback、千日手、replay の改ざん検出、反事実、学習、版管理、Engine と Registry、比較と昇格。先後反転・取消・空候補・同点・終局を含みます。
- `kotodama_swamp_match_test`（`tests/kotodama_swamp_match_test.cpp`）: Registry 登録、リーグ対局、不正手0、全着手の replay、固定条件の再現、αβ 基準との対局。

## 退けた案

- 評価値の加重和で論証を統合する案: 「数値評価の加重和を禁止する」制約に反するため退けました。
- 否定を偽と同一視する単純な閉世界仮定: 未検討・上限切れの局面で誤った断定をするため退けました。
- trace を持たず事後に説明文を作る案: 理由の捏造を避けるため退けました。
