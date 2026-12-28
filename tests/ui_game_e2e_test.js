// 対局画面（ui/game/）を実際のブラウザで操作する通し検査（Issue #97）。
// 実行: KADOKA_GAME_UI_BRIDGE=<kadoka_game_ui_bridge のパス> node tests/ui_game_e2e_test.js
// Playwright の場所は KADOKA_GAME_UI_PLAYWRIGHT または UI_ANALYZER_PLAYWRIGHT、Chromium は KADOKA_GAME_UI_CHROMIUM で指定できる。
// 終了コード: 0 は合格、1 は失敗、77 はブラウザが使えず実行していない（KADOKA_GAME_UI_REQUIRE_BROWSER=1 なら 1）。
// KADOKA_GAME_UI_SHOTS にディレクトリを指定すると、画面サイズごとの画像を書き出す。

"use strict";

const assert = require("assert");
const childProcess = require("child_process");
const path = require("path");

const REPO = path.resolve(__dirname, "..");
const DEFINITION = require(path.join(REPO, "tools", "game_ui_bridge", "analyzer_screen.json"));
// 実行できない時の終了コード（CTest の SKIP_RETURN_CODE と合わせる）
const NOT_RUN = 77;
// 1 回の表示を待つ上限（ミリ秒）
const WAIT_MS = 10000;
// 角交換から角と金を打って詰ます 9 手（成り・不成りの選択と持ち駒打ちを含み、先手の勝ち）
const MATE_GAME = ["7g7f", "3c3d", "8h2b+", "3a2b", "B*5b", "6a7b", "5b4a", "B*7d", "G*5b"];

/*
{
  "責務": { "startServer": "対局プロセスを中継する画面サーバーを空きポートで起動する" },
  "処理": ["serve.py を子プロセスで起動する", "最初の出力から待ち受け先を読む"],
  "引数": {},
  "戻り値": { "server": "子プロセス（process）と基準の URL（url）" },
  "副作用": ["子プロセスを起動する"],
  "エラー": { "Error": "対局プロセスの指定が無い、またはサーバーが起動しない" }
}
*/
function startServer() {
  const bridge = process.env.KADOKA_GAME_UI_BRIDGE;
  if (!bridge) {
    return Promise.reject(new Error("KADOKA_GAME_UI_BRIDGE に kadoka_game_ui_bridge を指定してください"));
  }
  const python = process.env.KADOKA_PYTHON || (process.platform === "win32" ? "python" : "python3");
  const child = childProcess.spawn(
    python,
    ["-u", path.join(REPO, "tools", "ui_server", "serve.py"), "--port", "0", "--bridge", bridge],
    { stdio: ["ignore", "pipe", "inherit"], env: Object.assign({}, process.env, { PYTHONIOENCODING: "utf-8" }) }
  );
  return new Promise((resolve, reject) => {
    child.on("error", reject);
    child.on("exit", (code) => reject(new Error("画面サーバーが終了しました: " + code)));
    child.stdout.once("data", (data) => {
      const match = String(data).match(/http:\/\/127\.0\.0\.1:\d+/);
      if (match) {
        resolve({ process: child, url: match[0] });
      } else {
        reject(new Error("待ち受け先が読めません: " + data));
      }
    });
  });
}

/*
{
  "責務": { "byId": "data-testid の要素を指す" },
  "処理": ["属性セレクタの locator を作る"],
  "引数": { "page": "対象のページ", "testid": "data-testid の値" },
  "戻り値": { "locator": "Playwright の locator" },
  "副作用": [],
  "エラー": {}
}
*/
function byId(page, testid) {
  return page.locator('[data-testid="' + testid + '"]');
}

/*
{
  "責務": { "waitText": "要素の文字列が条件を満たすまで待つ" },
  "処理": ["表示されている要素の文字列に、期待する部分文字列が入るまで待つ"],
  "引数": { "page": "対象のページ", "testid": "data-testid の値", "part": "含まれるべき文字列" },
  "戻り値": {},
  "副作用": [],
  "エラー": { "Error": "時間内に条件を満たさない" }
}
*/
async function waitText(page, testid, part) {
  await byId(page, testid).filter({ hasText: part }).waitFor({ state: "visible", timeout: WAIT_MS });
}

/*
{
  "責務": { "waitMoves": "指し手の一覧が指定の手数になるまで待つ" },
  "処理": ["一覧の項目数が一致するまで待つ"],
  "引数": { "page": "対象のページ", "count": "期待する手数" },
  "戻り値": {},
  "副作用": [],
  "エラー": { "Error": "時間内に一致しない" }
}
*/
async function waitMoves(page, count) {
  await page.waitForFunction(
    (expected) => document.querySelectorAll('[data-testid="move-list"] li').length === expected,
    count,
    { timeout: WAIT_MS }
  );
}

