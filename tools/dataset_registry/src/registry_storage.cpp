#include "registry_storage.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace kadoka::dataset::detail {

// {
//   責務: [valid_id: 大小文字の衝突とWindows予約名を避けてファイル名を限定する],
//   引数: [value: 候補],
//   戻り値: [valid: 使用できる場合true]
// }
bool valid_id(std::string_view value) {
    if (value.empty() || value.size() > 128 || value == "." || value == "..") {
        return false;
    }
    if (value == "con" || value == "prn" || value == "aux" || value == "nul" ||
        (value.size() == 4 && (value.substr(0, 3) == "com" || value.substr(0, 3) == "lpt") && value[3] >= '1' &&
         value[3] <= '9')) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](unsigned char character) {
        return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '_' ||
               character == '-';
    });
}

namespace {

// {
//   責務: [valid_utf8_text: 不正なUTF-8符号化と制御文字を拒否する],
//   引数: [value: 検証するbyte列],
//   戻り値: [valid: 正しいUTF-8の表示用文字列ならtrue]
// }
bool valid_utf8_text(std::string_view value) {
    for (std::size_t offset = 0; offset < value.size();) {
        const auto lead = static_cast<unsigned char>(value[offset]);
        if (lead < 0x80) {
            if (lead < 0x20 || lead == 0x7f) {
                return false;
            }
            ++offset;
            continue;
        }
        const std::size_t followers = lead >= 0xc2 && lead <= 0xdf   ? 1
                                      : lead >= 0xe0 && lead <= 0xef ? 2
                                      : lead >= 0xf0 && lead <= 0xf4 ? 3
                                                                     : 0;
        if (followers == 0 || followers >= value.size() - offset) {
            return false;
        }
        const auto second = static_cast<unsigned char>(value[offset + 1]);
        if ((lead == 0xc2 && second < 0xa0) || (lead == 0xe0 && second < 0xa0) || (lead == 0xed && second > 0x9f) ||
            (lead == 0xf0 && second < 0x90) || (lead == 0xf4 && second > 0x8f)) {
            return false;
        }
        for (std::size_t index = 1; index <= followers; ++index) {
            const auto continuation = static_cast<unsigned char>(value[offset + index]);
            if (continuation < 0x80 || continuation > 0xbf) {
                return false;
            }
        }
        offset += followers + 1;
    }
    return true;
}

} // namespace

// {
//   責務: [valid_text: 自由記述欄の空値・UTF-8・過大入力を検証する],
//   引数: [value: 候補] [required: 空欄を許すか],
//   戻り値: [valid: 使用できる場合true]
// }
bool valid_text(std::string_view value, bool required) {
    return (!required || !value.empty()) && value.size() <= 4096 && valid_utf8_text(value);
}

// {
//   責務: [append_field: 長さ付きfieldを曖昧さなく保存する],
//   引数: [record: 書き込み先] [value: 保存値],
//   戻り値: []
// }
void append_field(std::string& record, std::string_view value) {
    record += std::to_string(value.size());
    record += ':';
    record.append(value);
}

// {
//   責務: [read_field: 長さ付きfieldを境界検査して読み取る],
//   引数: [record: 保存内容] [offset: 次の読み取り位置],
//   戻り値: [field: 読み取った値]
// }
std::string read_field(std::string_view record, std::size_t& offset) {
    const auto colon = record.find(':', offset);
    if (colon == std::string_view::npos || colon == offset || colon - offset > 6) {
        throw std::invalid_argument("invalid dataset field length");
    }
    std::size_t length = 0;
    const auto* start = record.data() + offset;
    const auto [end, error] = std::from_chars(start, record.data() + colon, length);
    if (error != std::errc{} || end != record.data() + colon || length > 4096 || length > record.size() - colon - 1) {
        throw std::invalid_argument("invalid dataset field length");
    }
    offset = colon + 1 + length;
    return std::string(record.substr(colon + 1, length));
}

// {
//   責務: [read_file: 通常ファイルであることと上限を確認して全内容を読む],
//   引数: [path: 読み取り対象] [max_bytes: 許容する最大byte数],
//   戻り値: [contents: 内容]
// }
std::string read_file(const std::filesystem::path& path, std::uintmax_t max_bytes) {
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path)) ||
        std::filesystem::file_size(path) > max_bytes) {
        throw std::invalid_argument("invalid dataset record file");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open dataset record");
    }
    std::string contents(std::istreambuf_iterator<char>{input}, {});
    if (!input.eof() && input.fail()) {
        throw std::runtime_error("cannot read dataset record");
    }
    return contents;
}

#ifdef _WIN32

// {
//   責務: [RegistryLock: LockFileExで排他lockを取得できるまで待つ],
//   引数: [directory: registry directory],
//   戻り値: [lock: 保持中のlock]
// }
RegistryLock::RegistryLock(const std::filesystem::path& directory) {
    const HANDLE file =
        CreateFileW((directory / ".registry.lock").c_str(), GENERIC_READ | GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("cannot open dataset registry lock");
    }
    OVERLAPPED overlapped{};
    if (!LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &overlapped)) {
        CloseHandle(file);
        throw std::runtime_error("cannot lock dataset registry");
    }
    handle_ = reinterpret_cast<std::intptr_t>(file);
}

