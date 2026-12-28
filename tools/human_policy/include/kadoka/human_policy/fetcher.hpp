#pragma once

// {
//   "責務": "人間棋譜の低負荷取得（間隔・jitter・backoff・resume・重複排除・キルスイッチ）を提供する（Issue #361 Gentle Fetcher）",
//   "補足": "HTTP通信そのものは FetchTransport の実装に任せる。実データ源の接続はデータ源と利用条件の確定後（Issue #361）"
// }

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace kadoka::human_policy {

/* {
  "責務": { "FetchedRecord": "取得元の1件の棋譜を保持する" },
  "フィールド": { "id": "取得元内で一意な識別子（重複排除の鍵）", "body": "取得元の形式のままの内容" }
} */
struct FetchedRecord {
    std::string id;
    std::string body;
};

/* {
  "責務": { "FetchResponse": "1回の要求の結果を保持する" },
  "フィールド": {
    "status": "HTTP相当の状態コード",
    "retry_after": "取得元が指定した待ち時間（指定が無ければ空）",
    "policy_version": "取得元の利用条件・APIの版",
    "records": "このページの棋譜",
    "next_cursor": "次の要求に使うカーソル",
    "end": "今は続きが無いことを示す"
  }
} */
struct FetchResponse {
    int status = 0;
    std::optional<std::chrono::milliseconds> retry_after;
    std::string policy_version;
    std::vector<FetchedRecord> records;
    std::string next_cursor;
    bool end = false;
};

/* {
  "責務": { "FetchTransport": "取得元への1回の要求を行う口" },
  "補足": "実装は Issue #361 のデータ源確定後に追加する。テストは偽の実装を使う"
} */
class FetchTransport {
  public:
    /* {
      "責務": { "~FetchTransport": "派生の破棄を安全にする" }
    } */
    virtual ~FetchTransport() = default;

    /* {
      "責務": { "get": "カーソルの位置から1ページを要求する" },
      "引数": { "cursor": "前回の next_cursor（初回は空）" },
      "戻り値": { "response": "状態コードと内容" }
    } */
    virtual FetchResponse get(const std::string& cursor) = 0;
};

/* {
  "責務": { "FetchCheckpoint": "再開に必要な位置と取得済みの識別子を保持する" },
  "フィールド": { "cursor": "次に要求するカーソル", "seen_ids": "保存済みの識別子" }
} */
struct FetchCheckpoint {
    std::string cursor;
    std::set<std::string> seen_ids;
};

/* {
  "責務": { "FileFetchStore": "取得した棋譜と再開位置をローカルのディレクトリへ保存する" },
  "フィールド": { "directory_": "保存先。records/ と checkpoint を置く" },
  "補足": "棋譜を先に書き、checkpoint を一時ファイルからの置き換えで更新する。途中で止まっても同じページを取り直すだけで壊れない"
} */
class FileFetchStore {
  public:
    /* {
      "責務": { "FileFetchStore": "保存先ディレクトリを作る" },
      "引数": { "directory": "保存先" },
      "副作用": "ディレクトリを作成する",
      "エラー": { "std::filesystem::filesystem_error": "作成できない場合" }
    } */
    explicit FileFetchStore(std::filesystem::path directory);

    /* {
      "責務": { "load": "保存済みの再開位置を読む" },
      "戻り値": { "checkpoint": "保存が無ければ空" },
      "エラー": { "std::runtime_error": "checkpoint が壊れている場合" }
    } */
    [[nodiscard]] FetchCheckpoint load() const;

    /* {
      "責務": { "commit": "新しい棋譜と再開位置を保存する" },
      "引数": { "records": "今回の新規の棋譜", "checkpoint": "保存後の再開位置" },
      "副作用": "ファイルを書き換える",
      "エラー": {
        "std::invalid_argument": "識別子が空、または長すぎてファイル名にできない場合",
        "std::runtime_error": "書き込みに失敗した場合"
      }
    } */
    void commit(const std::vector<FetchedRecord>& records, const FetchCheckpoint& checkpoint) const;

  private:
    std::filesystem::path directory_;
};

/* {
  "責務": { "FetcherConfig": "取得の負荷と停止条件を指定する" },
  "フィールド": {
    "terms_confirmed": "利用条件を人が確認済みの時だけ true。false では要求しない",
    "policy_version": "確認した時点の利用条件・APIの版",
    "min_interval": "要求の最小間隔",
    "jitter": "間隔に足す乱れの上限",
    "initial_backoff": "429・5xx の最初の待ち時間（失敗ごとに2倍）",
    "max_backoff": "backoff の上限（Retry-After は上限に関係なく守る）",
    "max_attempts": "同じページの試行回数の上限",
    "seed": "jitter の乱数の seed"
  },
  "補足": "同時要求数は常に1（直列の実装で、設定項目を持たない）"
} */
struct FetcherConfig {
    bool terms_confirmed = false;
    std::string policy_version;
    std::chrono::milliseconds min_interval{10000}; // 仮の値。データ源の利用条件確認後に決める (#361)
    std::chrono::milliseconds jitter{5000};        // 仮の値 (#361)
    std::chrono::milliseconds initial_backoff{60000}; // 仮の値 (#361)
    std::chrono::milliseconds max_backoff{3600000};   // 仮の値 (#361)
    std::size_t max_attempts = 6;                     // 仮の値 (#361)
    std::uint64_t seed = 0;
};

/* {
  "責務": { "FetchStop": "取得を止めた理由" },
  "フィールド": {
    "end_of_data": "今は続きが無い",
    "page_limit": "今回のページ数の上限に達した",
    "kill_switch": "停止指示を受けた",
    "policy_changed": "利用条件・APIの版が確認時と違う",
    "retries_exhausted": "429・5xx が続いた",
    "request_rejected": "再試行しない状態コード",
    "stalled": "続きがあるのにカーソルが進まない"
  }
} */
enum class FetchStop {
    end_of_data,
    page_limit,
    kill_switch,
    policy_changed,
    retries_exhausted,
    request_rejected,
    stalled
};

/* {
  "責務": { "FetchSummary": "1回の取得実行の結果" },
  "フィールド": { "stop": "停止理由", "requests": "要求回数", "stored": "新規保存数", "duplicates": "重複で捨てた数" }
} */
struct FetchSummary {
    FetchStop stop = FetchStop::end_of_data;
    std::size_t requests = 0;
    std::size_t stored = 0;
    std::size_t duplicates = 0;
};

/* {
  "責務": { "run_fetch": "保存済みの位置から低負荷で順に取得する" },
  "処理": [
    "要求の前に毎回、停止指示を確かめ、間隔とjitterだけ待つ",
    "429・5xx は backoff と Retry-After の長い方を追加で待って同じページを再試行する",
    "版が違う応答は保存せずに止める",
    "新規の識別子だけを保存し、checkpoint を更新する"
  ],
  "引数": {
    "transport": "取得元", "store": "保存先", "config": "負荷と停止条件", "max_pages": "今回取得するページ数の上限",
    "sleep": "待機の実行", "kill_switch": "true なら停止"
  },
  "戻り値": { "summary": "停止理由と件数" },
  "副作用": "取得元への要求、待機、ファイル書き込み",
  "エラー": { "std::invalid_argument": "利用条件が未確認、版が空、間隔や試行回数が不正、関数が未指定の場合" }
} */
FetchSummary run_fetch(FetchTransport& transport, const FileFetchStore& store, const FetcherConfig& config,
                       std::size_t max_pages, const std::function<void(std::chrono::milliseconds)>& sleep,
                       const std::function<bool()>& kill_switch);

} // namespace kadoka::human_policy
