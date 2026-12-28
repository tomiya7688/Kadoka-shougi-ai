#undef NDEBUG
#include "kadoka/tree/pure_tree_snapshot.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

using namespace kadoka::shogi::tree;

namespace {

/*
{
  責務: [
    write_text: fixture の内容をファイルへ書く
  ]
  処理: [
    1: バイナリで上書きする
  ]
  引数: [
    path: 書き込み先 text: 内容
  ]
  戻り値: [
  ]
}
*/
void write_text(const std::filesystem::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

/*
{
  責務: [
    read_text: ファイルの内容を読む
  ]
  処理: [
    1: 末尾まで読む
  ]
  引数: [
    path: 読み込み元
  ]
  戻り値: [
    1: 内容
  ]
}
*/
std::string read_text(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

/*
{
  責務: [
    expect_runtime_error: 読込や保存が拒否されることを確認する
  ]
  処理: [
    1: std::runtime_error の送出を確認する
  ]
  引数: [
    action: 実行する操作
  ]
  戻り値: [
  ]
}
*/
template <typename Action> void expect_runtime_error(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    assert(rejected);
}

} // namespace

/*
{
  責務: [
    main: snapshot の保存・移行・破損復旧を検証する
  ]
  処理: [
    1: 空木と1ノードの木を保存して読む
    2: 破損・切り詰め・欠損で控えから復旧する
    3: 従来の v1 の移行と新しい版の拒否を確認する
  ]
  引数: [
  ]
  戻り値: [
    1: 成功なら0
  ]
}
*/
int main() {
    const auto directory = std::filesystem::current_path() / "pure_tree_snapshot_fixture";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    const auto path = directory / "model.tree";
    const auto backup = pure_tree_backup_path(path);

    expect_runtime_error([&] { static_cast<void>(load_pure_tree_snapshot(path)); });

    save_pure_tree_snapshot(path, PureTree::empty());
    auto loaded = load_pure_tree_snapshot(path);
    assert(loaded.tree.nodes().empty() && !loaded.migrated && loaded.source == SnapshotSource::primary);

    PureTree one = PureTree::empty();
    one.add_node(PureTreeNode{"n0", "position", "root"});
    one.set_root("n0");
    one.record_node_result(0, TreeOutcome::win, TreeSource::self);
    save_pure_tree_snapshot(path, one);
    assert(load_pure_tree_snapshot(path).tree.nodes().size() == 1);
    const std::string good = read_text(path);

    // checksum 不一致と切り詰めは、一世代前の控えから復旧する
    std::string flipped = good;
    flipped[flipped.find("position")] = 'P';
    for (const std::string& broken : {flipped, good.substr(0, good.size() - 3), good.substr(0, 20), std::string{}}) {
        write_text(path, broken);
        loaded = load_pure_tree_snapshot(path);
        assert(loaded.source == SnapshotSource::backup && !loaded.primary_error.empty());
        assert(loaded.tree.nodes().empty());
    }
    // 壊れた本体は控えを上書きしない
    const std::string backup_before = read_text(backup);
    save_pure_tree_snapshot(path, one);
    assert(read_text(backup) == backup_before);
    std::filesystem::remove(path);
    assert(load_pure_tree_snapshot(path).source == SnapshotSource::backup);

    write_text(path, "broken");
    write_text(backup, "broken");
    expect_runtime_error([&] { static_cast<void>(load_pure_tree_snapshot(path)); });

    // 外枠のない v1 は読めて、次の保存で外枠付きになる
    write_text(path, serialize_pure_tree(one));
    loaded = load_pure_tree_snapshot(path);
    assert(loaded.migrated && loaded.tree.nodes().size() == 1);
    save_pure_tree_snapshot(path, loaded.tree);
    assert(!load_pure_tree_snapshot(path).migrated);
    assert(read_text(backup) == serialize_pure_tree(one));

    // 新しい版は控えへ切り替えず、上書きもしない
    for (const std::string newer : {"KADOKA_PURE_TREE_SNAPSHOT\t2\t0\t0\n", "KADOKA_PURE_TREE\t2\nROOT\t\n"}) {
        write_text(path, newer);
        expect_runtime_error([&] { static_cast<void>(load_pure_tree_snapshot(path)); });
        expect_runtime_error([&] { save_pure_tree_snapshot(path, one); });
        assert(read_text(path) == newer);
    }

    // 一時ファイルは残らない
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        assert(entry.path().filename().string().find(".tmp.") == std::string::npos);
    std::filesystem::remove_all(directory);
    return 0;
}
