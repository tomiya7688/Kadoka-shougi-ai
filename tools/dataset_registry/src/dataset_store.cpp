#include "kadoka/dataset/dataset_store.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace kadoka::dataset {
namespace {

constexpr std::string_view kLockName = ".lock";
constexpr std::string_view kRecordExtension = ".dataset";
constexpr std::string_view kManifestExtension = ".manifest";
constexpr std::string_view kTemporaryExtension = ".tmp";

#ifdef _WIN32

// {
//   責務: [FileHandle: Windows のハンドルを例外時も閉じる],
//   フィールド: [value: 所有するハンドル]
// }
struct FileHandle {
    HANDLE value = INVALID_HANDLE_VALUE;
    // {
    //   責務: [~FileHandle: 有効なハンドルを閉じる（ロックも解放される）],
    //   戻り値: []
    // }
    ~FileHandle() {
        if (value != INVALID_HANDLE_VALUE) {
            CloseHandle(value);
        }
    }
};

// {
//   責務: [StoreLock: 保存先の排他ロックを生存期間だけ保持する],
//   フィールド: [file_: ロックファイルのハンドル]
// }
class StoreLock {
  public:
    // {
    //   責務: [StoreLock: ロックファイルを開き、取れるまで待つ],
    //   引数: [directory: 保存先],
    //   戻り値: [lock: 取得済みのロック],
    //   エラー: [開けない、取れない場合は std::runtime_error]
    // }
    explicit StoreLock(const std::filesystem::path& directory) {
        file_.value =
            CreateFileW((directory / kLockName).c_str(), GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        OVERLAPPED overlapped{};
        if (file_.value == INVALID_HANDLE_VALUE ||
            !LockFileEx(file_.value, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &overlapped)) {
            throw std::runtime_error("dataset store をロックできません");
        }
    }

  private:
    FileHandle file_;
};

// {
//   責務: [write_durably: 新しいファイルへ書き、内容を永続化する],
//   引数: [path: 書き込み先] [text: 内容],
//   戻り値: [],
//   エラー: [失敗は std::runtime_error]
// }
void write_durably(const std::filesystem::path& path, std::string_view text) {
    FileHandle file;
    file.value = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file.value == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("一時ファイルを作れません");
    }
    while (!text.empty()) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(text.size(), 1U << 20));
        DWORD written = 0;
        if (!WriteFile(file.value, text.data(), chunk, &written, nullptr) || written == 0) {
            throw std::runtime_error("一時ファイルへ書けません");
        }
        text.remove_prefix(written);
    }
    if (!FlushFileBuffers(file.value)) {
        throw std::runtime_error("一時ファイルを永続化できません");
    }
}

// {
//   責務: [rename_no_replace: 上書きせずに名前を変え、変更を書き出してから戻る],
//   引数: [from: 変更元] [to: 変更先],
//   戻り値: [],
//   エラー: [変更先がある場合を含め、失敗は std::runtime_error]
// }
void rename_no_replace(const std::filesystem::path& from, const std::filesystem::path& to) {
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) {
        throw std::runtime_error("上書きせずに名前を変えられません");
    }
}

// {
//   責務: [sync_directory: Windows ではディレクトリを個別に永続化できないため何もしない（名前変更は write-through）],
//   引数: [directory: 対象],
//   戻り値: []
// }
void sync_directory(const std::filesystem::path& /*directory*/) {}

#else

// {
//   責務: [FileDescriptor: POSIX の descriptor を例外時も閉じる],
//   フィールド: [value: 所有する descriptor]
// }
struct FileDescriptor {
    int value = -1;
    // {
    //   責務: [~FileDescriptor: 有効な descriptor を閉じる（ロックも解放される）],
    //   戻り値: []
    // }
    ~FileDescriptor() {
        if (value >= 0) {
            ::close(value);
        }
    }
};

