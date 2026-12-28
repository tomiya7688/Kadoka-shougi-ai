#pragma once

/*
{
  "責務": {
    "https_fetcher.hpp": "libcurl で HTTPS の配布物を取得する ArtifactFetcher を提供する"
  },
  "補足": [
    "libcurl がある環境だけで組み込む（kadoka_shogi_model_https_fetcher）。取得の核は libcurl に依存しない"
  ]
}
*/

#include "kadoka/model_registry/model_download.hpp"

#include <chrono>
#include <filesystem>

namespace kadoka::model_registry {

/*
{
  "責務": {
    "HttpsFetcherOptions": "HTTPS 取得の接続条件を表す"
  },
  "フィールド": {
    "ca_bundle_path": "信頼する CA 証明書ファイル。空なら libcurl の既定の信頼ストア",
    "connect_timeout": "接続確立の上限時間。1秒以上",
    "stall_timeout": "受信が毎秒1byte未満の状態を許す上限時間。1秒以上。全体の時間は制限しない",
    "max_redirects": "追従する転送の上限回数。0以上"
  }
}
*/
struct HttpsFetcherOptions {
    std::filesystem::path ca_bundle_path;
    std::chrono::seconds connect_timeout{30};
    std::chrono::seconds stall_timeout{60};
    long max_redirects = 5;
};

/*
{
  "責務": {
    "make_https_artifact_fetcher": "HTTPS の出典を1回取得する ArtifactFetcher を作る"
  },
  "処理": [
    "1: 接続条件を検証し、libcurl を初期化する",
    "2: 呼び出しごとに https の出典だけを取得し、状態200の本文を sink へ渡す",
    "3: 証明書と接続先名を常に検証し、転送先も https だけにする",
    "4: 状態408・429・5xxと通信の失敗は retryable、その他の状態・証明書・URL の誤りは permanent にする"
  ],
  "引数": {
    "options": "接続条件"
  },
  "戻り値": {
    "fetcher": "download_model_artifact へ渡す通信処理"
  },
  "エラー": {
    "DownloadError": "接続条件が範囲外なら invalid_request、libcurl の初期化失敗は io_failure",
    "例外": "取得中に sink が投げた例外は呼び出し元へ伝播する"
  }
}
*/
[[nodiscard]] ArtifactFetcher make_https_artifact_fetcher(const HttpsFetcherOptions& options = {});

} /* namespace kadoka::model_registry */
