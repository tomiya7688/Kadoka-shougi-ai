#include "kadoka/model_registry/https_fetcher.hpp"

#include <cstddef>
#include <curl/curl.h>
#include <exception>
#include <memory>
#include <string>
#include <string_view>

namespace kadoka::model_registry {
namespace {

/* 本文を受け取る状態。200以外の本文は配布物ではないため sink へ渡さない */
constexpr long kHttpOk = 200;
/* 待てば成功しうる状態 */
constexpr long kHttpRequestTimeout = 408;
constexpr long kHttpTooManyRequests = 429;
constexpr long kHttpServerErrorFirst = 500;
constexpr long kHttpServerErrorLast = 599;

/*
{
  "責務": {
    "TransferState": "1回の転送中に書込みcallbackが使う状態を保持する"
  },
  "フィールド": {
    "handle": "応答の状態を調べる curl handle",
    "sink": "配布物の断片の渡し先",
    "failure": "sink が投げた例外。C の関数境界を越えないように保持する"
  }
}
*/
struct TransferState {
    CURL* handle = nullptr;
    const ByteSink* sink = nullptr;
    std::exception_ptr failure;
};

/*
{
  "責務": {
    "write_body": "libcurl が受け取った本文を sink へ渡す"
  },
  "処理": [
    "1: 応答の状態が200でなければ転送を打ち切る",
    "2: 断片を sink へ渡し、例外は保持して転送を打ち切る"
  ],
  "引数": {
    "data": "断片の先頭",
    "size": "要素の大きさ（常に1）",
    "count": "要素数",
    "user": "TransferState"
  },
  "戻り値": {
    "consumed": "処理したbyte数。要求と違う値は libcurl への打ち切りの指示"
  }
}
*/
std::size_t write_body(char* data, std::size_t size, std::size_t count, void* user) noexcept {
    auto& state = *static_cast<TransferState*>(user);
    const std::size_t bytes = size * count;
    long status = 0;
    curl_easy_getinfo(state.handle, CURLINFO_RESPONSE_CODE, &status);
    if (status != kHttpOk)
        return bytes == 0 ? 1 : 0;
    try {
        (*state.sink)(std::string_view(data, bytes));
    } catch (...) {
        state.failure = std::current_exception();
        return bytes == 0 ? 1 : 0;
    }
    return bytes;
}

/*
{
  "責務": {
    "is_permanent_error": "再試行しても直らない libcurl の失敗かを判定する"
  },
  "引数": {
    "code": "libcurl の結果"
  },
  "戻り値": {
    "permanent": "証明書の検証、CA ファイル、URL、protocol、転送回数の失敗ならtrue"
  }
}
*/
bool is_permanent_error(const CURLcode code) noexcept {
    return code == CURLE_PEER_FAILED_VERIFICATION || code == CURLE_SSL_CACERT_BADFILE ||
           code == CURLE_SSL_CERTPROBLEM || code == CURLE_UNSUPPORTED_PROTOCOL || code == CURLE_URL_MALFORMAT ||
           code == CURLE_TOO_MANY_REDIRECTS;
}

/*
{
  "責務": {
    "classify": "転送の結果と応答の状態を FetchReport に変える"
  },
  "処理": [
    "1: 200以外の応答があれば状態で再試行の可否を決める",
    "2: 応答が200で転送も成功なら delivered",
    "3: それ以外は libcurl の失敗の種類で決める"
  ],
  "引数": {
    "code": "libcurl の結果",
    "status": "最後の応答の状態。応答が無ければ0"
  },
  "戻り値": {
    "report": "取得結果。理由にはURLを含めない（URLに認証用の値が入りうるため）"
  }
}
*/
FetchReport classify(const CURLcode code, const long status) {
    /* 転送の失敗では最後の状態が3xxになるため、libcurl の恒久的な失敗を先に扱う */
    if (is_permanent_error(code))
        return {FetchOutcome::permanent_failure, curl_easy_strerror(code)};
    if (status != 0 && status != kHttpOk) {
        const bool retryable = status == kHttpRequestTimeout || status == kHttpTooManyRequests ||
                               (status >= kHttpServerErrorFirst && status <= kHttpServerErrorLast);
        return {retryable ? FetchOutcome::retryable_failure : FetchOutcome::permanent_failure,
                "http status " + std::to_string(status)};
    }
    if (code == CURLE_OK && status == kHttpOk)
        return {FetchOutcome::delivered, ""};
    return {FetchOutcome::retryable_failure, curl_easy_strerror(code)};
}

/*
{
  "責務": {
    "fetch_once": "出典を HTTPS で1回取得する"
  },
  "処理": [
    "1: https 以外の出典を拒否する",
    "2: 検証・protocol・時間の条件を設定して転送する",
    "3: sink の例外があれば投げ直し、無ければ結果を分類する"
  ],
  "引数": {
    "options": "接続条件",
    "source_reference": "https の URL",
    "sink": "断片の渡し先"
  },
  "戻り値": {
    "report": "取得結果"
  },
  "エラー": {
    "例外": "sink の例外を伝播する"
  }
}
*/
FetchReport fetch_once(const HttpsFetcherOptions& options, const std::string_view source_reference,
                       const ByteSink& sink) {
    /* NUL を含むと C 文字列として途中で切れた別の URL になるため拒否する */
    if (!source_reference.starts_with("https://") || source_reference.find('\0') != std::string_view::npos)
        return {FetchOutcome::permanent_failure, "source reference must be an https URL"};
    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), &curl_easy_cleanup);
    if (!handle)
        return {FetchOutcome::retryable_failure, "cannot create transfer handle"};

    const std::string url(source_reference);
    const std::string ca_bundle = options.ca_bundle_path.string();
    TransferState state{handle.get(), &sink, nullptr};
    CURL* const curl = handle.get();
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    /* protocol の制限は必須なので、設定できない場合は取得しない */
    if (curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https") != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https") != CURLE_OK)
        return {FetchOutcome::permanent_failure, "cannot restrict transfer to https"};
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    if (!ca_bundle.empty())
        curl_easy_setopt(curl, CURLOPT_CAINFO, ca_bundle.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, options.max_redirects > 0 ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, options.max_redirects);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(options.connect_timeout.count()));
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, static_cast<long>(options.stall_timeout.count()));
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &write_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state);

    const CURLcode code = curl_easy_perform(curl);
    if (state.failure)
        std::rethrow_exception(state.failure);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    return classify(code, status);
}

} /* namespace */

/*
{
  "責務": {
    "make_https_artifact_fetcher": "HTTPS の出典を1回取得する ArtifactFetcher を作る"
  },
  "処理": [
    "1: 接続条件を検証する",
    "2: libcurl をプロセスで1回だけ初期化する",
    "3: 接続条件を保持した取得処理を返す"
  ],
  "引数": {
    "options": "接続条件"
  },
  "戻り値": {
    "fetcher": "通信処理"
  },
  "エラー": {
    "DownloadError": "invalid_request または io_failure"
  }
}
*/
ArtifactFetcher make_https_artifact_fetcher(const HttpsFetcherOptions& options) {
    if (options.connect_timeout.count() < 1 || options.stall_timeout.count() < 1 || options.max_redirects < 0)
        throw DownloadError(DownloadError::Code::invalid_request, "https fetcher options are out of range", {});
    static const CURLcode initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (initialized != CURLE_OK)
        throw DownloadError(DownloadError::Code::io_failure, "cannot initialize libcurl", {});
    return [options](const std::string_view source_reference, const ByteSink& sink) {
        return fetch_once(options, source_reference, sink);
    };
}

} /* namespace kadoka::model_registry */