/*
{
  "責務": { "newGame": "新規対局を押し、応答が反映されるまで待つ" },
  "処理": ["new_game の応答を待ち受ける", "操作する", "指し手の一覧が空になるのを待つ"],
  "引数": { "page": "対象のページ", "activate": "新規対局ボタンを操作する関数（省略時はクリック）" },
  "戻り値": {},
  "副作用": ["対局を作り直す"],
  "エラー": { "Error": "応答が無い" }
}
*/
async function newGame(page, activate) {
  const response = page.waitForResponse(
    (r) => r.url().endsWith("/api/game") && (r.request().postData() || "").includes("new_game"),
    { timeout: WAIT_MS }
  );
  await (activate ? activate() : byId(page, "new-game").click());
  await response;
  await waitMoves(page, 0);
}

/*
{
  "責務": { "focusedId": "焦点のある要素の data-testid を返す" },
  "処理": ["activeElement の属性を読む"],
  "引数": { "page": "対象のページ" },
  "戻り値": { "testid": "data-testid の値。無ければ null" },
  "副作用": [],
  "エラー": {}
}
*/
function focusedId(page) {
  return page.evaluate(() => document.activeElement && document.activeElement.getAttribute("data-testid"));
}

/*
{
  "責務": { "tabTo": "Tab キーだけで指定の要素へ焦点を移す" },
  "処理": ["焦点が目的の要素になるまで Tab を押す"],
  "引数": { "page": "対象のページ", "testid": "移したい要素の data-testid", "max": "押す回数の上限（省略可）" },
  "戻り値": {},
  "副作用": ["焦点を移す"],
  "エラー": { "AssertionError": "上限まで押しても到達しない" }
}
*/
async function tabTo(page, testid, max) {
  for (let count = 0; count < (max || 200); count += 1) {
    if ((await focusedId(page)) === testid) {
      return;
    }
    await page.keyboard.press("Tab");
  }
  assert.fail(testid + " に Tab で到達できません");
}

/*
{
  "責務": { "playByMouse": "USI の指し手を1手、盤面と持ち駒のクリックで指す" },
  "処理": ["打ちは持ち駒と行き先、移動は元と先の升を押す", "選べる時は成り・不成りのボタンを押す", "手数が増えるのを待つ"],
  "引数": { "page": "対象のページ", "usi": "指し手", "ply": "この手の後の手数", "color": "指す側（black か white）" },
  "戻り値": {},
  "副作用": ["対局を進める"],
  "エラー": { "Error": "手が反映されない" }
}
*/
async function playByMouse(page, usi, ply, color) {
  if (usi.charAt(1) === "*") {
    await byId(page, "hand-" + color + "-" + usi.charAt(0)).click();
    await byId(page, "cell-" + usi.slice(2, 4)).click();
  } else {
    await byId(page, "cell-" + usi.slice(0, 2)).click();
    await byId(page, "cell-" + usi.slice(2, 4)).click();
    if (await byId(page, "promotion-dialog").isVisible()) {
      await byId(page, usi.endsWith("+") ? "promote-yes" : "promote-no").click();
    }
  }
  await waitMoves(page, ply);
}

/*
{
  "責務": { "playByKeyboard": "USI の指し手を1手、Tab・Enter・Space だけで指す" },
  "処理": ["駒へ Tab で移り Enter で選ぶ", "選んだ後も焦点が残ることを確かめる", "行き先へ Tab で移り Space で指す", "成りの選択もキーで行う"],
  "引数": { "page": "対象のページ", "usi": "指し手", "ply": "この手の後の手数", "color": "指す側（black か white）" },
  "戻り値": {},
  "副作用": ["対局を進める"],
  "エラー": { "AssertionError": "焦点が失われる、または到達できない", "Error": "手が反映されない" }
}
*/
async function playByKeyboard(page, usi, ply, color) {
  const drop = usi.charAt(1) === "*";
  const source = drop ? "hand-" + color + "-" + usi.charAt(0) : "cell-" + usi.slice(0, 2);
  await tabTo(page, source);
  await page.keyboard.press("Enter");
  assert.strictEqual(await focusedId(page), source, "選んだ後に焦点が失われました: " + usi);
  await tabTo(page, "cell-" + usi.slice(2, 4));
  await page.keyboard.press("Space");
  if (await byId(page, "promotion-dialog").isVisible()) {
    await tabTo(page, usi.endsWith("+") ? "promote-yes" : "promote-no", 10);
    await page.keyboard.press("Enter");
  }
  await waitMoves(page, ply);
}

/*
{
  "責務": { "boardText": "盤面の全升の表示を1つの文字列にする" },
  "処理": ["升の読み上げ名を順に連結する"],
  "引数": { "page": "対象のページ" },
  "戻り値": { "text": "盤面の内容" },
  "副作用": [],
  "エラー": {}
}
*/
function boardText(page) {
  return page.evaluate(() =>
    Array.from(document.querySelectorAll("#board .cell"), (cell) => cell.getAttribute("aria-label")).join("|")
  );
}

