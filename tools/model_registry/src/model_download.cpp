#include "kadoka/model_registry/model_download.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <fstream>
#include <random>
#include <system_error>
#include <thread>
#include <utility>

namespace kadoka::model_registry {
namespace {

/* 作業ディレクトリ名は <配置先>.download.<乱数>.part。確定名と同じディレクトリに置き、hard link を同一ファイルシステム内の操作にする */
constexpr const char* kStagingInfix = ".download.";
constexpr const char* kStagingSuffix = ".part";
/* 作業ディレクトリ内の一時ファイル名 */
constexpr const char* kStagingFileName = "artifact";
/* 作業ディレクトリ名が衝突した時に名前を引き直す回数の上限 */
constexpr int kStagingNameAttempts = 16;
/* 断片読込みの単位。大きな配布物をメモリへ全部載せないための上限 */
constexpr std::size_t kReadChunkBytes = std::size_t{64} * 1024;
/* 再試行回数の上限。無限の再試行を防ぐ */
constexpr std::uint32_t kMaxAttemptsLimit = 10;
/* 出典識別子の上限。model_registry の manifest と同じ 4096 byte */
constexpr std::size_t kSourceReferenceLimit = 4096;
/* SHA-256 のブロック長と、長さ欄を置く位置 */
constexpr std::size_t kHashBlockBytes = 64;
constexpr std::size_t kHashLengthOffset = 56;

/* SHA-256 の丸定数（FIPS 180-4） */
constexpr std::array<std::uint32_t, 64> kRoundConstants = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

/*
{
  "責務": {
    "rotate_right": "32bit値を右へ循環シフトする"
  },
  "引数": {
    "value": "回転する値",
    "count": "回転する bit 数（1以上31以下）"
  },
  "戻り値": {
    "rotated": "循環シフト後の値"
  }
}
*/
std::uint32_t rotate_right(const std::uint32_t value, const unsigned count) noexcept {
    return (value >> count) | (value << (32U - count));
}

/*
{
  "責務": {
    "Sha256": "断片ごとに入力を受け取り、SHA-256 の digest を計算する"
  },
  "フィールド": {
    "state_": "8語の内部状態",
    "buffer_": "未処理の1ブロック分の入力",
    "buffered_": "buffer_ に溜まったバイト数",
    "total_bytes_": "これまでに受け取ったバイト数"
  },
  "処理": [
    "update で入力を64byteずつ圧縮する",
    "finish で padding と長さ欄を付けて最後のブロックを圧縮し、16進文字列を返す"
  ]
}
*/
class Sha256 {
  public:
    /*
    {
      "責務": {
        "update": "入力の断片を内部状態へ取り込む"
      },
      "処理": [
        "1: buffer_ へ断片を移す",
        "2: 64byte溜まったら圧縮する"
      ],
      "引数": {
        "data": "入力の先頭",
        "size": "入力のbyte数"
      },
      "戻り値": {}
    }
    */
    void update(const unsigned char* data, std::size_t size) {
        total_bytes_ += size;
        while (size > 0) {
            /* 同じブロックに入る分だけ移す */
            const std::size_t take = std::min(size, kHashBlockBytes - buffered_);
            std::copy_n(data, take, buffer_.begin() + static_cast<std::ptrdiff_t>(buffered_));
            buffered_ += take;
            data += take;
            size -= take;
            if (buffered_ == kHashBlockBytes) {
                process_block(buffer_.data());
                buffered_ = 0;
            }
        }
    }

