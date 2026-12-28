/*
 * 対局画面を実際の Chrome で操作する検査（Issue #97）。
 *
 * 実行: node tests/ui_game_browser_test.js <Chrome のパス> <kadoka_game_ui_bridge のパス>
 * Chrome とは --remote-debugging-pipe（ファイル記述子 3 と 4）で通信するため、追加のパッケージは要らない。
 * 操作は、実際のマウスとキーの入力として送る。
 * 画面の定義（ui/game/analyzer_screen.json）は UI Analyzer（Issue #103）と共有し、ここでも同じ定義を確かめる。
 */
"use strict";

const assert = require("assert");
const childProcess = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");

const REPO = path.resolve(__dirname, "..");
const SCREEN = JSON.parse(fs.readFileSync(path.join(REPO, "ui", "game", "analyzer_screen.json"), "utf8"));
// 代表の画面サイズ（UI Analyzer と同じ 3 種）
const SIZES = [[1280, 800], [768, 1024], [375, 667]];
// 1 回の待ちの上限（ミリ秒）
const WAIT_MS = 10000;

/*
{
  "責務": { "startServer": "対局プロセスを中継する画面サーバーを、空きポートで起動する" },
  "処理": ["serve.py を起動する", "標準出力の URL を読む"],
  "引数": { "bridge": "kadoka_game_ui_bridge のパス" },
  "戻り値": { "promise": "{process, url} に解決する Promise" },
  "副作用": ["子プロセスを起動する"],
  "エラー": { "起動失敗": "URL を出さずに終了した時は Promise が拒否される" }
}
*/
function startServer(bridge) {
  const server = childProcess.spawn(
    "python3",
    ["-u", path.join(REPO, "tools", "ui_server", "serve.py"), "--port", "0", "--bridge", bridge],
    { stdio: ["ignore", "pipe", "inherit"] }
  );
  return new Promise((resolve, reject) => {
    let output = "";
    server.stdout.on("data", (chunk) => {
      output += chunk;
      const found = output.match(/http:\/\/127\.0\.0\.1:\d+/);
      if (found) {
        resolve({ process: server, url: found[0] });
      }
    });
    server.on("exit", (code) => reject(new Error("画面サーバーが終了しました: " + code)));
  });
}

/*
{
  "責務": { "startChrome": "headless の Chrome を起動し、DevTools の命令を送れるようにする" },
  "処理": ["パイプ接続で起動する", "NUL 区切りの JSON を読み、応答と通知に振り分ける"],
  "引数": { "executable": "Chrome のパス", "profile": "使い捨てのプロファイルの場所" },
  "戻り値": { "chrome": "{process, send, listeners}" },
  "副作用": ["子プロセスを起動する"],
  "エラー": { "命令の失敗": "send の Promise が拒否される" }
}
*/
function startChrome(executable, profile) {
  const browser = childProcess.spawn(
    executable,
    [
      "--headless=new", "--no-sandbox", "--disable-gpu", "--no-first-run",
      "--remote-debugging-pipe", "--user-data-dir=" + profile, "about:blank",
    ],
    { stdio: ["ignore", "ignore", "ignore", "pipe", "pipe"] }
  );
  const pending = new Map();
  const listeners = [];
  let buffer = "";
  let nextId = 0;
  browser.stdio[4].setEncoding("utf8");
  browser.stdio[4].on("data", (chunk) => {
    buffer += chunk;
    let end = buffer.indexOf("\0");
    while (end >= 0) {
      const message = JSON.parse(buffer.slice(0, end));
      buffer = buffer.slice(end + 1);
      end = buffer.indexOf("\0");
      const waiter = pending.get(message.id);
      if (waiter) {
        pending.delete(message.id);
        if (message.error) {
          waiter.reject(new Error(message.error.message));
        } else {
          waiter.resolve(message.result);
        }
      } else if (message.method) {
        listeners.forEach((listener) => listener(message));
      }
    }
  });
  const send = (method, params, sessionId) => new Promise((resolve, reject) => {
    nextId += 1;
    pending.set(nextId, { resolve, reject });
    browser.stdio[3].write(JSON.stringify({ id: nextId, method, params: params || {}, sessionId }) + "\0");
  });
  return { process: browser, send, listeners };
}

