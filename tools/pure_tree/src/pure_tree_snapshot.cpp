#include "kadoka/tree/pure_tree_snapshot.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace kadoka::shogi::tree {
namespace {

constexpr std::string_view kSnapshotMagic = "KADOKA_PURE_TREE_SNAPSHOT\t";
constexpr std::string_view kPlainMagic = "KADOKA_PURE_TREE\t";

/*
{
  責務: [
    UnsupportedSnapshot: 読めない新しい版を、破損と区別して通知する
  ]
  処理: [
    1: 控えへの切り替えと上書きを止めるための例外型を定める
  ]
}
*/
class UnsupportedSnapshot final : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/*
{
  責務: [
    checksum_text: checksum を16桁の16進数にする
  ]
  処理: [
    1: 上位の桁から順に文字へ変換する
  ]
  引数: [
    value: checksum
  ]
  戻り値: [
    1: 16文字の文字列
  ]
}
*/
std::string checksum_text(std::uint64_t value) {
    std::string text(16, '0');
    for (auto it = text.rbegin(); it != text.rend(); ++it) {
        *it = "0123456789abcdef"[value & 0xFU];
        value >>= 4U;
    }
    return text;
}

/*
{
  責務: [
    read_bytes: ファイル全体を読む
  ]
  処理: [
    1: バイナリで開き、末尾まで読む
  ]
  引数: [
    path: 読み込み元
  ]
  戻り値: [
    1: 内容
  ]
  エラー: [
    1: 開けないか読めない場合は std::runtime_error を送出する
  ]
}
*/
std::string read_bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("failed to open Pure Tree snapshot");
    std::string data{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad())
        throw std::runtime_error("failed to read Pure Tree snapshot");
    return data;
}

/*
{
  責務: [
    decode: ファイル内容を検証して木へ復元する
  ]
  処理: [
    1: 外枠がなければ従来の v1 として読む
    2: 外枠の版・長さ・checksum を確認する
    3: 中身を復元する
  ]
  引数: [
    data: ファイル内容 migrated: 従来の v1 だった場合に true を書く
  ]
  戻り値: [
    1: 復元した木
  ]
  エラー: [
    1: 新しい版は UnsupportedSnapshot、破損は std::exception の派生を送出する
  ]
}
*/
PureTree decode(std::string_view data, bool& migrated) {
    migrated = false;
    if (data.starts_with(kPlainMagic)) {
        // 版1以外の素の形式は、破損ではなく読めない版として扱う
        const std::string_view rest = data.substr(kPlainMagic.size());
        const std::string_view version = rest.substr(0, rest.find_first_of("\r\n"));
        if (!version.empty() && version.find_first_not_of("0123456789") == std::string_view::npos && version != "1")
            throw UnsupportedSnapshot("unsupported Pure Tree schema version");
        migrated = true;
        return deserialize_pure_tree(data);
    }
    const std::size_t newline = data.find('\n');
    if (!data.starts_with(kSnapshotMagic) || newline == std::string_view::npos)
        throw std::invalid_argument("Pure Tree snapshot header is broken");
    const std::string_view header = data.substr(kSnapshotMagic.size(), newline - kSnapshotMagic.size());
    const std::size_t first = header.find('\t');
    if (first == std::string_view::npos)
        throw std::invalid_argument("Pure Tree snapshot header is broken");
    const std::string_view version = header.substr(0, first);
    if (version != std::to_string(kPureTreeSnapshotVersion)) {
        if (!version.empty() && version.find_first_not_of("0123456789") == std::string_view::npos)
            throw UnsupportedSnapshot("unsupported Pure Tree snapshot version");
        throw std::invalid_argument("Pure Tree snapshot version is broken");
    }
    const std::string_view payload = data.substr(newline + 1);
    const std::string expected = std::to_string(payload.size()) + '\t' + checksum_text(pure_tree_checksum(payload));
    if (header.substr(first + 1) != expected)
        throw std::invalid_argument("Pure Tree snapshot length or checksum mismatch");
    return deserialize_pure_tree(payload);
}

