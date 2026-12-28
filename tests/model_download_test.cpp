#include "kadoka/model_registry/model_download.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace mr = kadoka::model_registry;

/*
{
  "責務": {
    "check": "条件違反をテスト失敗として報告する"
  },
  "処理": [
    "1: falseなら理由付き例外を投げる"
  ],
  "引数": {
    "condition": "検査結果",
    "message": "失敗理由"
  },
  "戻り値": {}
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "TestDirectory": "作成した一時ディレクトリだけを片付ける"
  },
  "フィールド": {
    "path": "テスト専用ディレクトリ"
  }
}
*/
struct TestDirectory {
    std::filesystem::path path;

    /*
    {
      "責務": {
        "TestDirectory": "一時ディレクトリを作る"
      },
      "処理": [
        "1: 時刻から専用名を作成する"
      ],
      "引数": {},
      "戻り値": {
        "directory": "専用ディレクトリ"
      }
    }
    */
    TestDirectory() {
        path = std::filesystem::temp_directory_path() /
               ("kadoka-model-download-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(path);
    }

    /*
    {
      "責務": {
        "~TestDirectory": "テスト用ディレクトリを削除する"
      },
      "処理": [
        "1: 専用ディレクトリを再帰的に削除する"
      ],
      "引数": {},
      "戻り値": {}
    }
    */
    ~TestDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

/*
{
  "責務": {
    "read_file": "ファイルの全バイトを読む"
  },
  "処理": [
    "1: バイナリとして開く",
    "2: 全体を文字列にする"
  ],
  "引数": {
    "path": "読むファイル"
  },
  "戻り値": {
    "content": "読んだ内容"
  }
}
*/
std::string read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    check(static_cast<bool>(input), "test file must be readable");
    return std::string(std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{});
}

/*
{
  "責務": {
    "write_file": "テスト用のファイルを作る"
  },
  "処理": [
    "1: バイナリとして書く"
  ],
  "引数": {
    "path": "作るファイル",
    "content": "書く内容"
  },
  "戻り値": {}
}
*/
void write_file(const std::filesystem::path& path, const std::string& content) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << content;
}

/*
{
  "責務": {
    "expect_code": "関数が指定した種類の DownloadError を投げることを確かめる"
  },
  "処理": [
    "1: 関数を実行する",
    "2: DownloadError の種類を比べる",
    "3: 別の例外や無例外は失敗とする"
  ],
  "引数": {
    "action": "実行する処理",
    "code": "期待する種類"
  },
  "戻り値": {
    "matched": "期待どおりならtrue"
  }
}
*/
bool expect_code(const std::function<void()>& action, const mr::DownloadError::Code code) {
    try {
        action();
    } catch (const mr::DownloadError& error) {
        return error.code() == code;
    } catch (...) {
        return false;
    }
    return false;
}

/*
{
  "責務": {
    "has_staging_entry": "配置先の隣に取得の作業用の項目が残っているかを調べる"
  },
  "引数": {
    "destination": "確定配置先"
  },
  "戻り値": {
    "remaining": "名前が <配置先名>.download で始まる項目があればtrue"
  }
}
*/
bool has_staging_entry(const std::filesystem::path& destination) {
    const auto prefix = destination.filename().string() + ".download";
    if (!std::filesystem::exists(destination.parent_path()))
        return false;
    for (const auto& entry : std::filesystem::directory_iterator(destination.parent_path())) {
        if (entry.path().filename().string().starts_with(prefix))
            return true;
    }
    return false;
}

/* 空入力、短い入力、2ブロックにまたがる入力の既知のSHA-256 */
constexpr const char* kEmptyDigest = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
constexpr const char* kAbcDigest = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
constexpr const char* kTwoBlockText = "abcdbcdecdefdefgcdefghefghighijhijkijkljklmklmnlmnomnopnopq";
constexpr const char* kTwoBlockDigest = "a859cd9791823d080e224cf6a118162b578f0fb027f06b0905f266cf8273d42d";
/* 64KiBを超える断片読込みを確かめる、'a' を150000個並べた入力の既知のSHA-256 */
constexpr const char* kLongADigest = "1ef149b3d0000b5a74c1d390452b9b5e00bae34d4bef1b52f6b4f65997f0da62";