/*
{
  "責務": { "openPage": "画面を新しいタブで開き、入力と検査の操作をまとめた物を返す" },
  "処理": ["タブに接続する", "例外とコンソールエラーを記録する", "確認ダイアログは了承する", "画面を開いて盤面の描画を待つ"],
  "引数": { "chrome": "startChrome の戻り値", "url": "画面の URL" },
  "戻り値": { "page": "evaluate・waitFor・click・key・resize・errors などを持つ物" },
  "副作用": ["タブを作る"],
  "エラー": { "時間切れ": "waitFor が条件を待ち切れない時は例外" }
}
*/
async function openPage(chrome, url) {
  const target = await chrome.send("Target.createTarget", { url: "about:blank" });
  const attached = await chrome.send("Target.attachToTarget", { targetId: target.targetId, flatten: true });
  const sessionId = attached.sessionId;
  const send = (method, params) => chrome.send(method, params, sessionId);
  const errors = [];
  chrome.listeners.push((message) => {
    if (message.method === "Runtime.exceptionThrown") {
      errors.push(message.params.exceptionDetails.text);
    } else if (message.method === "Log.entryAdded" && message.params.entry.level === "error") {
      errors.push(message.params.entry.text);
    } else if (message.method === "Page.javascriptDialogOpening") {
      send("Page.handleJavaScriptDialog", { accept: true });
    }
  });
  await send("Runtime.enable");
  await send("Log.enable");
  await send("Page.enable");

  const evaluate = async (expression) => {
    const result = await send("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true });
    if (result.exceptionDetails) {
      throw new Error("画面内の式が失敗しました: " + expression);
    }
    return result.result.value;
  };
  // DOM の変化を監視して、条件が真になるまで待つ（定期的な確認はしない）
  const waitFor = (condition) => evaluate(`new Promise((resolve, reject) => {
    const check = () => Boolean(${condition});
    if (check()) { resolve(true); return; }
    const observer = new MutationObserver(() => {
      if (check()) { observer.disconnect(); clearTimeout(timer); resolve(true); }
    });
    const timer = setTimeout(() => { observer.disconnect(); reject(new Error("timeout")); }, ${WAIT_MS});
    observer.observe(document.documentElement, { subtree: true, childList: true, characterData: true, attributes: true });
  })`);
  const find = (testid) => `document.querySelector('[data-testid="${testid}"]')`;
  const waitText = (testid, text) => waitFor(`${find(testid)} && ${find(testid)}.textContent.includes(${JSON.stringify(text)})`);
  // 要素の中央を、実際のマウス入力で押す。別の要素が重なっていれば失敗する
  const click = async (testid) => {
    await waitFor(`${find(testid)} && !${find(testid)}.disabled`);
    const point = await evaluate(`(() => {
      const el = ${find(testid)};
      el.scrollIntoView({ block: "center", inline: "center" });
      const box = el.getBoundingClientRect();
      const x = box.x + box.width / 2;
      const y = box.y + box.height / 2;
      return { x, y, hit: el.contains(document.elementFromPoint(x, y)) };
    })()`);
    assert.ok(point.hit, testid + " が他の要素に隠れています");
    const event = { x: point.x, y: point.y, button: "left", clickCount: 1 };
    await send("Input.dispatchMouseEvent", Object.assign({ type: "mousePressed" }, event));
    await send("Input.dispatchMouseEvent", Object.assign({ type: "mouseReleased" }, event));
  };
  const key = async (name, shift) => {
    const codes = { Tab: [9, ""], Enter: [13, "\r"], Space: [32, " "] };
    const base = {
      key: name === "Space" ? " " : name, code: name,
      windowsVirtualKeyCode: codes[name][0], modifiers: shift ? 8 : 0,
    };
    await send("Input.dispatchKeyEvent", Object.assign({ type: "keyDown", text: codes[name][1] }, base));
    await send("Input.dispatchKeyEvent", Object.assign({ type: "keyUp" }, base));
  };
  const focused = () => evaluate(`document.activeElement.getAttribute("data-testid")`);
  // 目的の要素に焦点が来るまで Tab（shift なら逆順）を押す
  const tabTo = async (testid, shift) => {
    for (let count = 0; count < SCREEN.tab_max; count += 1) {
      await key("Tab", shift);
      if ((await focused()) === testid) {
        return;
      }
    }
    assert.fail("Tab で到達できません: " + testid);
  };
  const resize = (width, height) =>
    send("Emulation.setDeviceMetricsOverride", { width, height, deviceScaleFactor: 1, mobile: false });

  const open = async () => {
    // 通知を取りこぼさないよう、移動の命令より先に読み込み完了を待ち始める
    const loaded = new Promise((resolve) => {
      chrome.listeners.push((message) => {
        if (message.method === "Page.loadEventFired" && message.sessionId === sessionId) {
          resolve();
        }
      });
    });
    await send("Page.navigate", { url });
    await loaded;
    await waitFor(find("cell-7g"));
  };
  await open();
  return { evaluate, waitFor, waitText, find, click, key, focused, tabTo, resize, errors };
}

/*
{
  "責務": { "startNewGame": "「新しく対局する」を押し、平手の先手番になるまで待つ" },
  "処理": ["ボタンを押す", "指し手の一覧が空で先手番になるのを待つ"],
  "引数": { "page": "openPage の戻り値" },
  "戻り値": {},
  "副作用": ["対局を作り直す"],
  "エラー": { "時間切れ": "初期状態にならない" }
}
*/
async function startNewGame(page) {
  await page.click("new-game");
  await page.waitFor(`${page.find("move-list")}.children.length === 0 && ${page.find("turn")}.textContent === "手番: 先手"`);
}

/*
{
  "責務": { "playMoves": "盤面の升を順に押して指し、指し手の一覧に載るのを待つ" },
  "処理": ["移動元と移動先を押す", "成りの指定があれば確認ダイアログのボタンを押す", "一覧の件数が増えるのを待つ"],
  "引数": { "page": "openPage の戻り値", "moves": "[移動元, 移動先, 成りのボタン(省略可)] の並び" },
  "戻り値": {},
  "副作用": ["対局を進める"],
  "エラー": { "時間切れ": "手が受理されない" }
}
*/
async function playMoves(page, moves) {
  for (const [from, to, dialog] of moves) {
    const before = await page.evaluate(`${page.find("move-list")}.children.length`);
    await page.click("cell-" + from);
    await page.click("cell-" + to);
    if (dialog) {
      await page.click(dialog);
    }
    await page.waitFor(`${page.find("move-list")}.children.length === ${before + 1}`);
  }
}

/*
{
  "責務": { "testFullGame": "マウスだけで、開始・成り・持ち駒打ち・違法手・投了・再対局を通す" },
  "処理": ["角を交換して成る", "持ち駒の角を打つ", "違法手で盤面が変わらないことを確かめる", "投了して結果と操作停止を確かめる", "再対局して不成りを確かめる"],
  "引数": { "page": "openPage の戻り値" },
  "戻り値": {},
  "副作用": ["対局を進める"],
  "エラー": { "AssertionError": "期待と違う表示" }
}
*/
async function testFullGame(page) {
  await startNewGame(page);
  await playMoves(page, [["7g", "7f"], ["3c", "3d"], ["8h", "2b", "promote-yes"], ["3a", "2b"]]);
  await page.click("hand-black-B");
  await page.click("cell-5e");
  await page.waitText("move-list", "B*5e");
  await page.waitText("turn", "後手");
  // 後手の角を、行けない升へ動かそうとする（違法手）
  const board = `Array.from(document.querySelectorAll(".cell")).map((cell) => cell.textContent).join(",")`;
  const before = await page.evaluate(board);
  await page.click("cell-5a");
  await page.click("cell-5e");
  await page.waitText("message", "違法手");
  assert.strictEqual(await page.evaluate(board), before);
  await page.waitText("turn", "後手");
  await page.click("resign");
  await page.waitText("result", "先手の勝ち（投了）");
  await page.waitText("turn", "対局終了");
  assert.ok(await page.evaluate(`Array.from(document.querySelectorAll(".cell")).every((cell) => cell.disabled)`));

  await startNewGame(page);
  assert.ok(await page.evaluate(`${page.find("result")}.hidden`));
  await playMoves(page, [["7g", "7f"], ["3c", "3d"], ["8h", "2b", "promote-no"]]);
  await page.waitText("move-list", "8h2b");
  assert.strictEqual(await page.evaluate(`${page.find("cell-2b")}.textContent`), "角");
}

/*
{
  "責務": { "testCheckmate": "持ち駒を打って詰ませ、終局の結果が画面に出ることを確かめる" },
  "処理": ["詰みの 1 手前の局面を対局プロセスに作る", "画面の定期更新を待つ", "金を打つ"],
  "引数": { "page": "openPage の戻り値" },
  "戻り値": {},
  "副作用": ["対局を作り直して終わらせる"],
  "エラー": { "AssertionError": "詰みにならない" }
}
*/
async function testCheckmate(page) {
  await startNewGame(page);
  await page.evaluate(`fetch("/api/game", { method: "POST",
    body: JSON.stringify({ op: "new_game", sfen: "4k4/9/4P4/9/9/9/9/9/4K4 b G 1" }) }).then((r) => r.status)`);
  await page.waitFor(page.find("hand-black-G"));
  await page.click("hand-black-G");
  await page.click("cell-5b");
  await page.waitText("result", "先手の勝ち（詰み）");
}

/*
{
  "責務": { "testKeyboard": "Tab・Shift+Tab・Enter・Space だけで 2 手指す" },
  "処理": ["新しく対局する", "升を選ぶ", "再描画の後も焦点が残ることを確かめる", "行き先を決める"],
  "引数": { "page": "openPage の戻り値" },
  "戻り値": {},
  "副作用": ["対局を進める"],
  "エラー": { "AssertionError": "焦点が失われる、または指せない" }
}
*/
async function testKeyboard(page) {
  await startNewGame(page);
  await page.evaluate("document.activeElement.blur()");
  await page.tabTo("cell-7g", false);
  await page.key("Enter");
  assert.strictEqual(await page.focused(), "cell-7g", "駒を選んだ後に焦点が失われました");
  await page.tabTo("cell-7f", true);
  await page.key("Enter");
  await page.waitText("turn", "後手");
  assert.strictEqual(await page.focused(), "cell-7f", "指した後に焦点が失われました");
  await page.tabTo("cell-3c", true);
  await page.key("Space");
  await page.tabTo("cell-3d", false);
  await page.key("Space");
  await page.waitText("move-list", "3c3d");
}

/*
{
  "責務": { "testScreenDefinition": "UI Analyzer と共有する画面定義を、代表の画面サイズで確かめる" },
  "処理": ["要素の存在・表示・名前を確かめる", "横のはみ出しと升の重なりを確かめる", "操作の手順を実行する", "Tab の到達を確かめる"],
  "引数": { "page": "openPage の戻り値" },
  "戻り値": {},
  "副作用": ["画面サイズを変え、対局を進める"],
  "エラー": { "AssertionError": "定義と画面が合わない、または配置が崩れている" }
}
*/
async function testScreenDefinition(page) {
  for (const [width, height] of SIZES) {
    await page.resize(width, height);
    for (const operation of SCREEN.operations) {
      for (const step of operation.steps) {
        if (step.action === "click") {
          await page.click(step.testid);
        } else {
          assert.strictEqual(step.action, "expect_text");
          await page.waitText(step.testid, step.contains);
        }
      }
    }
    await startNewGame(page);
    const report = await page.evaluate(`(() => {
      const spec = ${JSON.stringify(SCREEN)};
      const find = (id) => document.querySelector('[data-testid="' + id + '"]');
      const boxes = Array.from(document.querySelectorAll(".cell")).map((cell) => cell.getBoundingClientRect());
      return {
        missing: spec.testids_present.concat(spec.testids_visible).filter((id) => !find(id)),
        invisible: spec.testids_visible.filter((id) => {
          const box = find(id).getBoundingClientRect();
          return box.width === 0 || box.height === 0 || box.x < 0 || box.right > innerWidth ||
            getComputedStyle(find(id)).visibility !== "visible";
        }),
        unnamed: spec.labelled.filter((id) => !(find(id).getAttribute("aria-label") || find(id).textContent).trim()),
        overflow: document.documentElement.scrollWidth - document.documentElement.clientWidth,
        overlap: boxes.some((a, i) => boxes.slice(i + 1).some((b) =>
          Math.min(a.right, b.right) - Math.max(a.left, b.left) > 1 &&
          Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top) > 1)),
      };
    })()`);
    assert.deepStrictEqual(report, { missing: [], invisible: [], unnamed: [], overflow: 0, overlap: false }, width + "px");
    await page.evaluate("document.activeElement.blur()");
    for (const testid of SCREEN.must_reach) {
      await page.tabTo(testid, false);
    }
  }
}

/*
{
  "責務": { "main": "画面サーバーと Chrome を起動し、全ての検査を実行して後始末する" },
  "処理": ["引数を確かめる", "起動して順に検査する", "画面の例外が無いことを確かめる", "子プロセスと一時ディレクトリを片付ける"],
  "引数": {},
  "戻り値": {},
  "副作用": ["子プロセスを起動・終了し、一時ディレクトリを作って消す"],
  "エラー": { "終了コード 1": "検査の失敗", "終了コード 2": "引数の不足" }
}
*/
async function main() {
  const [executable, bridge] = process.argv.slice(2);
  if (!executable || !bridge) {
    console.error("使い方: node tests/ui_game_browser_test.js <Chrome> <kadoka_game_ui_bridge>");
    process.exit(2);
  }
  const profile = fs.mkdtempSync(path.join(os.tmpdir(), "kadoka-game-browser-"));
  let server = null;
  let chrome = null;
  try {
    server = await startServer(bridge);
    chrome = startChrome(executable, profile);
    const page = await openPage(chrome, server.url + SCREEN.path);
    for (const test of [testFullGame, testCheckmate, testKeyboard, testScreenDefinition]) {
      await test(page);
      console.log("ok " + test.name);
    }
    assert.deepStrictEqual(page.errors, []);
  } finally {
    if (chrome) {
      const closed = new Promise((resolve) => chrome.process.on("exit", resolve));
      chrome.process.kill();
      await closed;
    }
    if (server) {
      server.process.kill("SIGINT");
    }
    fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 });
  }
}

main().catch((error) => {
  console.error(error.stack || error);
  process.exitCode = 1;
});
