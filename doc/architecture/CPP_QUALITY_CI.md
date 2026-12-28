# C++品質CI

- 目的: clang-format・clang-tidy・CTest をプルリクエストごとの CI で実行する範囲、失敗時の扱い、ローカルでの同一コマンドを定めます。
- 状態: 現行（整形検査・clang-tidy の基準比較・CTest は失敗でゲートになります。既存指摘の解消は未完了です）
- 最終確認日: 2026-12-28
- 関連: [C++安全性CI](CPP_SAFETY_CI.md)、[C++コーディング規約](../development/coding-guidelines.md)、[設計書の目次](../README.md)

## 要約

C++ の品質検査は [`ci.yml`](../../.github/workflows/ci.yml) の job `build-test` で実行します。整形検査は、プルリクエストで変更された C++ ファイルだけを対象にします。clang-tidy は全翻訳単位を検査し、既存指摘の基準ファイルから増えた場合と、基準が古くなった場合に job を失敗させます。既存の指摘は解消しておらず、[Issue #76](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/76) で追います。CTest は失敗時に job を失敗させます。

## CI job の構成

job `build-test` は、プルリクエストと `main` への push で実行します。品質検査に関係する順序は次のとおりです。

1. 整形検査（clang-format）
2. CMake 整形検査（cmake-format）と Markdown 整形検査
3. CMake の configure
4. build
5. clang-tidy の基準比較（`tools/clang_tidy_gate.py`）
6. Test（`ctest --test-dir build -C Release --output-on-failure`）

いずれかのステップが終了コード非0で終わると、job は失敗します。

## 検査ごとの扱い

### 整形（clang-format）

- 対象: プルリクエストの基点（`BASE_SHA`）から `HEAD` までの差分で、追加・変更された `*.cpp`・`*.hpp`・`*.h`。削除されたファイルは対象外です。
- 失敗時: `clang-format --dry-run --Werror` が非0で終わると、job は失敗します。
- 対象を差分に限る理由: リポジトリ全体の `.clang-format` 一致を 2026-12-28 に測定したところ、C++ ファイル 419 件のうち 36 件が一致しませんでした。全体を対象にすると、整形と無関係な変更の PR が失敗します。整形のみの大規模な差分を機能変更と混ぜないという規約にも反します。既存の 36 件は、機能変更と混ぜず、別の整形専用の変更で直します。

### 静的解析（clang-tidy）

#### 対象範囲

- 検査は `.clang-tidy` の `bugprone-*`・`performance-*`・`portability-*` です。
- 翻訳単位は、git で管理する `.cpp` のすべてです。`compile_commands.json` に無い `.cpp` があると検査は失敗します。
- ヘッダーは `ai_package`・`engine`・`protocol`・`runtime`・`tools`・`tests` の配下を `--header-filter` で対象にします。
- 対象外は、どの `.cpp` からも include されないヘッダーと、Linux でコンパイルされない条件分岐です（[Issue #76](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/76)）。
- 差分だけを対象にしない理由: ヘッダーや `.clang-tidy` の変更は、差分に無い翻訳単位の指摘を変えるためです。

#### ゲートの条件

[`clang_tidy_gate.py`](../../tools/clang_tidy_gate.py) は、次のとおり判定します。指摘は（ファイル、行、列、検査名）で重複を除き、ファイルと検査名の組ごとに数えます。

| 状態                                    | 終了コード |
| ------------------------------------- | ----- |
| すべての組の件数が基準と同じ                        | 0     |
| 基準より多い組、または基準に無い組がある                  | 1     |
| 基準より少ない組がある（基準を減らす必要があります）            | 1     |
| コンパイル失敗、原因不明の異常終了、版の不一致、基準の形式違反、対象の欠落 | 2     |

- CI は `clang-tidy-18` を指定します。基準は主版番号を記録し、違う版では失敗します。
- CI は build 時の `CMAKE_CXX_CLANG_TIDY` を使いません。同じ検査を2回実行しないためです。全件検査が加わるので、job の時間上限は 30 分です。

#### 既存の指摘の扱い

- 基準は [`clang_tidy_baseline.txt`](../../tools/clang_tidy_baseline.txt) です。各行に Issue 番号 `#76` を書きます。
- 2026-12-28 の測定では、262 翻訳単位の指摘は重複を除いて 368 件でした（ヘッダーの指摘を含みます）。
- 既存の指摘は解消していません。基準内の件数は失敗にしないだけで、検査の無効化や `.clang-tidy` の変更はしていません。
- 指摘を直した変更では、`--update` で基準を減らします。`--update` は件数を増やしません。基準を手で増やす変更は、レビューで拒否します。
- 同じ組の中で1件直して別の1件を足した場合は、件数が変わらないため検出できません。行番号は無関係な編集で動くため、基準に含めません。
- 基準が空になったら、基準ファイルと比較の処理を削除し、指摘1件で失敗する形にします（[Issue #76](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/76)）。

### 試験（CTest）

- CI: `ctest --test-dir build -C Release --output-on-failure` を実行します。テストが1件でも失敗すると job は失敗します。
- テストを無効化・除外して緑にしないこと。除外が必要な場合は、同じ行に Issue 番号を書きます（[手抜き禁止の規則](../../.claude/cloud-rules/NO_SHORTCUT_RULES.md)）。

### CI の緑（完了条件）

- プルリクエストを作成した後、GitHub の CI 結果で確認します。この項目は未確認です。

## ローカルで同じ検査を行う

リポジトリのルートで、次のコマンドを実行します。整形検査の基点は `origin/main` を使います。

```bash
BASE_SHA="$(git merge-base origin/main HEAD)"
git diff --diff-filter=ACMR --name-only -z "$BASE_SHA...HEAD" -- '*.cpp' '*.hpp' '*.h' | xargs -0 --no-run-if-empty clang-format --dry-run --Werror
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release --parallel 2
python3 tools/clang_tidy_gate.py --build-dir build
ctest --test-dir build -C Release --output-on-failure
```

指摘を直した後に基準を減らすコマンドは、次のとおりです。

```bash
python3 tools/clang_tidy_gate.py --build-dir build --update
```

## 判断記録

| 判断             | 採用                 | 退けた案と理由                                                                                                     |
| -------------- | ------------------ | ----------------------------------------------------------------------------------------------------------- |
| 整形検査の対象        | 差分の C++ ファイル       | 全ファイル: 既存の 36 件で失敗するため退けました。                                                                                |
| clang-tidy の扱い | ファイルと検査名ごとの件数の基準比較 | 全指摘を失敗にする: 無関係な PR が失敗します。変更ファイルだけ検査する: 直していない既存指摘で失敗し、ヘッダー変更の影響も漏れます。失敗するファイルを丸ごと除外する: そのファイルの新しい指摘を見逃します。 |
| CTest の扱い      | 失敗で job を失敗させる     | 報告のみ: テストは完了条件の中心のため退けました。                                                                                  |

## 検査の範囲

- 整形検査は差分に含まれるファイルだけを対象にします。差分にない既存ファイルの整形は検査しません。
- clang-tidy の対象外は、上の「対象範囲」のとおりです。
- 本文書の数値は 2026-12-28 の測定値です。