/*
{
  "責務": { "checkMateEnd": "詰みの終局表示と、終局後に盤面が操作できないことを確かめる" },
  "処理": ["結果と手番の表示を確かめる", "盤面と投了が無効なことを確かめる"],
  "引数": { "page": "対象のページ" },
  "戻り値": {},
  "副作用": [],
  "エラー": { "AssertionError": "表示が違う" }
}
*/
async function checkMateEnd(page) {
  await waitText(page, "result", "先手の勝ち（詰み）");
  await waitText(page, "turn", "対局終了");
  assert.strictEqual(await byId(page, "cell-5i").isDisabled(), true);
  assert.strictEqual(await byId(page, "resign").isDisabled(), true);
}

/*
{
  "責務": { "runStep": "画面定義の操作手順を1つ実行する" },
  "処理": ["click は押す", "expect_text は指定の文字列が出るまで待つ"],
  "引数": { "page": "対象のページ", "step": "action と testid を持つ手順" },
  "戻り値": {},
  "副作用": ["画面を操作する"],
  "エラー": { "Error": "未知の action、または条件を満たさない" }
}
*/
async function runStep(page, step) {
  if (step.action === "click") {
    if (step.testid === "new-game") {
      await newGame(page);
    } else {
      await byId(page, step.testid).click();
    }
  } else if (step.action === "expect_text") {
    await waitText(page, step.testid, step.contains);
  } else {
    throw new Error("未対応の action です: " + step.action);
  }
}

// 検査の一覧。各検査は、読み込み直して新しい対局にしたページを受け取る
const CHECKS = [
  [
    "mouse: 開始から成り・持ち駒打ちを含む詰みまで指し、再対局できる",
    async (page) => {
      for (let i = 0; i < MATE_GAME.length; i += 1) {
        await playByMouse(page, MATE_GAME[i], i + 1, i % 2 === 0 ? "black" : "white");
      }
      await checkMateEnd(page);
      await newGame(page);
      await waitText(page, "turn", "手番: 先手");
      assert.strictEqual(await byId(page, "result").isVisible(), false);
    }
  ],
  [
    "keyboard: Tab・Enter・Space だけで詰みまで指し、焦点が新規対局へ移る",
    async (page) => {
      for (let i = 0; i < MATE_GAME.length; i += 1) {
        await playByKeyboard(page, MATE_GAME[i], i + 1, i % 2 === 0 ? "black" : "white");
      }
      await checkMateEnd(page);
      assert.strictEqual(await focusedId(page), "new-game");
      await newGame(page, () => page.keyboard.press("Enter"));
      await waitText(page, "turn", "手番: 先手");
    }
  ],
  [
    "keyboard: Escape で成りの選択を取り消すと、手は進まず選択も残らない",
    async (page) => {
      for (let i = 0; i < 2; i += 1) {
        await playByMouse(page, MATE_GAME[i], i + 1, i % 2 === 0 ? "black" : "white");
      }
      await byId(page, "cell-8h").click();
      await byId(page, "cell-2b").click();
      await byId(page, "promotion-dialog").waitFor({ state: "visible", timeout: WAIT_MS });
      await page.keyboard.press("Escape");
      await byId(page, "promotion-dialog").waitFor({ state: "hidden", timeout: WAIT_MS });
      await waitMoves(page, 2);
      assert.strictEqual(await page.locator("#board .selected, #board .target").count(), 0);
    }
  ],
  [
    "違法手: 理由を表示し、盤面と手番を変えず、指し直せる",
    async (page) => {
      const before = await boardText(page);
      await byId(page, "cell-7g").click();
      await byId(page, "cell-7d").click();
      await waitText(page, "message", "違法手");
      assert.strictEqual(await boardText(page), before);
      await waitText(page, "turn", "手番: 先手");
      await playByMouse(page, "7g7f", 1, "black");
      assert.strictEqual(await byId(page, "message").isVisible(), false);
    }
  ],
  [
    "投了: 確認の取り消しでは続き、承認すると相手の勝ちになる",
    async (page) => {
      page.once("dialog", (dialog) => dialog.dismiss());
      await byId(page, "resign").click();
      await waitText(page, "turn", "手番: 先手");
      page.once("dialog", (dialog) => dialog.accept());
      await tabTo(page, "resign");
      await page.keyboard.press("Enter");
      await waitText(page, "result", "後手の勝ち（投了）");
      await waitText(page, "turn", "対局終了");
    }
  ],
  [
    "視認: 3つの画面サイズで、盤面・持ち駒・手番・時間・結果が見え、横にはみ出さない",
    async (page) => {
      for (let i = 0; i < 4; i += 1) {
        await playByMouse(page, MATE_GAME[i], i + 1, i % 2 === 0 ? "black" : "white");
      }
      for (const size of DEFINITION.sizes) {
        await page.setViewportSize({ width: size.width, height: size.height });
        for (const testid of DEFINITION.screens[0].testids_visible.concat(["hand-black-B", "hand-white-B", "move-list"])) {
          assert.ok(await byId(page, testid).isVisible(), size.name + ": " + testid + " が見えません");
        }
        const overflow = await page.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
        assert.ok(overflow <= 0, size.name + ": 横に " + overflow + "px はみ出しています");
        assert.match(await byId(page, "clock-black").textContent(), /^\d+:\d\d/);
        assert.match(await byId(page, "clock-white").textContent(), /^\d+:\d\d/);
        if (process.env.KADOKA_GAME_UI_SHOTS) {
          await page.screenshot({ path: path.join(process.env.KADOKA_GAME_UI_SHOTS, size.name + ".png"), fullPage: true });
        }
      }
    }
  ],
  [
    "UI Analyzer の画面定義: 要素・名前・Tab の到達・操作手順が実際の画面と一致する",
    async (page) => {
      const screen = DEFINITION.screens[0];
      for (const testid of screen.testids_visible.concat(screen.testids_present, [screen.error_region])) {
        assert.strictEqual(await byId(page, testid).count(), 1, testid + " がありません");
      }
      for (const testid of screen.labelled) {
        const name = await byId(page, testid).evaluate((el) => (el.getAttribute("aria-label") || el.textContent).trim());
        assert.ok(name, testid + " に名前がありません");
      }
      for (const testid of screen.must_reach) {
        await page.reload();
        await byId(page, "cell-7g").waitFor({ timeout: WAIT_MS });
        await tabTo(page, testid, screen.tab_max);
      }
      for (const operation of screen.operations) {
        for (const step of operation.steps) {
          await runStep(page, step);
        }
      }
    }
  ]
];