    /*
    {
      "責務": {
        "finish_hex": "padding を付けて digest を小文字16進64桁で返す"
      },
      "処理": [
        "1: 0x80 と0埋めを付ける",
        "2: 総bit数を末尾8byteへ入れて圧縮する",
        "3: 状態を16進へ変換する"
      ],
      "引数": {},
      "戻り値": {
        "digest": "小文字16進64桁"
      }
    }
    */
    [[nodiscard]] std::string finish_hex() {
        const std::uint64_t bit_length = total_bytes_ * 8;
        buffer_[buffered_++] = static_cast<unsigned char>(0x80);
        if (buffered_ > kHashLengthOffset) {
            /* 長さ欄が入らないので、このブロックを埋めて圧縮し、次のブロックを使う */
            std::fill(buffer_.begin() + static_cast<std::ptrdiff_t>(buffered_), buffer_.end(), 0);
            process_block(buffer_.data());
            buffered_ = 0;
        }
        std::fill(buffer_.begin() + static_cast<std::ptrdiff_t>(buffered_),
                  buffer_.begin() + static_cast<std::ptrdiff_t>(kHashLengthOffset), 0);
        for (std::size_t i = 0; i < 8; ++i) {
            buffer_[kHashLengthOffset + i] = static_cast<unsigned char>(bit_length >> (56 - 8 * i));
        }
        process_block(buffer_.data());

        static constexpr std::array<char, 16> kDigits = {'0', '1', '2', '3', '4', '5', '6', '7',
                                                         '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
        std::string hex;
        hex.reserve(64);
        for (const std::uint32_t word : state_) {
            for (int shift = 28; shift >= 0; shift -= 4) {
                hex.push_back(kDigits[(word >> shift) & 0xFU]);
            }
        }
        return hex;
    }

  private:
    /*
    {
      "責務": {
        "process_block": "64byteのブロックを内部状態へ圧縮する"
      },
      "処理": [
        "1: message schedule を作る",
        "2: 64回の攪拌を行う",
        "3: 状態へ加算する"
      ],
      "引数": {
        "block": "64byteのブロック"
      },
      "戻り値": {}
    }
    */
    void process_block(const unsigned char* block) {
        std::array<std::uint32_t, 64> schedule{};
        for (std::size_t i = 0; i < 16; ++i) {
            schedule[i] = (static_cast<std::uint32_t>(block[4 * i]) << 24) |
                          (static_cast<std::uint32_t>(block[4 * i + 1]) << 16) |
                          (static_cast<std::uint32_t>(block[4 * i + 2]) << 8) |
                          static_cast<std::uint32_t>(block[4 * i + 3]);
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 =
                rotate_right(schedule[i - 15], 7) ^ rotate_right(schedule[i - 15], 18) ^ (schedule[i - 15] >> 3);
            const std::uint32_t s1 =
                rotate_right(schedule[i - 2], 17) ^ rotate_right(schedule[i - 2], 19) ^ (schedule[i - 2] >> 10);
            schedule[i] = schedule[i - 16] + s0 + schedule[i - 7] + s1;
        }

        std::uint32_t a = state_[0];
        std::uint32_t b = state_[1];
        std::uint32_t c = state_[2];
        std::uint32_t d = state_[3];
        std::uint32_t e = state_[4];
        std::uint32_t f = state_[5];
        std::uint32_t g = state_[6];
        std::uint32_t h = state_[7];
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t big_s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
            const std::uint32_t choose = (e & f) ^ (~e & g);
            const std::uint32_t temp1 = h + big_s1 + choose + kRoundConstants[i] + schedule[i];
            const std::uint32_t big_s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
            const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = big_s0 + majority;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<std::uint32_t, 8> state_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::array<unsigned char, kHashBlockBytes> buffer_{};
    std::size_t buffered_ = 0;
    std::uint64_t total_bytes_ = 0;
};

/*
{
  "責務": {
    "remove_quietly": "一時ファイルを削除する。失敗しても元の例外を優先するため無視する"
  },
  "処理": [
    "存在しない場合も含め、エラーを返さずに削除を試みる"
  ],
  "引数": {
    "path": "削除するファイル"
  },
  "戻り値": {},
  "副作用": {
    "ファイル": "path が存在すれば削除する"
  }
}
*/
void remove_quietly(const std::filesystem::path& path) noexcept {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

/*
{
  "責務": {
    "StagingDirectory": "取得1件専用の作業ディレクトリを作り、破棄時に一時ファイルごと取り除く"
  },
  "処理": [
    "1: 乱数を含む名前で create_directory を試す。新しく作れた時だけ自分のものにする",
    "2: 作れなければ名前を引き直し、上限で io_failure にする",
    "3: 破棄時に一時ファイル、作業ディレクトリの順で削除する"
  ],
  "フィールド": {
    "directory_": "作業ディレクトリ",
    "file_": "作業ディレクトリ内の一時ファイル"
  },
  "補足": [
    "同じ配置先への取得が並行しても、相手の一時ファイルを削除・差し替えしない"
  ]
}
*/
class StagingDirectory {
  public:
    /*
    {
      "責務": {
        "StagingDirectory": "配置先の隣に専用の作業ディレクトリを作る"
      },
      "引数": {
        "destination": "確定配置先"
      },
      "戻り値": {},
      "エラー": {
        "io_failure": "作業ディレクトリを作れなかった"
      }
    }
    */
    explicit StagingDirectory(const std::filesystem::path& destination) {
        std::random_device random;
        for (int i = 0; i < kStagingNameAttempts; ++i) {
            std::filesystem::path candidate(destination);
            candidate += kStagingInfix + std::to_string(random()) + kStagingSuffix;
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                directory_ = std::move(candidate);
                file_ = directory_ / kStagingFileName;
                return;
            }
        }
        throw DownloadError(DownloadError::Code::io_failure, "cannot create download staging directory", {});
    }

    StagingDirectory(const StagingDirectory&) = delete;
    StagingDirectory& operator=(const StagingDirectory&) = delete;

    /*
    {
      "責務": {
        "~StagingDirectory": "一時ファイルと作業ディレクトリを削除する"
      },
      "引数": {},
      "戻り値": {}
    }
    */
    ~StagingDirectory() {
        remove_quietly(file_);
        remove_quietly(directory_);
    }

    /*
    {
      "責務": {
        "file": "一時ファイルのパスを返す"
      },
      "引数": {},
      "戻り値": {
        "path": "作業ディレクトリ内の一時ファイル"
      }
    }
    */
    [[nodiscard]] const std::filesystem::path& file() const noexcept {
        return file_;
    }

  private:
    std::filesystem::path directory_;
    std::filesystem::path file_;
};

/*
{
  "責務": {
    "path_entry_exists": "パスに何らかの項目（リンク含む）があるかを確かめる"
  },
  "処理": [
    "symlink_status で項目の種類を取得する",
    "not_found 以外の失敗は io_failure として扱う"
  ],
  "引数": {
    "path": "確かめるパス",
    "history": "失敗時に付ける試行記録"
  },
  "戻り値": {
    "exists": "項目があればtrue"
  },
  "エラー": {
    "io_failure": "項目の種類を確かめられなかった"
  }
}
*/
bool path_entry_exists(const std::filesystem::path& path, const std::vector<AttemptRecord>& history) {
    std::error_code error;
    const auto status = std::filesystem::symlink_status(path, error);
    if (error && status.type() != std::filesystem::file_type::not_found)
        throw DownloadError(DownloadError::Code::io_failure, "cannot inspect destination path", history);
    return status.type() != std::filesystem::file_type::not_found;
}

/*
{
  "責務": {
    "validate_request": "取得要求と再試行方針が仕様の範囲にあるかを確かめる"
  },
  "処理": [
    "出典識別子、期待hash、配置先ファイル名、試行回数、待ち時間の順に確かめる"
  ],
  "引数": {
    "request": "取得要求",
    "policy": "再試行方針"
  },
  "戻り値": {},
  "エラー": {
    "invalid_request": "いずれかの値が範囲外、または形式が不正"
  }
}
*/
void validate_request(const DownloadRequest& request, const RetryPolicy& policy) {
    if (request.source_reference.empty() || request.source_reference.size() > kSourceReferenceLimit)
        throw DownloadError(DownloadError::Code::invalid_request, "source reference must be 1 to 4096 bytes", {});
    if (!is_sha256_hex_lower(request.expected_sha256))
        throw DownloadError(DownloadError::Code::invalid_request, "expected sha256 must be 64 lowercase hex digits",
                            {});
    if (!request.destination.has_filename())
        throw DownloadError(DownloadError::Code::invalid_request, "destination must name a file", {});
    if (policy.max_attempts == 0 || policy.max_attempts > kMaxAttemptsLimit)
        throw DownloadError(DownloadError::Code::invalid_request, "max attempts must be 1 to 10", {});
    if (policy.backoff.count() < 0)
        throw DownloadError(DownloadError::Code::invalid_request, "backoff must not be negative", {});
}

/*
{
  "責務": {
    "run_attempt": "1回分の取得を一時ファイルへ行い、取得結果と照合結果を記録する"
  },
  "処理": [
    "前回の一時ファイルを削除し、新しく作り直す",
    "fetcher へ断片の書込み関数を渡し、書いた量を進捗として通知する",
    "取得結果が permanent_failure または retryable_failure なら、その種類を記録して返す",
    "delivered なら一時ファイルの SHA-256 を計算し、期待値と一致すれば verified、違えば hash_mismatch を記録する"
  ],
  "引数": {
    "request": "取得要求",
    "fetcher": "通信処理",
    "progress": "進捗通知。空なら通知しない",
    "temporary": "一時ファイルのパス",
    "attempt": "試行番号（1始まり）",
    "history": "これまでの試行記録（例外へ渡す用）",
    "digest": "delivered だった場合に計算した SHA-256 を受け取る"
  },
  "戻り値": {
    "record": "この試行の記録"
  },
  "副作用": {
    "一時ファイル": "作成して断片を書く。削除は呼び出し側が行う"
  },
  "エラー": {
    "io_failure": "一時ファイルの作成・書込み・読込みに失敗した",
    "例外": "fetcher の例外はそのまま伝播する"
  }
}
*/
AttemptRecord run_attempt(const DownloadRequest& request, const ArtifactFetcher& fetcher,
                          const ProgressCallback& progress, const std::filesystem::path& temporary,
                          const std::uint32_t attempt, const std::vector<AttemptRecord>& history, std::string& digest) {
    AttemptRecord record;
    record.attempt = attempt;
    /* 前回の試行の断片を混ぜないよう、毎回空の一時ファイルから始める */
    remove_quietly(temporary);
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output)
            throw DownloadError(DownloadError::Code::io_failure, "cannot create download temporary file", history);
        std::uint64_t written = 0;
        const ByteSink sink = [&](const std::string_view chunk) {
            if (chunk.empty())
                return;
            output.write(chunk.data(), static_cast<std::streamsize>(chunk.size()));
            if (!output)
                throw DownloadError(DownloadError::Code::io_failure, "cannot write download temporary file", history);
            written += chunk.size();
            record.downloaded_bytes = written;
            if (progress)
                progress(DownloadProgress{attempt, written});
        };
        const FetchReport report = fetcher(request.source_reference, sink);
        output.close();
        if (!output)
            throw DownloadError(DownloadError::Code::io_failure, "cannot flush download temporary file", history);

        if (report.outcome == FetchOutcome::permanent_failure) {
            record.outcome = AttemptRecord::Outcome::permanent_failure;
            record.message = report.message;
            return record;
        }
        if (report.outcome == FetchOutcome::retryable_failure) {
            record.outcome = AttemptRecord::Outcome::retryable_failure;
            record.message = report.message;
            return record;
        }
    }