/*
{
  責務: [
    replace_file: 内容を一時ファイルへ書いてから対象へ置き換える
  ]
  処理: [
    1: 排他作成した一時ファイルへ書き、ディスクへ同期する
    2: 対象へ rename する
    3: 失敗時は一時ファイルを削除する
  ]
  引数: [
    path: 置き換える対象 data: 書き込む内容
  ]
  戻り値: [
  ]
  エラー: [
    1: 失敗は std::runtime_error の派生を送出する
  ]
}
*/
void replace_file(const std::filesystem::path& path, std::string_view data) {
    static std::atomic<std::uint64_t> counter{0};
    std::filesystem::path temporary = path;
    temporary += ".tmp." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "." +
                 std::to_string(counter.fetch_add(1));
#ifdef _WIN32
    std::FILE* file = _wfopen(temporary.c_str(), L"wbx");
#else
    std::FILE* file = std::fopen(temporary.c_str(), "wbx");
#endif
    if (file == nullptr)
        throw std::runtime_error("failed to create Pure Tree temporary file");
    bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size() && std::fflush(file) == 0;
#ifdef _WIN32
    written = written && _commit(_fileno(file)) == 0;
#else
    written = written && fsync(fileno(file)) == 0;
#endif
    written = std::fclose(file) == 0 && written;
    std::error_code error;
    if (written)
        std::filesystem::rename(temporary, path, error);
    if (!written || error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw std::runtime_error("failed to replace Pure Tree snapshot");
    }
}

} // namespace

/*
{
  責務: [
    pure_tree_checksum: FNV-1a 64bit の checksum を求める
  ]
  処理: [
    1: 各バイトを順に畳み込む
  ]
  引数: [
    data: 対象
  ]
  戻り値: [
    1: checksum
  ]
}
*/
std::uint64_t pure_tree_checksum(std::string_view data) noexcept {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char byte : data) {
        hash ^= static_cast<unsigned char>(byte);
        hash *= 1099511628211ULL;
    }
    return hash;
}

/*
{
  責務: [
    pure_tree_backup_path: 控えの場所を組み立てる
  ]
  処理: [
    1: .bak を付ける
  ]
  引数: [
    path: 本体の場所
  ]
  戻り値: [
    1: 控えの場所
  ]
}
*/
std::filesystem::path pure_tree_backup_path(const std::filesystem::path& path) {
    std::filesystem::path backup = path;
    backup += ".bak";
    return backup;
}

/*
{
  責務: [
    save_pure_tree_snapshot: 控えを残して本体を置き換える
  ]
  処理: [
    1: 外枠付きの内容を作る
    2: 正常な本体だけを控えへ複製する
    3: 本体を置き換える
  ]
  引数: [
    path: 保存先 tree: 保存する木
  ]
  戻り値: [
  ]
}
*/
void save_pure_tree_snapshot(const std::filesystem::path& path, const PureTree& tree) {
    const std::string payload = serialize_pure_tree(tree);
    const std::string data = std::string(kSnapshotMagic) + std::to_string(kPureTreeSnapshotVersion) + '\t' +
                             std::to_string(payload.size()) + '\t' + checksum_text(pure_tree_checksum(payload)) + '\n' +
                             payload;
    if (std::filesystem::exists(path)) {
        const std::string previous = read_bytes(path);
        bool valid = true;
        try {
            bool migrated = false;
            static_cast<void>(decode(previous, migrated));
        } catch (const UnsupportedSnapshot&) {
            throw;
        } catch (const std::invalid_argument&) {
            valid = false;
        }
        if (valid)
            replace_file(pure_tree_backup_path(path), previous);
    }
    replace_file(path, data);
}

/*
{
  責務: [
    load_pure_tree_snapshot: 本体を読み、失敗時は控えを読む
  ]
  処理: [
    1: 本体を復元する
    2: 欠損・破損なら控えを復元する
  ]
  引数: [
    path: 本体の場所
  ]
  戻り値: [
    1: 読込結果
  ]
}
*/
SnapshotLoadResult load_pure_tree_snapshot(const std::filesystem::path& path) {
    SnapshotLoadResult result;
    try {
        result.tree = decode(read_bytes(path), result.migrated);
        return result;
    } catch (const UnsupportedSnapshot&) {
        throw;
    } catch (const std::exception& error) {
        result.primary_error = error.what();
    }
    try {
        result.tree = decode(read_bytes(pure_tree_backup_path(path)), result.migrated);
    } catch (const std::exception& error) {
        throw std::runtime_error("Pure Tree snapshot cannot be recovered: primary: " + result.primary_error +
                                 "; backup: " + error.what());
    }
    result.source = SnapshotSource::backup;
    return result;
}

} // namespace kadoka::shogi::tree