// {
//   責務: [StoreLock: 保存先の排他ロックを生存期間だけ保持する],
//   フィールド: [file_: ロックファイルの descriptor]
// }
class StoreLock {
  public:
    // {
    //   責務: [StoreLock: ロックファイルを開き、flock で取れるまで待つ],
    //   引数: [directory: 保存先],
    //   戻り値: [lock: 取得済みのロック],
    //   エラー: [開けない、取れない場合は std::runtime_error]
    // }
    explicit StoreLock(const std::filesystem::path& directory) {
        file_.value = ::open((directory / kLockName).c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
        int locked = -1;
        do {
            locked = file_.value < 0 ? -1 : ::flock(file_.value, LOCK_EX);
        } while (locked != 0 && file_.value >= 0 && errno == EINTR);
        if (locked != 0) {
            throw std::runtime_error("dataset store をロックできません");
        }
    }

  private:
    FileDescriptor file_;
};

// {
//   責務: [sync_descriptor: descriptor の内容を記憶装置まで書き出す],
//   引数: [descriptor: 対象],
//   戻り値: [ok: 成功なら true]
// }
bool sync_descriptor(int descriptor) noexcept {
#ifdef F_FULLFSYNC
    if (::fcntl(descriptor, F_FULLFSYNC) == 0) {
        return true;
    }
#endif
    return ::fsync(descriptor) == 0;
}

// {
//   責務: [write_durably: 新しいファイルへ書き、内容を永続化する],
//   引数: [path: 書き込み先] [text: 内容],
//   戻り値: [],
//   エラー: [失敗は std::runtime_error]
// }
void write_durably(const std::filesystem::path& path, std::string_view text) {
    FileDescriptor file;
    file.value = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (file.value < 0) {
        throw std::runtime_error("一時ファイルを作れません");
    }
    while (!text.empty()) {
        const auto written = ::write(file.value, text.data(), text.size());
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            throw std::runtime_error("一時ファイルへ書けません");
        }
        text.remove_prefix(static_cast<std::size_t>(written));
    }
    if (!sync_descriptor(file.value)) {
        throw std::runtime_error("一時ファイルを永続化できません");
    }
}

// {
//   責務: [rename_no_replace: 上書きせずに最終名を作り、一時名を除く],
//   処理: [1: link は変更先があれば失敗する] [2: 一時名を削除する（残っても復旧時に除く）],
//   引数: [from: 変更元] [to: 変更先],
//   戻り値: [],
//   エラー: [変更先がある場合を含め、失敗は std::runtime_error]
// }
void rename_no_replace(const std::filesystem::path& from, const std::filesystem::path& to) {
    if (::link(from.c_str(), to.c_str()) != 0) {
        throw std::runtime_error("上書きせずに名前を変えられません");
    }
    static_cast<void>(::unlink(from.c_str()));
}

// {
//   責務: [sync_directory: ディレクトリ内の名前の追加と削除を永続化する],
//   引数: [directory: 対象],
//   戻り値: [],
//   エラー: [失敗は std::runtime_error]
// }
void sync_directory(const std::filesystem::path& directory) {
    FileDescriptor file;
    file.value = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (file.value < 0 || !sync_descriptor(file.value)) {
        throw std::runtime_error("ディレクトリを永続化できません");
    }
}

#endif

// {
//   責務: [recover: 中断した公開の残りを除く。排他の中でだけ呼ぶ],
//   処理: [1: 一時ファイルを集める] [2: レコードのないマニフェスト（確定前の残り）を集める] [3: 削除する],
//   引数: [directory: 保存先],
//   戻り値: [],
//   副作用: [残りのファイルを削除する]
// }
void recover(const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> leftovers;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        const auto& path = entry.path();
        auto record = path;
        record.replace_extension(kRecordExtension);
        if (path.extension() == kTemporaryExtension ||
            (path.extension() == kManifestExtension &&
             !std::filesystem::exists(std::filesystem::symlink_status(record)))) {
            leftovers.push_back(path);
        }
    }
    for (const auto& path : leftovers) {
        std::filesystem::remove(path);
    }
}

// {
//   責務: [read_file: 通常ファイルの全内容を読む],
//   引数: [path: 対象],
//   戻り値: [contents: 内容],
//   エラー: [通常ファイルでない、読めない場合は std::runtime_error]
// }
std::string read_file(const std::filesystem::path& path) {
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path))) {
        throw std::runtime_error("dataset store のファイルがありません、または通常ファイルではありません");
    }
    std::ifstream input(path, std::ios::binary);
    std::string contents(std::istreambuf_iterator<char>{input}, {});
    if (!input.is_open() || input.bad()) {
        throw std::runtime_error("dataset store のファイルを読めません");
    }
    return contents;
}

// {
//   責務: [load: 全レコードを読み、ファイル名・内容マニフェストの hash と照合する],
//   処理: [1: レコードを解析する] [2: ID とファイル名を比べる] [3: マニフェストの SHA-256 と内容IDを比べる] [4: ID順に並べる],
//   引数: [directory: 保存先],
//   戻り値: [nodes: 公開済みの Dataset],
//   エラー: [破損は漏洩検査を不完全にするため、読み飛ばさず std::runtime_error]
// }
std::vector<LineageNode> load(const std::filesystem::path& directory) {
    std::vector<LineageNode> nodes;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().extension() != kRecordExtension) {
            continue;
        }
        auto node = parse_record(read_file(entry.path()));
        auto manifest = entry.path();
        manifest.replace_extension(kManifestExtension);
        if (!node || node->dataset_id != entry.path().stem().string() ||
            "sha256:" + sha256_hex(read_file(manifest)) != node->content_id) {
            throw std::runtime_error("dataset store のレコードが壊れています: " + entry.path().filename().string());
        }
        nodes.push_back(std::move(*node));
    }
    std::sort(nodes.begin(), nodes.end(),
              [](const LineageNode& left, const LineageNode& right) { return left.dataset_id < right.dataset_id; });
    return nodes;
}