/*
{
  "責務": { "launch": "Playwright と Chromium を用意する" },
  "処理": ["Playwright を読み込み、headless の Chromium を起動する"],
  "引数": {},
  "戻り値": { "browser": "起動したブラウザ" },
  "副作用": ["ブラウザを起動する"],
  "エラー": { "Error": "Playwright または Chromium が無い" }
}
*/
async function launch() {
  const playwright = require(
    process.env.KADOKA_GAME_UI_PLAYWRIGHT || process.env.UI_ANALYZER_PLAYWRIGHT || "playwright"
  );
  const executablePath = process.env.KADOKA_GAME_UI_CHROMIUM || process.env.UI_ANALYZER_CHROMIUM || undefined;
  return playwright.chromium.launch({ executablePath: executablePath });
}

/*
{
  "責務": { "main": "ブラウザと画面サーバーを起動し、全検査を実行する" },
  "処理": ["ブラウザが使えなければ未実行の終了コードを返す", "検査ごとに新しいサーバーとページで実行する", "未処理の例外とコンソールのエラーも失敗にする"],
  "引数": {},
  "戻り値": { "code": "終了コード（0 合格、1 失敗、77 未実行）" },
  "副作用": ["ブラウザと画面サーバーを起動して止める", "標準出力へ結果を書く"],
  "エラー": {}
}
*/
async function main() {
  let browser;
  try {
    browser = await launch();
  } catch (error) {
    console.log("ブラウザを使えないため実行していません: " + error.message);
    return process.env.KADOKA_GAME_UI_REQUIRE_BROWSER === "1" ? 1 : NOT_RUN;
  }
  let failures = 0;
  try {
    for (const [name, run] of CHECKS) {
      let server = null;
      let context = null;
      try {
        server = await startServer();
        context = await browser.newContext({ viewport: { width: 1280, height: 800 } });
        const page = await context.newPage();
        page.setDefaultTimeout(WAIT_MS);
        const errors = [];
        page.on("pageerror", (error) => errors.push(error.message));
        page.on("console", (message) => message.type() === "error" && errors.push(message.text()));
        await page.goto(server.url + "/game/index.html");
        await byId(page, "cell-7g").waitFor();
        await run(page);
        assert.deepStrictEqual(errors, []);
        console.log("ok   " + name);
      } catch (error) {
        failures += 1;
        console.log("FAIL " + name + ": " + error.message);
      } finally {
        if (context) {
          await context.close();
        }
        if (server) {
          server.process.kill();
        }
      }
    }
  } finally {
    await browser.close();
  }
  console.log(failures === 0 ? "全 " + CHECKS.length + " 件の検査が通りました" : failures + " 件失敗しました");
  return failures === 0 ? 0 : 1;
}

main().then((code) => {
  process.exitCode = code;
});