/*
{
  "責務": {
    "test_sha256_known_vectors": "既知の入力で SHA-256 を確かめる"
  },
  "処理": [
    "1: 空・短い・2ブロック・長い入力のファイルを作る",
    "2: sha256_file_hex の結果を既知値と比べる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_sha256_known_vectors(const std::filesystem::path& directory) {
    write_file(directory / "empty.bin", "");
    check(mr::sha256_file_hex(directory / "empty.bin") == kEmptyDigest, "empty input digest");
    write_file(directory / "abc.bin", "abc");
    check(mr::sha256_file_hex(directory / "abc.bin") == kAbcDigest, "abc digest");
    write_file(directory / "two_block.bin", kTwoBlockText);
    check(mr::sha256_file_hex(directory / "two_block.bin") == kTwoBlockDigest, "two-block digest");
    write_file(directory / "long_a.bin", std::string(150000, 'a'));
    check(mr::sha256_file_hex(directory / "long_a.bin") == kLongADigest, "streamed long digest");
    check(mr::sha256_file_hex(directory / "long_a.bin") != kEmptyDigest, "digest must depend on input");
}

/*
{
  "責務": {
    "test_hex_validation": "小文字16進64桁の判定を確かめる"
  },
  "処理": [
    "1: 正しい形式を受け入れる",
    "2: 大文字・長さ違い・16進以外を拒否する"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_hex_validation() {
    check(mr::is_sha256_hex_lower(kEmptyDigest), "lowercase 64-digit hex must be accepted");
    check(!mr::is_sha256_hex_lower(std::string(64, 'A')), "uppercase hex must be rejected");
    check(!mr::is_sha256_hex_lower(std::string(63, 'a')), "short hex must be rejected");
    check(!mr::is_sha256_hex_lower(std::string(64, 'g')), "non-hex character must be rejected");
}

/*
{
  "責務": {
    "make_request": "検証対象の取得要求を作る"
  },
  "処理": [
    "1: 出典・期待hash・配置先を設定する"
  ],
  "引数": {
    "destination": "配置先",
    "expected": "期待hash"
  },
  "戻り値": {
    "request": "取得要求"
  }
}
*/
mr::DownloadRequest make_request(const std::filesystem::path& destination, const std::string& expected) {
    mr::DownloadRequest request;
    request.source_reference = "https://example.invalid/model.bin";
    request.expected_sha256 = expected;
    request.destination = destination;
    return request;
}

/*
{
  "責務": {
    "run_download": "失敗を期待する取得を進捗なしで実行し、戻り値は捨てる"
  },
  "処理": [
    "1: 進捗通知を空にして取得を実行する",
    "2: 成功時の結果は参照しない"
  ],
  "引数": {
    "request": "取得要求",
    "fetcher": "通信処理",
    "policy": "再試行方針"
  },
  "戻り値": {}
}
*/
void run_download(const mr::DownloadRequest& request, const mr::ArtifactFetcher& fetcher,
                  const mr::RetryPolicy& policy) {
    static_cast<void>(mr::download_model_artifact(request, fetcher, policy, {}));
}

