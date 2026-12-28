#include "kadoka/model_registry/https_fetcher.hpp"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

namespace mr = kadoka::model_registry;

/*
{
  "責務": {
    "check": "条件違反をテスト失敗として報告する"
  },
  "引数": {
    "condition": "検査結果",
    "message": "失敗理由"
  },
  "戻り値": {}
}
*/
void check(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "expect_fetch": "1回の取得の結果と受信内容を確かめる"
  },
  "処理": [
    "1: 取得して断片を連結する",
    "2: 結果の種類と内容を比べる"
  ],
  "引数": {
    "fetcher": "通信処理",
    "url": "出典",
    "outcome": "期待する結果",
    "body": "期待する受信内容"
  },
  "戻り値": {}
}
*/
void expect_fetch(const mr::ArtifactFetcher& fetcher, const std::string& url, const mr::FetchOutcome outcome,
                  const std::string_view body) {
    std::string received;
    const auto report = fetcher(url, [&](const std::string_view chunk) { received.append(chunk); });
    check(report.outcome == outcome, "unexpected outcome for " + url + ": " + report.message);
    check(received == body, "unexpected body for " + url);
}

} /* namespace */

/*
{
  "責務": {
    "main": "手元の HTTPS server に対して取得の分類と検証を確かめる"
  },
  "処理": [
    "1: 成功・転送・状態・途中切断・証明書・protocol の場合を順に確かめる",
    "2: sink の例外が伝わることを確かめる"
  ],
  "引数": {
    "argv[1]": "server の基底 URL（https）",
    "argv[2]": "server の自己署名証明書のパス",
    "argv[3]": "何も待ち受けていない URL"
  },
  "戻り値": {
    "status": "全て通れば0、失敗は1、引数不足は2"
  }
}
*/
int main(const int argc, char** argv) {
    if (argc != 4)
        return 2;
    try {
        const std::string base = argv[1];
        mr::HttpsFetcherOptions options;
        options.ca_bundle_path = argv[2];
        options.connect_timeout = std::chrono::seconds(5);
        options.stall_timeout = std::chrono::seconds(5);
        const auto fetcher = mr::make_https_artifact_fetcher(options);
        using Outcome = mr::FetchOutcome;
        const std::string payload(200000, 'm');

        expect_fetch(fetcher, base + "/model", Outcome::delivered, payload);
        expect_fetch(fetcher, base + "/redirect", Outcome::delivered, payload);
        expect_fetch(fetcher, base + "/downgrade", Outcome::permanent_failure, "");
        expect_fetch(fetcher, base + "/loop", Outcome::permanent_failure, "");
        expect_fetch(fetcher, base + "/missing", Outcome::permanent_failure, "");
        expect_fetch(fetcher, base + "/busy", Outcome::retryable_failure, "");
        expect_fetch(fetcher, base + "/limited", Outcome::retryable_failure, "");
        expect_fetch(fetcher, base + "/truncated", Outcome::retryable_failure, "half");
        expect_fetch(fetcher, argv[3], Outcome::retryable_failure, "");
        expect_fetch(fetcher, "http://127.0.0.1/model", Outcome::permanent_failure, "");
        expect_fetch(fetcher, "file:///etc/hostname", Outcome::permanent_failure, "");
        /* 信頼していない証明書は拒否する */
        expect_fetch(mr::make_https_artifact_fetcher(), base + "/model", Outcome::permanent_failure, "");

        bool propagated = false;
        try {
            static_cast<void>(
                fetcher(base + "/model", [](std::string_view) { throw std::runtime_error("sink failed"); }));
        } catch (const std::runtime_error& error) {
            propagated = std::string_view(error.what()) == "sink failed";
        }
        check(propagated, "sink exception must propagate");

        bool rejected = false;
        try {
            options.connect_timeout = std::chrono::seconds(0);
            static_cast<void>(mr::make_https_artifact_fetcher(options));
        } catch (const mr::DownloadError& error) {
            rejected = error.code() == mr::DownloadError::Code::invalid_request;
        }
        check(rejected, "zero timeout must be rejected");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
