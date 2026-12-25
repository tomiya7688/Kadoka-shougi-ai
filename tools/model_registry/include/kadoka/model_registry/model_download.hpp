#pragma once

/*
{
  "責務": {
    "model_download.hpp": "外部モデル配布物の取得、SHA-256照合、再試行、原子的な確定配置を提供する"
  },
  "補足": [
    "取得の通信方式は注入する ArtifactFetcher に任せ、本ヘッダは通信に依存しない",
    "確定配置は同じディレクトリの一時ファイルへ書いてから hard link で確定名を作り、一時ファイルを外す（既存の配置先は上書きしない）"
  ]
}
*/

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::model_registry {

/*
{
  "責務": {
    "FetchOutcome": "取得1回の結果の種類を表す"
  },
  "処理": [
    "delivered: 配布物の全体を sink へ渡し終えた（内容の正しさは未確認）",
    "retryable_failure: 通信断や一時的な失敗。同じ要求を再試行してよい",
    "permanent_failure: 再試行しても成功しない失敗（404、権限なしなど）"
  ]
}
*/
enum class FetchOutcome : std::uint8_t {
    delivered,
    retryable_failure,
    permanent_failure,
};

/*
{
  "責務": {
    "FetchReport": "取得1回の結果と、失敗時の人が読める理由を保持する"
  },
  "フィールド": {
    "outcome": "取得結果の種類",
    "message": "失敗理由。成功時は空でよい"
  }
}
*/
struct FetchReport {
    FetchOutcome outcome = FetchOutcome::permanent_failure;
    std::string message;
};

/*
{
  "責務": {
    "ByteSink": "取得した配布物のバイト列を受け取る呼び出し先の型"
  },
  "引数": {
    "chunk": "連続する配布物の断片。空でもよい"
  },
  "副作用": {
    "一時ファイル": "断片を末尾へ追記する。書込みに失敗した場合は std::runtime_error を投げる"
  }
}
*/
using ByteSink = std::function<void(std::string_view chunk)>;

/*
{
  "責務": {
    "ArtifactFetcher": "出典から配布物を取得し、断片を sink へ順に渡す通信処理の型"
  },
  "処理": [
    "出典の要求を1回だけ実行し、成功なら配布物の全バイトを sink へ渡す",
    "途中で失敗した場合は、渡した断片を取り消せないため、呼び出し側は試行ごとに一時ファイルを作り直す"
  ],
  "引数": {
    "source_reference": "出典識別子（manifest の source_reference と同じ値）",
    "sink": "断片を受け取る呼び出し先"
  },
  "戻り値": {
    "report": "取得結果と失敗理由"
  },
  "エラー": {
    "例外": "通信処理の内部例外は呼び出し元へそのまま伝播し、一時ファイルは削除される"
  }
}
*/
using ArtifactFetcher = std::function<FetchReport(std::string_view source_reference, const ByteSink& sink)>;

/*
{
  "責務": {
    "RetryPolicy": "取得の再試行回数と試行間の待ち時間を表す"
  },
  "フィールド": {
    "max_attempts": "最大試行回数。1以上10以下。既定値3は初回と再試行2回を意味する",
    "backoff": "試行の間に待つ時間。既定値500ms。0なら待たない"
  },
  "補足": [
    "再試行の対象は、通信の一時的失敗と、内容hashの不一致（取得途中の破損）",
    "永続的な失敗と配置先の衝突は再試行しない"
  ]
}
*/
struct RetryPolicy {
    std::uint32_t max_attempts = 3;
    std::chrono::milliseconds backoff{500};
};

/*
{
  "責務": {
    "DownloadProgress": "進捗通知1回分の値を表す"
  },
  "フィールド": {
    "attempt": "現在の試行番号（1始まり）",
    "downloaded_bytes": "現在の試行で一時ファイルへ書いたバイト数"
  }
}
*/
struct DownloadProgress {
    std::uint32_t attempt = 0;
    std::uint64_t downloaded_bytes = 0;
};

/*
{
  "責務": {
    "ProgressCallback": "断片を書くたびに進捗を受け取る通知の型。空の関数なら通知しない"
  },
  "引数": {
    "progress": "現在の進捗"
  }
}
*/
using ProgressCallback = std::function<void(const DownloadProgress& progress)>;

/*
{
  "責務": {
    "DownloadRequest": "1件の配布物を取得して配置する要求を表す"
  },
  "フィールド": {
    "source_reference": "出典識別子。空は不可",
    "expected_sha256": "期待する配布物のSHA-256。小文字16進64桁",
    "destination": "確定配置先のファイルパス。同名のファイルがあれば拒否する"
  }
}
*/
struct DownloadRequest {
    std::string source_reference;
    std::string expected_sha256;
    std::filesystem::path destination;
};

/*
{
  "責務": {
    "AttemptRecord": "試行1回の結果を記録し、後の再試行方針の調整に使えるようにする"
  },
  "フィールド": {
    "attempt": "試行番号（1始まり）",
    "outcome": "その試行の結果。verified は内容hash一致で配置直前、hash_mismatch は取得完了後のhash不一致",
    "downloaded_bytes": "その試行で書いたバイト数",
    "message": "失敗理由。成功時は空"
  }
}
*/
struct AttemptRecord {
    enum class Outcome : std::uint8_t {
        verified,
        retryable_failure,
        permanent_failure,
        hash_mismatch,
    };

    std::uint32_t attempt = 0;
    Outcome outcome = Outcome::permanent_failure;
    std::uint64_t downloaded_bytes = 0;
    std::string message;
};

/*
{
  "責務": {
    "DownloadResult": "成功した取得の結果を表す"
  },
  "フィールド": {
    "installed_path": "確定配置したファイルのパス",
    "sha256": "確定配置した配布物の実測SHA-256（小文字16進64桁）",
    "bytes": "配布物のバイト数",
    "attempts": "使った試行回数",
    "history": "試行ごとの記録"
  }
}
*/
struct DownloadResult {
    std::filesystem::path installed_path;
    std::string sha256;
    std::uint64_t bytes = 0;
    std::uint32_t attempts = 0;
    std::vector<AttemptRecord> history;
};

/*
{
  "責務": {
    "DownloadError": "取得・照合・配置の失敗を、種類付きで呼び出し元へ伝える"
  },
  "フィールド": {
    "code": "失敗の種類",
    "history": "失敗までの試行記録"
  },
  "補足": [
    "invalid_request: 要求または方針の値が不正（取得は開始しない）",
    "destination_exists: 配置先に既存ファイルがある（取得は開始しない、または配置直前に検出）",
    "permanent_failure: 取得処理が再試行しても成功しないと報告した",
    "retries_exhausted: 最大試行回数に達した",
    "io_failure: 一時ファイルの作成・書込み・配置に失敗した"
  ]
}
*/
class DownloadError : public std::runtime_error {
  public:
    enum class Code : std::uint8_t {
        invalid_request,
        destination_exists,
        permanent_failure,
        retries_exhausted,
        io_failure,
    };

    /*
    {
      "責務": {
        "DownloadError": "失敗の種類と理由を保持する"
      },
      "処理": [
        "1: 理由文を基底例外へ渡す",
        "2: 種類と試行記録を保存する"
      ],
      "引数": {
        "code": "失敗の種類",
        "message": "理由",
        "history": "失敗までの試行記録"
      },
      "戻り値": {}
    }
    */
    DownloadError(Code code, const std::string& message, std::vector<AttemptRecord> history);

    /*
    {
      "責務": {
        "code": "失敗の種類を返す"
      },
      "処理": [
        "1: 保存した種類を返す"
      ],
      "引数": {},
      "戻り値": {
        "code": "失敗の種類"
      }
    }
    */
    [[nodiscard]] Code code() const noexcept;

    /*
    {
      "責務": {
        "history": "失敗までの試行記録を返す"
      },
      "処理": [
        "1: 保存した記録への参照を返す"
      ],
      "引数": {},
      "戻り値": {
        "history": "試行記録"
      }
    }
    */
    [[nodiscard]] const std::vector<AttemptRecord>& history() const noexcept;

  private:
    Code code_;
    std::vector<AttemptRecord> history_;
};

/*
{
  "責務": {
    "sha256_file_hex": "ファイル内容のSHA-256を小文字16進64桁で返す"
  },
  "処理": [
    "1: ファイルを固定長の断片で順に読む",
    "2: 断片ごとにSHA-256へ更新する",
    "3: digestを16進にする"
  ],
  "引数": {
    "path": "照合するファイル"
  },
  "戻り値": {
    "digest": "小文字16進64桁"
  },
  "エラー": [
    "読込みに失敗した場合は DownloadError（io_failure）"
  ]
}
*/
[[nodiscard]] std::string sha256_file_hex(const std::filesystem::path& path);

/*
{
  "責務": {
    "is_sha256_hex_lower": "小文字16進64桁かを判定する"
  },
  "処理": [
    "1: 長さが64かを確かめる",
    "2: 各文字が 0-9 と a-f かを確かめる"
  ],
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "valid": "小文字16進64桁ならtrue"
  }
}
*/
[[nodiscard]] bool is_sha256_hex_lower(std::string_view value) noexcept;

/*
{
  "責務": {
    "is_source_reference_allowed": "出典識別子が許可一覧に完全一致するかを判定する（取得前の純粋な判定）"
  },
  "処理": [
    "1: 出典識別子が空、または4096 byte を超えるなら拒否する",
    "2: 許可一覧が空なら拒否する（既定は全拒否）",
    "3: 許可一覧のいずれかと1文字ずつ完全一致するかを確かめる"
  ],
  "引数": {
    "source_reference": "判定する出典識別子",
    "allowed_references": "許可する出典識別子の一覧"
  },
  "戻り値": {
    "allowed": "許可一覧に完全一致すればtrue"
  },
  "補足": [
    "仮の値（#40）: 一致規則は完全一致のみとする。URLの前方一致やホスト単位の許可は、Model Hub の信頼一覧の設計（未決）で決めるまで採らない",
    "通信処理や配置には関与しない。download_model_artifact を呼ぶ前に呼び出し側が使う"
  ]
}
*/
[[nodiscard]] bool is_source_reference_allowed(std::string_view source_reference,
                                               const std::vector<std::string>& allowed_references) noexcept;

/*
{
  "責務": {
    "download_model_artifact": "配布物を取得し、SHA-256を照合して原子的に配置する"
  },
  "処理": [
    "1: 要求と再試行方針を検証する",
    "2: 配置先の衝突を確かめる",
    "3: 試行ごとに一時ファイルへ取得し、進捗を通知する",
    "4: 取得結果を照合し、不一致・一時的失敗なら待って再試行する",
    "5: 一致したら同じディレクトリの一時ファイルを確定名へ hard link で結びつけ、一時ファイルを削除する"
  ],
  "引数": {
    "request": "取得要求",
    "fetcher": "通信処理",
    "policy": "再試行方針",
    "progress": "進捗通知。空なら通知しない"
  },
  "戻り値": {
    "result": "配置先・hash・試行記録"
  },
  "副作用": [
    "配置先ディレクトリを作成する",
    "一時ファイル <destination>.download.part を作成し、成功時に hard link で確定名を作って一時ファイルを削除、失敗時に削除する"
  ],
  "エラー": {
    "DownloadError": "種類は DownloadError::Code を参照"
  }
}
*/
[[nodiscard]] DownloadResult download_model_artifact(const DownloadRequest& request, const ArtifactFetcher& fetcher,
                                                     const RetryPolicy& policy, const ProgressCallback& progress);

} /* namespace kadoka::model_registry */
