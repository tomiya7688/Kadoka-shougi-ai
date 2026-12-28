# C++品質CI

- 目的: clang-format・clang-tidy・CTest をプルリクエストごとの CI で実行する範囲、失敗時の扱い、ローカルでの同一コマンドを定めます。
- 状態: 現行（整形検査と CTest は失敗でゲートになります。clang-tidy は報告のみで、ゲート化は未完了です）
- 最終確認日: 2026-12-28
- 関連: [C++安全性CI](CPP_SAFETY_CI.md)、[C++コーディング規約](../development/coding-guidelines.md)、[設計書の目次](../README.md)

## 要約

C++ の品質検査は [`ci.yml`](../../.github/workflows/ci.yml) の job `build-test` で実行します。整形検査は、プルリクエストで変更された C++ ファイルだけを対象にします。リポジトリ全体を対象にすると、現時点で既存の 36 ファイルが失敗するためです。clang-tidy は既存の指摘が 104 翻訳単位に残っているため、今はゲートにせず報告のみにします。CTest は失敗時に job を失敗させます。

## CI job の構成

job `build-test` は、プルリクエストと `main` への push で実行します。品質検査に関係する順序は次のとおりです。

1. 整形検査（clang-format）
2. CMake 整形検査（cmake-format）と Markdown 整形検査
3. CMake の configure（`-DCMAKE_CXX_CLANG_TIDY=clang-tidy` を含む）
4. build
5. Test（`ctest --test-dir build -C Release --output-on-failure`）

いずれかのステップが終了コード非0で終わると、job は失敗します。

## 検査ごとの扱い

### 整形（clang-format）

- 対象: プルリクエストの基点（`BASE_SHA`）から `HEAD` までの差分で、追加・変更された `*.cpp`・`*.hpp`・`*.h`。削除されたファイルは対象外です。
- 失敗時: `clang-format --dry-run --Werror` が非0で終わると、job は失敗します。
- 対象を差分に限る理由: リポジトリ全体の `.clang-format` 一致を 2026-12-28 に測定したところ、C++ ファイル 419 件のうち 36 件が一致しませんでした。全体を対象にすると、整形と無関係な変更の PR が失敗します。整形のみの大規模な差分を機能変更と混ぜないという規約にも反します。既存の 36 件は、機能変更と混ぜず、別の整形専用の変更で直します。

### 静的解析（clang-tidy）

- 現状: `.clang-tidy` は `bugprone-*`・`performance-*`・`portability-*` を有効にします。CI の build は `-DCMAKE_CXX_CLANG_TIDY=clang-tidy` で実行しますが、`WarningsAsErrors` は空のため、指摘があっても job は失敗しません。
- 測定: 2026-12-28 に、Release・`BUILD_TESTING=ON` の `compile_commands.json` を使い、リポジトリの `.cpp` 262 翻訳単位を `clang-tidy --warnings-as-errors='*'` で1件ずつ検査しました。指摘なしは 158 件、終了コード非0は 104 件でした。指摘行（error 行）は延べ 311 件です。多い検査は `bugprone-unchecked-optional-access`（176 行）、`bugprone-easily-swappable-parameters`（53 行）、`performance-move-const-arg`（19 行）です。
- 判断: 差分に対する `--warnings-as-errors` のゲートは、今回は有効にしません。既存の 104 翻訳単位が失敗し、無関係な PR が赤くなるためです。`WarningsAsErrors` を一部だけ空にして実質的に無効化するのは、閾値の緩和にあたるため行いません。
- ゲート化の前提（未解決）: 既存の指摘 104 翻訳単位を直すこと。この作業の Issue は、本作業の時点では作成していません。解消後に、差分対象の `clang-tidy -p build --warnings-as-errors='*'` を整形検査と同じ形で追加します。

### 試験（CTest）

- CI: `ctest --test-dir build -C Release --output-on-failure` を実行します。テストが1件でも失敗すると job は失敗します。
- テストを無効化・除外して緑にしないこと。除外が必要な場合は、同じ行に Issue 番号を書きます（[手抜き禁止の規則](../../.claude/cloud-rules/NO_SHORTCUT_RULES.md)）。

### CI の緑（完了条件）

- プルリクエストを作成した後、GitHub の CI 結果で確認します。本作業はプッシュしていないため、この項目は未確認です。

## ローカルで同じ検査を行う

リポジトリのルートで、次のコマンドを実行します。整形検査の基点は `origin/main` を使います。

```bash
BASE_SHA="$(git merge-base origin/main HEAD)"
git diff --diff-filter=ACMR --name-only -z "$BASE_SHA...HEAD" -- '*.cpp' '*.hpp' '*.h' | xargs -0 --no-run-if-empty clang-format --dry-run --Werror
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DCMAKE_CXX_CLANG_TIDY=clang-tidy -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build build --config Release --parallel 2
ctest --test-dir build -C Release --output-on-failure
```

clang-tidy の全件測定は、上の build を終えた後に次のように行います。

```bash
git ls-files '*.cpp' | xargs -n1 clang-tidy -p build --warnings-as-errors='*' --quiet
```

## 判断記録

| 判断             | 採用             | 退けた案と理由                                                                       |
| -------------- | -------------- | ----------------------------------------------------------------------------- |
| 整形検査の対象        | 差分の C++ ファイル   | 全ファイル: 既存の 36 件で失敗するため退けました。                                                  |
| clang-tidy の扱い | 報告のみ（今回は変更しない） | 差分ゲートを有効化: 既存の 104 翻訳単位で失敗するため退けました。`WarningsAsErrors` の緩和: 閾値の緩和にあたるため退けました。 |
| CTest の扱い      | 失敗で job を失敗させる | 報告のみ: テストは完了条件の中心のため退けました。                                                    |

## 検査の範囲

- 整形検査は差分に含まれるファイルだけを対象にします。差分にない既存ファイルの整形は検査しません。
- clang-tidy の測定は、CMake が出力した 262 翻訳単位だけを対象にします。CMake の対象外のファイルは含みません。
- 本文書の数値は 2026-12-28 の測定値です。コードや `.clang-tidy` を変えたら、測定し直して数値を更新します。
