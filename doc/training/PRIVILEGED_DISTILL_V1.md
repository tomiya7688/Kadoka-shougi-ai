# Privileged Teacher / Deployable Student v1

- 目的: 学習時だけ使える情報（相手の手札・hidden state・深い探索・将来情報）を教師側に与え、実戦で観測できる情報だけを使う生徒へ蒸留するための、純粋な部分（情報の印付け・混入の検査・蒸留の損失）を定義します。
- 状態: v1 仕様（混入検査・損失・教師データ読込・配備時の入力検査まで。実データの学習と Core への接続は未実装です。#279）
- 最終確認日: 2026-12-28
- 関連: [Dataset Splitter v1](DATASET_SPLITTER_V1.md)、[Training Sample v1](TRAINING_SAMPLE_V1.md)

## 要約

教師は学習時にだけ見られる項目を使って確率分布の目標を作り、生徒は観測可能な項目だけで同じ目標に近づきます。このモジュールは、項目ごとに「観測可能」か「学習時専用」かを印付けし、生徒の入力に学習時専用の項目が混ざったら例外で止め、教師の目標に出所（provenance）を残し、生徒の予測と教師の目標の差（KL ダイバージェンス）を計算します。

## 目的と範囲

Issue #279 の原則は、teacher target に provenance を付けることと、student input へ future や private の leakage が混入しない自動検査を作ることです。この v1 は、その2点と損失の計算だけを対象にします。

対象:

- 項目の情報の範囲（`InformationScope`）と、生徒へ渡す項目の取り出し。
- 教師の目標の出所（`TargetProvenance`）と、確率分布の検査。
- 生徒の入力への混入の検査（例外で報告し、黙って除かない）。
- 生徒の予測と教師の目標の差（KL(教師 || 生徒)）。

対象には、教師データの読込、配備時の入力検査、評価の分離も含みます（後述）。

対象外（未実装。#279 の残りとして、依存先の完成後に扱う）:

- 教師・生徒の NN の学習、学習率や温度の設定（依存: 学習基盤）。
- 盤面・探索結果から学習時専用の項目を実際に作る処理（依存: Core）。
- 損失を学習へ接続する処理。

## API

`tools/privileged_distill/include/kadoka/distill/privileged_distill.hpp` が次を提供します。namespace は `kadoka::distill` です。

- `FeatureField { name, scope }`: 教師または生徒の入力の1項目。`scope` は `observable`（実戦で観測可能）または `privileged`（学習時専用）です。
- `TargetProvenance { teacher_id, privileged_fields }`: 目標の出所。教師の識別子と、目標の作成に使った学習時専用の項目名です。
- `TeacherTarget { sample_id, probabilities, provenance }`: 教師の確率分布の目標。
- `DistillSample { sample_id, teacher_fields, student_fields, target }`: 1局面の蒸留用 sample。
- `make_distill_sample(sample_id, teacher_fields, target)`: 教師の全項目から生徒の入力を作り、検査して sample を返します。
- `student_visible_fields(fields)`: 観測可能な項目だけを入力の順序を保って取り出します。
- `find_privileged_leaks(student_fields, provenance)`: 生徒の入力に混入した項目名を、整列・重複なしで返します。
- `validate_feature_fields(fields)`, `validate_teacher_target(target)`, `validate_distill_sample(sample)`: 入力の検査です。
- `distill_kl_loss(teacher, student)`: KL(教師 || 生徒) を返します。
- `distill_loss(target, student)`: 目標を検査してから、`distill_kl_loss` を返します。

## 情報の印付けと生徒の入力

- 教師へは、観測可能な項目と学習時専用の項目の両方を渡します。
- 生徒へは、観測可能な項目だけを渡します。`make_distill_sample` は、教師の全項目から観測可能なものを取り出して `student_fields` にします。
- 教師が目標の作成に使った項目は `provenance.privileged_fields` に書きます。この項目は教師の入力に存在しなければなりません。

## 混入の検査

生徒の入力に次のいずれかがあれば、混入として `std::runtime_error` を送出します。

- `scope` が `privileged` の項目。
- `scope` が `observable` でも、`provenance.privileged_fields` に含まれる項目。教師が目標の作成に使った情報は、生徒へ渡すと観測可能でも漏えいになるためです。