// {
//   責務: [~RegistryLock: handleを閉じてlockを解放する],
//   戻り値: []
// }
RegistryLock::~RegistryLock() {
    const auto file = reinterpret_cast<HANDLE>(handle_);
    OVERLAPPED overlapped{};
    UnlockFileEx(file, 0, 1, 0, &overlapped);
    CloseHandle(file);
}

// {
//   責務: [sync_directory: Windowsではrename側のwrite-throughで代替するため何もしない],
//   引数: [directory: 対象],
//   戻り値: []
// }
void sync_directory(const std::filesystem::path&) {}

namespace {

// {
//   責務: [sync_file: 書き込み済みファイルをdiskへ同期する],
//   引数: [path: 対象],
//   戻り値: []
// }
void sync_file(const std::filesystem::path& path) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    const bool synced = file != INVALID_HANDLE_VALUE && FlushFileBuffers(file);
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
    }
    if (!synced) {
        throw std::runtime_error("cannot sync dataset record");
    }
}

// {
//   責務: [rename_durably: write-through指定でrenameする],
//   引数: [from: 一時ファイル] [to: 公開先],
//   戻り値: []
// }
void rename_durably(const std::filesystem::path& from, const std::filesystem::path& to) {
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw std::runtime_error("cannot publish dataset record");
    }
}

} // namespace

#else

namespace {

// {
//   責務: [sync_path: ファイルまたはdirectoryをfsyncする],
//   引数: [path: 対象] [flags: openの追加flag],
//   戻り値: []
// }
void sync_path(const std::filesystem::path& path, int flags) {
    const int descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | flags);
    if (descriptor < 0) {
        throw std::runtime_error("cannot open for sync");
    }
    const int result = ::fsync(descriptor);
    ::close(descriptor);
    if (result != 0) {
        throw std::runtime_error("cannot sync dataset record");
    }
}

// {
//   責務: [sync_file: 書き込み済みファイルをdiskへ同期する],
//   引数: [path: 対象],
//   戻り値: []
// }
void sync_file(const std::filesystem::path& path) {
    sync_path(path, 0);
}

// {
//   責務: [rename_durably: POSIXのatomicなrenameで公開する],
//   引数: [from: 一時ファイル] [to: 公開先],
//   戻り値: []
// }
void rename_durably(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::filesystem::rename(from, to);
}

} // namespace

// {
//   責務: [RegistryLock: flockで排他lockを取得できるまで待つ],
//   引数: [directory: registry directory],
//   戻り値: [lock: 保持中のlock]
// }
RegistryLock::RegistryLock(const std::filesystem::path& directory) {
    const int descriptor =
        ::open((directory / ".registry.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (descriptor < 0) {
        throw std::runtime_error("cannot open dataset registry lock");
    }
    int result = 0;
    do {
        result = ::flock(descriptor, LOCK_EX);
    } while (result != 0 && errno == EINTR);
    if (result != 0) {
        ::close(descriptor);
        throw std::runtime_error("cannot lock dataset registry");
    }
    handle_ = descriptor;
}

// {
//   責務: [~RegistryLock: descriptorを閉じてlockを解放する],
//   戻り値: []
// }
RegistryLock::~RegistryLock() {
    ::close(static_cast<int>(handle_));
}

// {
//   責務: [sync_directory: directory entryを永続化する],
//   引数: [directory: 対象],
//   戻り値: []
// }
void sync_directory(const std::filesystem::path& directory) {
    sync_path(directory, O_DIRECTORY);
}

#endif

// {
//   責務: [recover_temporaries: lock保持中に残っている一時ファイルを中断の残骸として削除する],
//   引数: [directory: registry directory],
//   戻り値: []
// }
void recover_temporaries(const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> stale;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().extension() == ".tmp") {
            stale.push_back(entry.path());
        }
    }
    // symbolic linkは参照先ではなくlink自体を削除する
    for (const auto& path : stale) {
        std::filesystem::remove(path);
    }
}

// {
//   責務: [publish_file: 同期した一時ファイルをrenameし、directoryを同期して公開する],
//   引数: [destination: 公開先] [contents: 内容] [hook: 段階ごとの通知],
//   戻り値: []
// }
void publish_file(const std::filesystem::path& destination, std::string_view contents,
                  const std::function<void(WriteStage)>& hook) {
    auto temporary = destination;
    temporary += ".tmp";
    try {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw std::runtime_error("cannot create dataset record");
        }
        output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        output.close();
        if (!output) {
            throw std::runtime_error("cannot write dataset record");
        }
        if (hook) {
            hook(WriteStage::temp_written);
        }
        sync_file(temporary);
        if (hook) {
            hook(WriteStage::temp_synced);
        }
        rename_durably(temporary, destination);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
    if (hook) {
        hook(WriteStage::renamed);
    }
    sync_directory(destination.parent_path());
}

} // namespace kadoka::dataset::detail
