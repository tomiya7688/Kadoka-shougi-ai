#pragma once

#include "kadoka/tree/pure_tree.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace kadoka::shogi::tree {

/*
{
  責務: [
    kPureTreeSnapshotVersion: snapshot の入れ物形式の版を保持する
  ]
  補足: [
    中身の Pure Tree 形式の版（kPureTreeSchemaVersion）とは独立に管理する
  ]
}
*/
inline constexpr std::uint32_t kPureTreeSnapshotVersion = 1;

/*
{
  責務: [
    SnapshotSource: 木を読み込んだファイルの種類（本体または一世代前の控え）を表す
  ]
}
*/
enum class SnapshotSource : std::uint8_t {
    primary,
    backup,
};

/*
{
  責務: [
    SnapshotLoadResult: snapshot の読込結果と復旧の有無を保持する
  ]
  フィールド: [
    tree: 復元した木
    source: 読み込んだファイル
    migrated: snapshot の外枠がない従来の v1 ファイルから読んだ場合 true
    primary_error: 控えから復旧した場合の本体の失敗理由。それ以外は空
  ]
}
*/
struct SnapshotLoadResult {
    PureTree tree{};
    SnapshotSource source{SnapshotSource::primary};
    bool migrated{false};
    std::string primary_error{};
};

/*
{
  責務: [
    pure_tree_checksum: 偶発的な破損を検出する64bit値を求める
  ]
  処理: [
    1: 全バイトを FNV-1a 64bit で畳み込む
  ]
  引数: [
    data: 対象のバイト列
  ]
  戻り値: [
    1: checksum。改ざん防止には使えない
  ]
}
*/
[[nodiscard]] std::uint64_t pure_tree_checksum(std::string_view data) noexcept;

/*
{
  責務: [
    pure_tree_backup_path: 控えファイルの場所を返す
  ]
  処理: [
    1: 本体の名前の末尾に .bak を付ける
  ]
  引数: [
    path: 本体の場所
  ]
  戻り値: [
    1: 控えの場所
  ]
}
*/
[[nodiscard]] std::filesystem::path pure_tree_backup_path(const std::filesystem::path& path);

/*
{
  責務: [
    save_pure_tree_snapshot: 木を途中状態が見えないように保存する
  ]
  処理: [
    1: 木を直列化し、長さと checksum を持つ外枠を付ける
    2: 同じディレクトリの一時ファイルへ書いて同期する
    3: 既存の本体が正常なら控えへ複製する（壊れた本体は控えにしない）
    4: 一時ファイルを本体へ rename する
  ]
  引数: [
    path: 保存先 tree: 保存する木
  ]
  戻り値: [
  ]
  エラー: [
    1: 不正な木は std::invalid_argument、入出力の失敗と新しい版の本体は std::runtime_error を送出する
  ]
  補足: [
    同じ保存先への書き手は1つとする
  ]
}
*/
void save_pure_tree_snapshot(const std::filesystem::path& path, const PureTree& tree);

/*
{
  責務: [
    load_pure_tree_snapshot: snapshot を読み、壊れていれば控えから復旧する
  ]
  処理: [
    1: 本体の外枠・長さ・checksum・内容を検証する
    2: 外枠のない v1 ファイルは移行対象としてそのまま読む
    3: 本体が欠損または破損していれば控えを読む
  ]
  引数: [
    path: 本体の場所
  ]
  戻り値: [
    1: 木と読込元・移行・復旧の情報
  ]
  エラー: [
    1: 新しい版の本体、または本体と控えの両方を読めない場合は std::runtime_error を送出する
  ]
}
*/
[[nodiscard]] SnapshotLoadResult load_pure_tree_snapshot(const std::filesystem::path& path);

} // namespace kadoka::shogi::tree