混入を黙って除くことはしません。設定の誤りを見逃さないためです。`make_distill_sample` は、観測可能だが教師が使った項目を生徒へ渡そうとした場合も、この検査で拒否します。

## 目標の検査

- `sample_id` と `provenance.teacher_id` は空でない文字列でなければなりません。
- `provenance.privileged_fields` の各項目名は空であってはなりません。
- `probabilities` は空でなく、各値が有限かつ0以上で、総和が1から `1e-9` 以内でなければなりません。`1e-9` は [Dataset Splitter v1](DATASET_SPLITTER_V1.md) の比率検査と同じ値です。
- 項目名は空でなく、同じ一覧の中で重複してはなりません。

違反は `std::invalid_argument` です。

## 損失

損失は KL(教師 || 生徒) = Σ p・log(p/q) です。p は教師の確率、q は生徒の確率です。

- 教師の確率が0の候補は寄与0とします（p・log(p/q) の極限が0になるため）。
- 教師の確率が正の候補で生徒の確率が0なら、対数が発散するので `std::invalid_argument` で拒否します。
- 次元が違う、または確率分布が無効なら `std::invalid_argument` です。
- 教師と生徒が一致すると0になり、ずれるほど大きくなります。

値の根拠: 総和の許容誤差 `1e-9` は、[Dataset Splitter v1](DATASET_SPLITTER_V1.md) の比率検査に合わせました。損失の式は、一般的な蒸留の KL 項そのものです。温度や重みは含みません（未実装。依存: 学習基盤）。

## 失敗時の扱い

- 入力の不備（空の識別子、重複、無効な分布、次元違い）は `std::invalid_argument` です。
- 生徒の入力への混入は `std::runtime_error` です。呼び出し側は、この例外を学習の停止条件として扱います。

## 蒸留の契約（入出力）

| 段階    | 入力                               | 出力      | 使える情報                   |
| ----- | -------------------------------- | ------- | ----------------------- |
| 教師データ | 教師の全項目（名前・範囲・値）                  | 確率分布と出所 | 観測可能と学習時専用              |
| 生徒の学習 | `StudentExample`（観測可能な値と教師の分布）   | 生徒のモデル  | 学習時専用の値は型に含まれません        |
| 評価    | eval 分割の `StudentExample` と生徒の推論 | 平均 KL   | 同上。教師は呼びません             |
| 配備    | `StudentSchema` と実戦の観測           | 生徒の入力   | 観測可能な項目だけ。教師と教師データは不要です |

## 禁止事項

- 配備物へ、教師、教師データ、`TeacherRecord` を含めません。配備するのは生徒のモデルと `StudentSchema` だけです。
- 生徒の入力へ、学習時専用の項目と、教師が目標に使った項目を入れません。
- 同じ `game_id` を学習と評価の両方へ入れません。
- eval 分割を、学習と設定の選択に使いません（呼び出し側の責任です。コードでは検査できません）。

## 教師データの読込

`tools/privileged_distill/include/kadoka/distill/teacher_dataset.hpp` の `load_teacher_jsonl` が、UTF-8 の JSON Lines を読みます。空行は飛ばします。1行は次のキーを過不足なく持ちます。

```json
{"schema":"kadoka-privileged-teacher-v1","sample_id":"s0","game_id":"g0","split":"train",
 "teacher_id":"synthetic-teacher",
 "fields":[{"name":"x","scope":"observable","value":0.5},{"name":"hidden","scope":"privileged","value":1}],
 "privileged_fields":["hidden"],"probabilities":[0.75,0.25]}
```

実際のファイルでは、1件を1行で書きます。

読込は、混入と目標の検査に加えて、次を拒否します。

- 未知または不足のキー、未対応の `schema`。
- 行ごとに項目の名前・範囲・並び、または候補数が違うこと。
- `sample_id` の重複、`game_id` が train と eval にまたがること。
- 記録が無いこと、観測可能な項目が無いこと。

形式と値の不備は `std::invalid_argument`、混入と読み込み失敗は `std::runtime_error` です。メッセージに行番号を含めます。

`student_examples` は分割ごとに生徒用の例を作ります。`make_deploy_features` は、配備時の観測を `StudentSchema` の順に並べます。学習時専用の項目があれば `std::runtime_error`、未知・不足・重複・非有限は `std::invalid_argument` です。

## 評価の分離

