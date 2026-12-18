# Episodic Memory v1（ピピ、ガガガ...ポカン の基盤）

- 状態: v1 基盤仕様（純粋ロジックのみ。学習・対局統合は未実装）
- 目的: 過去の経験を検索し、安全な範囲だけで基本評価へ再利用する部品の仕様を示す
- 最終確認日: 2026-12-18

## 要約

Episodic Memory v1 は、局面と着手と結果を経験（MemoryEntry）として保存し、現在局面に近い経験を検索して、検証を通ったものだけを基本評価（Policy / Value）へ混ぜる部品です。検索しても使えない時は、基本評価をそのまま返します。対局時の検索からは、隠し情報の経験と、学習時に同じ親棋譜の経験を除きます。

この v1 は Issue #314 の完了条件のうち、経験の形式・検索・検証・融合・保存価値・利用実績・版移行・縮退計画・隠し情報の除外を実装しています。学習（埋め込みの学習、正例・負例の学習）、探索への統合、リーグ登録、公式 AI の manifest、賢者メリースライムとの接続、同一計算量での対局 A/B は未実装です。残件は「完了条件の達成状況」に書きます。

## 配置

| 対象               | 場所                                                                             |
| ---------------- | ------------------------------------------------------------------------------ |
| 経験・検索・検証・融合・保存価値 | `tools/episodic_memory/include/kadoka/episodic/episodic_memory.hpp`            |
| 内積（逐次実装と AVX2）   | `tools/episodic_memory/include/kadoka/episodic/similarity.hpp`                 |
| 検査               | `tests/kadoka_episodic_memory_test.cpp`（CTest 名 `kadoka_episodic_memory_test`） |
| CMake ターゲット      | `kadoka_shogi_episodic_memory`                                                 |

汎用の Retrieval / Episodic Memory Preset（#302）とは分けます。この層は将棋向けの経験の形式と判定を持ち、Preset 側の抽象契約には依存しません。

## MemoryEntry

| フィールド                          | 意味                                      |
| ------------------------------ | --------------------------------------- |
| game                           | ゲーム名。埋め込みをゲーム間で混ぜない区分                   |
| state_key                      | 局面の完全一致用ハッシュ                            |
| parent_game_id                 | 親棋譜の番号。学習時の近傍漏洩の防止に使う                   |
| embedding                      | 単位長へ正規化した局面埋め込み（次元は記憶ごとに固定）             |
| legal_actions                  | 合法手（昇順・重複なし）                            |
| played_action                  | 実際に指された手（合法手に含まれる）                      |
| result                         | 手番側から見た結果 [-1, 1]                       |
| confidence                     | 経験そのものの信頼度 [0, 1]                       |
| importance                     | 保存価値 [0, 1]                             |
| model_version / schema_version | 作成した AI の版と、経験の形式版                      |
| visibility                     | DeployAccessible か PrivateOnly（隠し情報を含む） |
| uses / helpful / harmful       | 検索されて使われた回数と、有益・有害の判定                   |

形式違反（次元違い、零ベクトル、非有限値、合法手外の着手、範囲外の結果など）は `std::invalid_argument` で拒否します。

## 検索

- 完全一致（exact_lookup）は局面ハッシュの索引で求めます。
- 近似検索（semantic_search）は、埋め込みの内積（単位長なのでコサイン類似度）を全件について求め、フィルタを通した上位 k 件を返します。同点は番号の小さい順です。
- 内積は AVX2（8要素並列）と逐次実装を持ち、実行時に CPU の対応を確かめて選びます。両者の差は 1e-4 以内を検査します。
- フィルタは、ゲーム名、隠し情報の可否、除外する親棋譜、類似度の下限を指定できます。

判断: 近似検索は全件走査を採用します。厳密で結果が再現でき、件数が増えた時の ANN 索引は後の段階で追加できるためです。退けた案は HNSW などの ANN 索引（件数が少ない段階では精度と再現性の利点が小さく、実装と検証の費用が大きいため）です。

## 検証（Retrieval Validator）

validate_retrieval は、1件の検索結果について次を求めます。

- 類似度の根拠: (類似度 - 閾値) / (1 - 閾値) を [0, 1] へ収めた値
- 合法性: 経験の着手が現局面の合法手に含まれるか。含まれなければ適用不可
- 古さ: 版の差 d に対して 1 / (1 + d / 半減期)
- 適用可能性: 上記の積に経験の信頼度を掛けた値

採用条件は、類似度が閾値以上かつ合法かつ適用可能性が閾値以上です。類似度が高くても合法でなければ採用しません（類似と正しさは別）。

初期値（閾値 0.80、適用可能性 0.50、半減期 20 版、融合上限 0.5）は提案で、実測による定義は #498 で行います。

## 融合と安全な戻し（Safe Fallback）

