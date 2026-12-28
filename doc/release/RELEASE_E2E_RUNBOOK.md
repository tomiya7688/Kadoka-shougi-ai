# リリース前E2E検査の実行手順

- 目的: リリース候補の配布成果物に対して、リリース前E2E検査を実行し、報告を保存する手順を示します。
- 状態: 実装済みです。
- 最終確認日: 2026-12-28
- 関連文書: [リリース前E2E検査（設計）](RELEASE_E2E.md)

## 要約

ローカルでも GitHub でも、同じ実行器を使います。報告先は1回の実行ごとに分けてください。同じ報告先で同時に実行すると、ロックで拒否されます。

## ローカルで実行する

仮対戦と対局履歴の検査に Python 3 を使います（#104）。

1. 配布成果物を作ります。

   ```sh
   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
   cmake --build build --config Release --parallel 2
   cmake --install build --config Release --prefix build/stage
   ```

2. 実行器を実行します。

   ```sh
   bash tools/release_e2e/run_release_e2e.sh build/stage build/release-e2e
   ```

3. 結果を確認します。報告は `build/release-e2e/summary.md` に出ます。各検査のログは同じ場所の `<検査名>.log` です。終了コードが 0 なら合格、1 なら release blocker があります。

## GitHub で実行する

1. GitHub の Actions で `Release E2E (Linux)` を選び、手動で実行します（`workflow_dispatch`）。
2. 実行が終わったら、`release-e2e-report` の成果物を取得します。中の `summary.md` から、各検査のログを見られます。
3. 再実行する時も、成果物は上書きされます。

## 失敗時の対応

- 配置が無い: 配布成果物の作り方を確認します（`cmake --install` の出力先）。
- 検査が失敗: 該当のログを読み、原因を直してから、配布成果物を作り直して再実行します。
- 報告を書けない: 報告先の権限と空き容量を確認します。
- 同時実行で拒否された: 先に進んでいる実行の終了を待つか、別の報告先を使います。