`mean_distill_loss` は、生徒の推論と `StudentExample` だけを受け取ります。値は教師への近さであり、棋力の指標ではありません。採用の判断には、生徒だけを配備した状態の対局結果を、蒸留なしの基準（同じ入力で実戦の結果だけから学んだ生徒）と比べます。対局による比較は未実装です（依存: #205、#214）。

## 判断の記録

| 論点    | 採用                                  | 退けた案と理由                                                                  |
| ----- | ----------------------------------- | ------------------------------------------------------------------------ |
| 教師の接続 | ファイル（JSON Lines）から読む                | 教師を実行中に呼ぶ I/F: 呼べる教師がまだ無く、生徒側に教師への依存が残ります                                |
| 保存場所  | 専用の書式と型                             | Training Sample v1 への追記: 配備や通常の学習の経路へ学習時専用の値が流れます                        |
| 未知のキー | 拒否                                  | 無視: 将来情報の列が気付かれずに入ります                                                    |
| 分割    | 行に `split` を持たせ、`game_id` の漏れを読込で拒否 | 読込内で Dataset Splitter を実行: 種と比率の設定が読込に混ざります。分割の割り当てに Splitter を使うことは可能です |
| 項目の並び | 全行で同じ固定の形                           | 行ごとの可変項目: 範囲の揺れを検出しにくく、生徒の入力の形が決まりません                                    |
| 値の形   | 1項目1実数。ベクトルは項目を分けます                 | 配列の値: 検査が複雑になり、v1 の試験には不要です                                              |

## 依存と未接続

- 共通 Trainer 契約への接続は未実装です（#205、#211）。`TRAINER_CONTRACT_V1.md` と学習ファミリの実装は、この設計の確認時点で main にありません。#279 では、main にマージされるまで接続を止めます。
- 別ゲームの教師からの蒸留は #292 の範囲で、この文書では扱いません。
- 可変の候補数（将棋の合法手など）は、固定の候補数だけを扱う v1 の対象外です（#279）。

## 仕様不足（#279）

Issue #279 の本文は、目的と原則（学習時専用の情報を教師へ与え、生徒へ漏らさない）だけを書いています。次の点は仕様が決まっていないため、この v1 では推測で決めていません。決まるまで実装しません。

- Mahjong で学習時専用にする項目の一覧（相手の手札、山の順序、hidden state、深い探索の結果など）が未定義です。どの項目を `privileged` とするかは、Mahjong の仕様を決めてから定めます。
- 「future（将来情報）」の時間軸の定義が未定義です。どの時点までの情報を生徒が観測できるかを決める必要があります。
- Tetris の future-piece の可視範囲の違い（何手先まで見えるか）が未定義です。Issue 本文では応用先として挙げられていますが、仕様はありません。
- 学習時専用の項目を盤面や探索結果から実際に作る処理は、Core の仕様が決まるまで未定義です（依存: Core）。
- データ生成の工程でこの検査をどこで走らせるかは未定義です（#279）。v1 では読込と関数の呼び出し時に検査します。
- 教師の温度や損失の重み、損失を学習へ接続する方法は未定義です（依存: 学習基盤）。

## テスト

`kadoka_teacher_dataset_test`（`tests/kadoka_teacher_dataset_test.cpp`）は、合成データ（学習40件、評価14件）で、学習時専用の値が生徒の入力へ影響しないこと、生徒の評価損失が下がること、配備時と読込の拒否条件を確認します。実データでの学習は行いません。

`kadoka_privileged_distill_test`（`tests/kadoka_privileged_distill_test.cpp`）は次を確認します。

- 生徒の入力に観測可能な項目だけが、入力の順序どおりに残ること。
- 学習時専用の項目が生徒の入力から除かれ、混入が無いこと。
- 混入が scope と provenance の両方から検出され、結果が整列・重複なしであること。
- 観測可能だが教師が使った項目を生徒へ渡すと拒否されること。
- sample_id の不一致、空の教師ID、provenance の項目が教師の入力に無い場合、空・重複の項目名を拒否すること。
- 総和が1でない分布、負の値、NaN、空の分布を拒否すること。
- KL の既知の値、一致時の0、教師が0の候補の寄与0、近い予測ほど小さい損失、非負であること。
- 次元違い、教師が正の候補を生徒が0にした場合、無効な生徒の分布を拒否すること。
