// つめるやつの登録簿ファイル（#196）が、既定の設定の個体と一致し、保存形式で読み書きできることを検証する。
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/tsumeru/tsumeru_engine.hpp"
#include "kadoka/tsumeru/tsumeru_participant.hpp"

#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

/* {
  "責務": { "require": "期待条件が偽なら失敗理由を付けて例外を投げる" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "read_file": "バイナリモードでファイルの全体を文字列として読む" },
  "引数": { "path": "読むファイルのパス" },
  "戻り値": { "content": "ファイルの内容" },
  "副作用": "ファイルを読む",
  "エラー": { "std::runtime_error": "ファイルが開けない" }
} */
std::string read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    require(static_cast<bool>(input), "登録簿ファイルが開けない: " + path);
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

/* {
  "責務": { "test_registry_file_matches_default_participant": "登録簿ファイルが既定の設定の個体を1件だけ持ち、保存形式がバイト単位で一致する" },
  "処理": [
    "ファイルを読み、Registry として復元する",
    "既定の設定の個体の ID が登録簿の唯一の ID と一致することを確かめる",
    "既定の個体を登録し直した保存形式が、ファイルのバイト列と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "ファイルを読む",
  "エラー": { "std::runtime_error": "期待と違う" }
} */
void test_registry_file_matches_default_participant() {
    const std::string content = read_file(KADOKA_TSUMERU_REGISTRY_FILE);
    const kadoka::best::ParticipantRegistry restored = kadoka::best::deserialize_registry(content);
    const auto participant =
        kadoka::tsumeru::make_tsumeru_participant(kadoka::tsumeru::TsumeruEngineConfig{});
    kadoka::best::ParticipantRegistry expected;
    expected.register_participant(participant);
    require(kadoka::best::serialize_registry(expected) == content,
            "登録簿ファイルが既定の設定の個体と一致しない（tools/tsumeru/registry/write_league_registry.cpp で作り直す）");
    require(kadoka::best::serialize_registry(restored) == content, "復元後の保存形式が元のバイト列と一致しない");
}

} // namespace

/* {
  "責務": { "main": "登録簿ファイルの検査を実行する" },
  "戻り値": { "exit_code": "成功なら 0" },
  "副作用": "ファイルを読む（失敗時は例外で終了する）",
  "エラー": "検査が失敗すると std::runtime_error で終了する"
} */
int main() {
    test_registry_file_matches_default_participant();
    return 0;
}