/*
{
  "責務": {
    "test_successful_chunked_download": "断片で届いた配布物を照合して配置する"
  },
  "処理": [
    "1: 断片ごとに送る取得処理を作る",
    "2: 進捗が増えることと内容を確かめる",
    "3: 一時ファイルが残らないことを確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_successful_chunked_download(const std::filesystem::path& directory) {
    const std::string payload(100000, 'z');
    const auto destination = directory / "ok" / "model.bin";
    std::vector<std::uint64_t> progress_values;
    const mr::ArtifactFetcher fetcher = [&](std::string_view, const mr::ByteSink& sink) {
        for (std::size_t offset = 0; offset < payload.size(); offset += 40000)
            sink(std::string_view(payload).substr(offset, 40000));
        return mr::FetchReport{mr::FetchOutcome::delivered, ""};
    };
    const mr::ProgressCallback progress = [&](const mr::DownloadProgress& value) {
        progress_values.push_back(value.downloaded_bytes);
        check(value.attempt == 1, "first success must report attempt 1");
    };
    const auto expected = [&] {
        write_file(directory / "payload-source.bin", payload);
        return mr::sha256_file_hex(directory / "payload-source.bin");
    }();

    const auto result = mr::download_model_artifact(make_request(destination, expected), fetcher,
                                                    mr::RetryPolicy{3, std::chrono::milliseconds(0)}, progress);
    check(result.installed_path == destination, "installed path must be the requested destination");
    check(result.sha256 == expected, "result digest must match the verified digest");
    check(result.bytes == payload.size(), "result bytes must equal the payload size");
    check(result.attempts == 1, "successful first attempt must use one attempt");
    check(result.history.size() == 1 && result.history[0].outcome == mr::AttemptRecord::Outcome::verified,
          "history must record a verified attempt");
    check(progress_values.size() == 3, "progress must be reported once per chunk");
    check(progress_values.back() == payload.size(), "last progress must equal the payload size");
    check(progress_values[0] < progress_values[1] && progress_values[1] < progress_values[2], "progress must increase");
    check(read_file(destination) == payload, "installed content must equal the payload");
    check(!has_staging_entry(destination), "temporary file must be gone");
}

/*
{
  "責務": {
    "test_retry_after_transient_failure": "途中失敗の後、新しい一時ファイルで再試行して成功する"
  },
  "処理": [
    "1: 1回目は半分だけ送って一時的失敗にする",
    "2: 2回目は全体を送る",
    "3: 結果に2回の試行が残ることを確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_retry_after_transient_failure(const std::filesystem::path& directory) {
    const std::string payload = "retry payload";
    write_file(directory / "retry-source.bin", payload);
    const auto expected = mr::sha256_file_hex(directory / "retry-source.bin");
    const auto destination = directory / "retry" / "model.bin";
    int calls = 0;
    const mr::ArtifactFetcher fetcher = [&](std::string_view, const mr::ByteSink& sink) {
        ++calls;
        if (calls == 1) {
            sink(payload.substr(0, 5));
            return mr::FetchReport{mr::FetchOutcome::retryable_failure, "connection reset"};
        }
        sink(payload);
        return mr::FetchReport{mr::FetchOutcome::delivered, ""};
    };
    const auto result = mr::download_model_artifact(make_request(destination, expected), fetcher,
                                                    mr::RetryPolicy{3, std::chrono::milliseconds(0)}, {});
    check(calls == 2, "transient failure must be retried once");
    check(result.attempts == 2, "result must report two attempts");
    check(result.history.size() == 2, "history must hold both attempts");
    check(result.history[0].outcome == mr::AttemptRecord::Outcome::retryable_failure,
          "first attempt must be recorded as retryable");
    check(result.history[0].downloaded_bytes == 5, "first attempt must record the partial bytes");
    check(result.bytes == payload.size(), "final bytes must come from the successful attempt only");
    check(read_file(destination) == payload, "partial bytes must not be mixed into the installed file");
}

/*
{
  "責務": {
    "test_hash_mismatch_is_retried": "内容hashが違う取得は破棄して再試行する"
  },
  "処理": [
    "1: 1回目に誤った内容を送る",
    "2: 2回目に正しい内容を送る",
    "3: hash不一致の記録を確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_hash_mismatch_is_retried(const std::filesystem::path& directory) {
    const std::string payload = "correct content";
    write_file(directory / "hash-source.bin", payload);
    const auto expected = mr::sha256_file_hex(directory / "hash-source.bin");
    const auto destination = directory / "hash" / "model.bin";
    int calls = 0;
    const mr::ArtifactFetcher fetcher = [&](std::string_view, const mr::ByteSink& sink) {
        ++calls;
        sink(calls == 1 ? std::string_view("corrupted content") : std::string_view(payload));
        return mr::FetchReport{mr::FetchOutcome::delivered, ""};
    };
    const auto result = mr::download_model_artifact(make_request(destination, expected), fetcher,
                                                    mr::RetryPolicy{2, std::chrono::milliseconds(0)}, {});
    check(calls == 2, "hash mismatch must trigger one retry");
    check(result.history[0].outcome == mr::AttemptRecord::Outcome::hash_mismatch,
          "first attempt must be recorded as hash_mismatch");
    check(read_file(destination) == payload, "installed file must be the verified content");
}

/*
{
  "責務": {
    "test_retries_exhausted": "最大試行回数を超えたら配置せず失敗する"
  },
  "処理": [
    "1: 常に一時的失敗を返す",
    "2: 試行回数と配置の無いことを確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_retries_exhausted(const std::filesystem::path& directory) {
    const auto destination = directory / "exhausted" / "model.bin";
    int calls = 0;
    const mr::ArtifactFetcher fetcher = [&](std::string_view, const mr::ByteSink& sink) {
        ++calls;
        sink(std::string_view("partial"));
        return mr::FetchReport{mr::FetchOutcome::retryable_failure, "timeout"};
    };
    check(expect_code(
              [&] {
                  run_download(make_request(destination, kEmptyDigest), fetcher,
                               mr::RetryPolicy{2, std::chrono::milliseconds(0)});
              },
              mr::DownloadError::Code::retries_exhausted),
          "exhausted retries must report retries_exhausted");
    check(calls == 2, "fetcher must be called once per attempt");
    check(!std::filesystem::exists(destination), "failed download must not install the destination");
    check(!has_staging_entry(destination), "temporary file must be removed");
}

/*
{
  "責務": {
    "test_permanent_failure_is_not_retried": "永続的な失敗は1回で止める"
  },
  "処理": [
    "1: permanent_failure を返す取得処理を使う",
    "2: 呼び出し回数が1回であることを確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_permanent_failure_is_not_retried(const std::filesystem::path& directory) {
    const auto destination = directory / "permanent" / "model.bin";
    int calls = 0;
    const mr::ArtifactFetcher fetcher = [&](std::string_view, const mr::ByteSink&) {
        ++calls;
        return mr::FetchReport{mr::FetchOutcome::permanent_failure, "404 not found"};
    };
    check(expect_code(
              [&] {
                  run_download(make_request(destination, kEmptyDigest), fetcher,
                               mr::RetryPolicy{3, std::chrono::milliseconds(0)});
              },
              mr::DownloadError::Code::permanent_failure),
          "permanent failure must be reported as permanent_failure");
    check(calls == 1, "permanent failure must not be retried");
    check(!has_staging_entry(destination), "temporary file must be removed");
}

/*
{
  "責務": {
    "test_existing_destination_is_kept": "既存の配置先を上書きせず、取得も始めない"
  },
  "処理": [
    "1: 配置先に既存ファイルを置く",
    "2: 取得処理が呼ばれないことを確かめる",
    "3: 既存内容が残ることを確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_existing_destination_is_kept(const std::filesystem::path& directory) {
    const auto destination = directory / "exists.bin";
    write_file(destination, "registered");
    int calls = 0;
    const mr::ArtifactFetcher fetcher = [&](std::string_view, const mr::ByteSink&) {
        ++calls;
        return mr::FetchReport{mr::FetchOutcome::delivered, ""};
    };
    check(expect_code([&] { run_download(make_request(destination, kEmptyDigest), fetcher, mr::RetryPolicy{}); },
                      mr::DownloadError::Code::destination_exists),
          "existing destination must be reported");
    check(calls == 0, "download must not start when the destination exists");
    check(read_file(destination) == "registered", "existing destination must keep its content");
}

/*
{
  "責務": {
    "test_destination_created_during_download_is_kept": "取得中に他者が配置先を作っても、その内容を上書きせず失敗する"
  },
  "処理": [
    "1: 取得処理の途中で配置先へ別の内容を書く（確認と配置の間の競合を再現する）",
    "2: 配布物の照合は通り、配置で destination_exists になることを確かめる",
    "3: 配置先の内容と一時ファイルの後始末を確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_destination_created_during_download_is_kept(const std::filesystem::path& directory) {
    const std::string payload = "model payload";
    const auto destination = directory / "race" / "model.bin";
    std::filesystem::create_directories(destination.parent_path());
    write_file(directory / "race-source.bin", payload);
    const auto expected = mr::sha256_file_hex(directory / "race-source.bin");
    const mr::ArtifactFetcher fetcher = [&](std::string_view, const mr::ByteSink& sink) {
        sink(payload);
        write_file(destination, "concurrent writer");
        return mr::FetchReport{mr::FetchOutcome::delivered, ""};
    };
    check(expect_code([&] { run_download(make_request(destination, expected), fetcher, mr::RetryPolicy{}); },
                      mr::DownloadError::Code::destination_exists),
          "destination created during the download must be reported");
    check(read_file(destination) == "concurrent writer", "concurrent destination content must not be overwritten");
    check(!has_staging_entry(destination), "temporary file must be gone");
}

/*
{
  "責務": {
    "test_invalid_requests_are_rejected": "不正な要求と方針を取得前に拒否する"
  },
  "処理": [
    "1: 大文字hash・試行回数0・上限超えを試す",
    "2: 出典が空の要求を試す",
    "3: 取得処理が呼ばれないことを確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_invalid_requests_are_rejected(const std::filesystem::path& directory) {
    int calls = 0;
    const mr::ArtifactFetcher fetcher = [&](std::string_view, const mr::ByteSink&) {
        ++calls;
        return mr::FetchReport{mr::FetchOutcome::delivered, ""};
    };
    const auto destination = directory / "invalid.bin";
    check(
        expect_code([&] { run_download(make_request(destination, std::string(64, 'A')), fetcher, mr::RetryPolicy{}); },
                    mr::DownloadError::Code::invalid_request),
        "uppercase expected hash must be rejected");
    check(expect_code(
              [&] {
                  run_download(make_request(destination, kEmptyDigest), fetcher,
                               mr::RetryPolicy{0, std::chrono::milliseconds(0)});
              },
              mr::DownloadError::Code::invalid_request),
          "zero attempts must be rejected");
    check(expect_code(
              [&] {
                  run_download(make_request(destination, kEmptyDigest), fetcher,
                               mr::RetryPolicy{11, std::chrono::milliseconds(0)});
              },
              mr::DownloadError::Code::invalid_request),
          "more than ten attempts must be rejected");
    auto no_source = make_request(destination, kEmptyDigest);
    no_source.source_reference.clear();
    check(expect_code([&] { run_download(no_source, fetcher, mr::RetryPolicy{}); },
                      mr::DownloadError::Code::invalid_request),
          "empty source reference must be rejected");
    check(calls == 0, "invalid requests must not start the fetcher");
}

/*
{
  "責務": {
    "test_fetcher_exception_cleans_up": "取得処理の例外を伝え、一時ファイルを残さない"
  },
  "処理": [
    "1: 断片を書いてから例外を投げる取得処理を使う",
    "2: 例外が伝わることを確かめる",
    "3: 一時ファイルと配置先が無いことを確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_fetcher_exception_cleans_up(const std::filesystem::path& directory) {
    const auto destination = directory / "throws" / "model.bin";
    const mr::ArtifactFetcher fetcher = [&](std::string_view, const mr::ByteSink& sink) -> mr::FetchReport {
        sink(std::string_view("half"));
        throw std::runtime_error("transport exploded");
    };
    bool propagated = false;
    try {
        run_download(make_request(destination, kEmptyDigest), fetcher, mr::RetryPolicy{});
    } catch (const std::runtime_error&) {
        propagated = true;
    }
    check(propagated, "fetcher exception must propagate to the caller");
    check(!has_staging_entry(destination), "temporary file must be removed");
    check(!std::filesystem::exists(destination), "destination must not be created");
}

/*
{
  "責務": {
    "test_concurrent_downloads_use_separate_temporaries": "同じ配置先への取得が重なっても、相手の一時ファイルを壊さないことを確かめる"
  },
  "処理": [
    "1: 外側の取得の途中で、同じ配置先へ失敗する取得を実行し、外側が成功することを確かめる",
    "2: 途中で内側が先に配置した場合は、外側が destination_exists になり内容が変わらないことを確かめる"
  ],
  "引数": {
    "directory": "作業ディレクトリ"
  },
  "戻り値": {}
}
*/
void test_concurrent_downloads_use_separate_temporaries(const std::filesystem::path& directory) {
    const std::string payload = "abc";
    for (const bool inner_succeeds : {false, true}) {
        const auto destination = directory / (inner_succeeds ? "overlap-win" : "overlap-fail") / "model.bin";
        const mr::ArtifactFetcher inner = [&](std::string_view, const mr::ByteSink& sink) {
            sink(inner_succeeds ? std::string_view(payload) : std::string_view("broken"));
            return mr::FetchReport{inner_succeeds ? mr::FetchOutcome::delivered : mr::FetchOutcome::permanent_failure,
                                   ""};
        };
        const mr::ArtifactFetcher outer = [&](std::string_view, const mr::ByteSink& sink) {
            sink(std::string_view(payload).substr(0, 1));
            const auto run_inner = [&] {
                run_download(make_request(destination, kAbcDigest), inner, mr::RetryPolicy{});
            };
            if (inner_succeeds)
                run_inner();
            else
                check(expect_code(run_inner, mr::DownloadError::Code::permanent_failure), "inner download must fail");
            sink(std::string_view(payload).substr(1));
            return mr::FetchReport{mr::FetchOutcome::delivered, ""};
        };
        const auto run_outer = [&] { run_download(make_request(destination, kAbcDigest), outer, mr::RetryPolicy{}); };
        if (inner_succeeds)
            check(expect_code(run_outer, mr::DownloadError::Code::destination_exists),
                  "outer download must not replace the inner result");
        else
            run_outer();
        check(read_file(destination) == payload, "installed content must be verified content");
        check(!has_staging_entry(destination), "staging entries must be removed");
    }
}

} /* namespace */

int main() {
    try {
        TestDirectory directory;
        test_sha256_known_vectors(directory.path);
        test_hex_validation();
        test_successful_chunked_download(directory.path);
        test_retry_after_transient_failure(directory.path);
        test_hash_mismatch_is_retried(directory.path);
        test_retries_exhausted(directory.path);
        test_permanent_failure_is_not_retried(directory.path);
        test_existing_destination_is_kept(directory.path);
        test_destination_created_during_download_is_kept(directory.path);
        test_invalid_requests_are_rejected(directory.path);
        test_fetcher_exception_cleans_up(directory.path);
        test_concurrent_downloads_use_separate_temporaries(directory.path);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