// {
//   責務: [commit_file: 1ファイルを一時ファイル経由で永続化してから最終名にする],
//   処理: [1: 一時ファイルへ書いて fsync] [2: 上書きせず名前を変える] [3: ディレクトリを fsync],
//   引数: [directory: 保存先] [name: 最終名] [text: 内容],
//   戻り値: [],
//   エラー: [失敗は std::runtime_error。残りは次の recover が除く]
// }
void commit_file(const std::filesystem::path& directory, const std::string& name, std::string_view text) {
    const auto temporary = directory / (name + std::string(kTemporaryExtension));
    write_durably(temporary, text);
    rename_no_replace(temporary, directory / name);
    sync_directory(directory);
}

} // namespace

LineageNode node_from_v1(const DatasetMetadata& metadata, const ContentManifest& content) {
    validate_metadata(metadata);
    LineageNode node;
    node.dataset_id = metadata.dataset_id;
    if (!metadata.parent_dataset_id.empty()) {
        node.parent_ids.push_back(metadata.parent_dataset_id);
    }
    node.role = metadata.role;
    node.source_type = metadata.source_type;
    node.content_id = compute_content_id(content);
    for (const auto& shard : content.shards) {
        // 合計の桁あふれは decide_publish の照合が拒否する。
        node.record_count += shard.record_count;
    }
    const std::set<std::string> games(content.game_ids.begin(), content.game_ids.end());
    const std::set<std::string> series(content.series_ids.begin(), content.series_ids.end());
    node.game_ids.assign(games.begin(), games.end());
    node.series_ids.assign(series.begin(), series.end());
    return node;
}

DatasetStore::DatasetStore(std::filesystem::path directory, std::map<std::string, std::uint64_t> source_limits)
    : directory_(std::move(directory)), source_limits_(std::move(source_limits)) {
    if (directory_.empty()) {
        throw std::invalid_argument("dataset store の保存先が空です");
    }
    directory_ = std::filesystem::absolute(directory_).lexically_normal();
    if (!directory_.has_filename()) {
        directory_ = directory_.parent_path();
    }
    std::filesystem::create_directories(directory_);
    sync_directory(directory_.parent_path());
}

PublishResult DatasetStore::publish(const LineageNode& candidate, const ContentManifest& content) {
    const StoreLock lock(directory_);
    recover(directory_);
    const auto published = load(directory_);
    auto result = decide_publish(published, candidate, content, source_limits_);
    if (result.decision == PublishDecision::published) {
        commit_file(directory_, candidate.dataset_id + std::string(kManifestExtension),
                    canonical_content_text(content));
        // レコードの名前ができた時点が公開の確定点。
        commit_file(directory_, candidate.dataset_id + std::string(kRecordExtension), serialize_record(candidate));
    } else if (result.decision == PublishDecision::already_published) {
        // 前回が名前の永続化の前に失敗した場合に備え、成功を返す前にもう一度永続化する。
        sync_directory(directory_);
    }
    return result;
}

std::vector<LineageNode> DatasetStore::list() const {
    const StoreLock lock(directory_);
    recover(directory_);
    return load(directory_);
}

std::vector<ImportOutcome> DatasetStore::import_v1(const DatasetRegistry& source, const ManifestProvider& provider) {
    auto datasets = source.list();
    std::stable_sort(datasets.begin(), datasets.end(), [](const DatasetMetadata& left, const DatasetMetadata& right) {
        return left.generation < right.generation;
    });
    std::set<std::string> available;
    for (const auto& node : list()) {
        available.insert(node.dataset_id);
    }
    std::vector<ImportOutcome> outcomes;
    for (const auto& metadata : datasets) {
        ImportOutcome outcome{metadata.dataset_id, std::nullopt};
        if (metadata.parent_dataset_id.empty() || available.count(metadata.parent_dataset_id) != 0) {
            if (const auto content = provider(metadata)) {
                outcome.result = publish(node_from_v1(metadata, *content), *content);
                if (outcome.result->decision == PublishDecision::published) {
                    available.insert(metadata.dataset_id);
                }
            }
        }
        outcomes.push_back(std::move(outcome));
    }
    return outcomes;
}

} // namespace kadoka::dataset