    /* 配布物の全体を受け取ったので、内容のhashを実測して期待値と比べる */
    try {
        digest = sha256_file_hex(temporary);
    } catch (const DownloadError&) {
        throw DownloadError(DownloadError::Code::io_failure, "cannot read download temporary file for hashing",
                            history);
    }
    if (digest == request.expected_sha256) {
        record.outcome = AttemptRecord::Outcome::verified;
    } else {
        record.outcome = AttemptRecord::Outcome::hash_mismatch;
        record.message = "sha256 mismatch";
    }
    return record;
}

/*
{
  "責務": {
    "install_verified": "照合済みの一時ファイルを、既存の配置先を上書きせずに確定名へ配置する"
  },
  "処理": [
    "同じディレクトリ内で hard link を作る。既存の配置先があれば失敗するため、確認と配置の間の競合でも上書きしない",
    "hard link の作成に失敗した場合は、配置先の既存の有無で destination_exists か io_failure を決める",
    "一時ファイルを削除する。削除に失敗した場合は作った確定名を消して io_failure にする"
  ],
  "引数": {
    "temporary": "照合済みの一時ファイル",
    "destination": "確定配置先",
    "history": "失敗時に付ける試行記録"
  },
  "戻り値": {},
  "副作用": {
    "ファイル": "destination を temporary と同じ実体へ結びつけ、temporary を削除する"
  },
  "エラー": {
    "destination_exists": "配置先に既に項目がある（上書きしない）",
    "io_failure": "hard link の作成、または一時ファイルの削除に失敗した"
  }
}
*/
void install_verified(const std::filesystem::path& temporary, const std::filesystem::path& destination,
                      const std::vector<AttemptRecord>& history) {
    std::error_code error;
    std::filesystem::create_hard_link(temporary, destination, error);
    if (error) {
        if (path_entry_exists(destination, history))
            throw DownloadError(DownloadError::Code::destination_exists, "destination already exists", history);
        throw DownloadError(DownloadError::Code::io_failure, "cannot install downloaded artifact", history);
    }
    std::error_code remove_error;
    std::filesystem::remove(temporary, remove_error);
    if (remove_error) {
        /* 一時ファイルを残すと配置が不完全になるため、作った確定名を戻してから失敗にする */
        remove_quietly(destination);
        throw DownloadError(DownloadError::Code::io_failure, "cannot remove download temporary file", history);
    }
}

} /* namespace */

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
DownloadError::DownloadError(const Code code, const std::string& message, std::vector<AttemptRecord> history)
    : std::runtime_error(message), code_(code), history_(std::move(history)) {}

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
DownloadError::Code DownloadError::code() const noexcept {
    return code_;
}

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
const std::vector<AttemptRecord>& DownloadError::history() const noexcept {
    return history_;
}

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
std::string sha256_file_hex(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw DownloadError(DownloadError::Code::io_failure, "cannot open file for hashing", {});
    Sha256 hasher;
    std::array<char, kReadChunkBytes> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0)
            hasher.update(reinterpret_cast<const unsigned char*>(buffer.data()), static_cast<std::size_t>(count));
    }
    if (input.bad())
        throw DownloadError(DownloadError::Code::io_failure, "cannot read file for hashing", {});
    return hasher.finish_hex();
}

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
bool is_sha256_hex_lower(const std::string_view value) noexcept {
    if (value.size() != 64)
        return false;
    return std::all_of(value.begin(), value.end(),
                       [](const char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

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
    "5: 一致したら専用の作業ディレクトリの一時ファイルを確定名へ hard link で結びつけ、一時ファイルを削除する"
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
    "呼び出しごとの作業ディレクトリ <destination>.download.<乱数>.part に一時ファイルを作り、成功時は hard link で確定名を作る。終了時は作業ディレクトリごと削除する"
  ],
  "エラー": {
    "DownloadError": "種類は DownloadError::Code を参照"
  }
}
*/
DownloadResult download_model_artifact(const DownloadRequest& request, const ArtifactFetcher& fetcher,
                                       const RetryPolicy& policy, const ProgressCallback& progress) {
    validate_request(request, policy);
    if (!fetcher)
        throw DownloadError(DownloadError::Code::invalid_request, "artifact fetcher is empty", {});
    if (path_entry_exists(request.destination, {}))
        throw DownloadError(DownloadError::Code::destination_exists, "destination already exists", {});

    std::vector<AttemptRecord> history;
    const auto directory = request.destination.parent_path();
    if (!directory.empty()) {
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error)
            throw DownloadError(DownloadError::Code::io_failure, "cannot create destination directory", {});
    }
    /* 成功・失敗・例外のどの経路でも、破棄時に一時ファイルを残さない */
    const StagingDirectory staging(request.destination);
    const std::filesystem::path& temporary = staging.file();

    for (std::uint32_t attempt = 1; attempt <= policy.max_attempts; ++attempt) {
        std::string digest;
        const AttemptRecord record = run_attempt(request, fetcher, progress, temporary, attempt, history, digest);
        history.push_back(record);

        if (record.outcome == AttemptRecord::Outcome::permanent_failure)
            throw DownloadError(DownloadError::Code::permanent_failure, record.message, history);
        if (record.outcome == AttemptRecord::Outcome::verified) {
            install_verified(temporary, request.destination, history);
            DownloadResult result;
            result.installed_path = request.destination;
            result.sha256 = digest;
            result.bytes = record.downloaded_bytes;
            result.attempts = attempt;
            result.history = history;
            return result;
        }

        /* 一時的失敗かhash不一致。途中の断片は残さず、次の試行まで待つ */
        remove_quietly(temporary);
        if (attempt < policy.max_attempts && policy.backoff.count() > 0)
            std::this_thread::sleep_for(policy.backoff);
    }
    throw DownloadError(DownloadError::Code::retries_exhausted,
                        "all download attempts failed: " + history.back().message, history);
}

} /* namespace kadoka::model_registry */
