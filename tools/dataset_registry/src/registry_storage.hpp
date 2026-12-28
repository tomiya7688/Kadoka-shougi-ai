#ifndef KADOKA_DATASET_REGISTRY_STORAGE_HPP
#define KADOKA_DATASET_REGISTRY_STORAGE_HPP

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace kadoka::dataset::detail {

// {
//   責務: [valid_id: 大小文字の衝突とWindows予約名を避けてファイル名を限定する],
//   引数: [value: 候補],
//   戻り値: [valid: 使用できる場合true]
// }
[[nodiscard]] bool valid_id(std::string_view value);

// {
//   責務: [valid_text: 自由記述欄の空値・UTF-8・過大入力を検証する],
//   引数: [value: 候補] [required: 空欄を許すか],
//   戻り値: [valid: 使用できる場合true]
// }
[[nodiscard]] bool valid_text(std::string_view value, bool required);

// {
//   責務: [append_field: 長さ付きfieldを曖昧さなく保存する],
//   引数: [record: 書き込み先] [value: 保存値],
//   戻り値: []
// }
void append_field(std::string& record, std::string_view value);

// {
//   責務: [read_field: 長さ付きfieldを境界検査して読み取る],
//   引数: [record: 保存内容] [offset: 次の読み取り位置],
//   戻り値: [field: 読み取った値]
// }
[[nodiscard]] std::string read_field(std::string_view record, std::size_t& offset);

// {
//   責務: [read_file: 通常ファイルであることと上限を確認して全内容を読む],
//   引数: [path: 読み取り対象] [max_bytes: 許容する最大byte数],
//   戻り値: [contents: 内容],
//   エラー: [通常ファイルでない・上限超過・読み取り失敗で例外]
// }
[[nodiscard]] std::string read_file(const std::filesystem::path& path, std::uintmax_t max_bytes);

// {
//   責務: [RegistryLock: registry directoryへの書き込みをprocess間とthread間で排他する],
//   処理: [OSのfile lockを使うため、processが異常終了してもOSが解放する],
//   フィールド: [handle_: lock fileのOS handle]
// }
class RegistryLock {
  public:
    // {
    //   責務: [RegistryLock: lockを取得できるまで待つ],
    //   引数: [directory: registry directory],
    //   戻り値: [lock: 保持中のlock],
    //   エラー: [lock fileを開けない・lockできない場合std::runtime_error]
    // }
    explicit RegistryLock(const std::filesystem::path& directory);
    // {
    //   責務: [~RegistryLock: lockを解放する],
    //   戻り値: []
    // }
    ~RegistryLock();
    RegistryLock(const RegistryLock&) = delete;
    RegistryLock& operator=(const RegistryLock&) = delete;

  private:
    std::intptr_t handle_;
};

// {
//   責務: [WriteStage: 公開処理の中断試験で使う段階を表す],
//   値: [temp_written: 一時ファイル書き込み後・同期前] [temp_synced: 同期後・rename前]
//     [renamed: rename後・directory同期前]
// }
enum class WriteStage : std::uint8_t { temp_written, temp_synced, renamed };

// {
//   責務: [recover_temporaries: 中断した書き込みが残した一時ファイルを削除する],
//   引数: [directory: registry directory],
//   戻り値: [],
//   補足: [RegistryLockの保持中にだけ呼ぶ]
// }
void recover_temporaries(const std::filesystem::path& directory);

// {
//   責務: [publish_file: 一時ファイルを同期してからrenameし、directoryも同期する],
//   引数: [destination: 公開先] [contents: 内容] [hook: 段階ごとの通知。空でもよい],
//   戻り値: [],
//   補足: [RegistryLockの保持中にだけ呼ぶ]
// }
void publish_file(const std::filesystem::path& destination, std::string_view contents,
                  const std::function<void(WriteStage)>& hook = {});

// {
//   責務: [sync_directory: directory entryを永続化する],
//   引数: [directory: 対象],
//   戻り値: []
// }
void sync_directory(const std::filesystem::path& directory);

} // namespace kadoka::dataset::detail

#endif // KADOKA_DATASET_REGISTRY_STORAGE_HPP