fuse_memory は、採用された経験の適用可能性を重みにして、着手ごとの prior と結果の加重平均を作ります。W = max_weight * min(1, 重みの合計) として、policy = (1 - W) * base + W * prior、value = (1 - W) * base_value + W * 加重平均結果 を返します。融合後の policy は合計 1 を保ちます。

次の場合は、基本評価をそのまま返し、理由を fallback_reason に入れます。

| 理由              | 条件                           |
| --------------- | ---------------------------- |
| base_invalid    | 基本評価の policy が有限・非負・合計 1 でない |
| no_valid_memory | 採用された経験が無い、または重みの合計が 0       |

plan_retrieval は、予算から検索を全量・件数半減・省略のいずれにするか決めます。索引が無い（no_index）、締切に達した（deadline）場合は省略し、経過が締切の半分を超えた場合は件数を半減します（reduced）。

判断: 経験の寄与は加算ではなく線形の混合にします。寄与が大きくても基本評価の重みが残るため、誤った経験で評価が大きく崩れにくいためです。退けた案は単純な加算（誤検索の影響が大きくなるため）です。

## 保存価値（Memory Writer）

compute_importance は、新奇性・重大さ・不確実性・未被覆（1 - 被覆度）に重みをかけて足し、冗長度を減点します。重みの初期値は提案で、実測による定義は #498 で行います。

判断: 保存は、重要度が高い経験の上書きだけを行い、同一の局面と着手は 1 件にまとめます。退けた案は全局面の保存（記憶が際限なく増えるため）です。

## 利用実績、有害率、整理、版移行

- record_outcome で、検索された経験の有益・有害・中立を記録します。
- harmful_rate は、有益・有害の判定の合計に対する有害の割合です。
- prune は、利用価値（(有益 + 1) / (判定 + 2) * 重要度、ラプラス平滑化）の低い順に超過分を削除し、同点は番号の大きい方から削除します。
- migrate は、埋め込みを新しい次元と版へ移行します。再埋め込みが1件でも失敗した時は、内部状態を変えません。

## 隠し情報と近傍漏洩の防止

- 対局時（include_private = false）の検索は、PrivateOnly の経験を必ず除外します。
- 学習時は、exclude_parent_game_id で同じ親棋譜の経験を除外できます。これで、同じ対局の近い局面が学習と評価の両方に入ることを防ぎます。

## 完了条件の達成状況（Issue #314）

| 完了条件                                       | 状態       | 根拠                                                 |
| ------------------------------------------ | -------- | -------------------------------------------------- |
| 公式 AI manifest                             | 未達       | 公式 AI の登録と manifest は未実装。依存: #428, #205            |
| Episodic Memory schema                     | 達成       | MemoryEntry（検査あり）                                  |
| exact + semantic retrieval                 | 達成       | exact_lookup と semantic_search（ANN 索引は未実装。全件走査で代替） |
| learned / validated position embedding     | 一部（検証のみ） | 埋め込みの形式検証と正規化は実装。学習された埋め込みは未実装。依存: #498            |
| Retrieval Validator                        | 達成       | validate_retrieval                                 |
| safe Base fallback                         | 達成       | fuse_memory と plan_retrieval。基本評価と完全一致することを検査      |
| Memory Writer / importance                 | 達成       | compute_importance と重複時の上書き。保存判断の閾値は呼び出し側          |
| positive / negative retrieval training     | 未達       | 学習器が無い。依存: #498, #500                              |
| search integration                         | 未達       | 探索の根へ候補を追加する接続は未実装。融合は policy と value のみ           |
| harmful retrieval 監視                       | 達成（記録のみ） | record_outcome と harmful_rate。自動停止の判断は未実装          |
| pruning / compression / version migration  | 一部       | pruning と migrate は達成。圧縮（量子化・クラスタ統合）は未実装           |
| deadline-aware path                        | 達成       | plan_retrieval（全量・半減・省略）                           |
| hidden-information leakage test            | 達成       | 隠し情報の除外と同一親棋譜の除外を検査                                |
| same-compute Base A/B                      | 未達       | 対局による A/B は未実装。依存: #302, #205                      |
| AI Pool / League 登録                        | 未達       | 依存: #205                                           |
| 賢者メリースライム Memory Expert I/F                | 未達       | 依存: #16                                            |
| 汎用 Retrieval / Episodic Memory Preset との分離 | 一部       | 将棋向けの形式を分離。Preset 側の契約との接続は未実装。依存: #302            |

## 検査

- `kadoka_episodic_memory_test` は、AVX2 と逐次実装の一致、重複と完全一致、形式違反の拒否、近似検索の順位と同点、隠し情報・親棋譜の除外、検証の golden 値、融合の golden 値と fallback、縮退計画、有害率、整理と版移行の失敗時の不変性、保存価値を検査します。
- 追加した CMake ターゲットは `kadoka_shogi_episodic_memory` です。
