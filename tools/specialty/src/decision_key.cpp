#include "kadoka/specialty/decision_key.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::specialty {
namespace {

// {
//   責務: [hex64: 64bitの値を固定16桁の小文字16進文字列にする],
//   処理: [1: 上位桁から順に4bitずつ文字にする],
//   引数: [value: 変換する値],
//   戻り値: [text: 16桁の16進文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string hex64(std::uint64_t value) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text(16, '0');
    for (int i = 15; i >= 0; --i) {
        text[static_cast<std::size_t>(i)] = kDigits[value & 0xFU];
        value >>= 4U;
    }
    return text;
}

} // namespace

// {
//   責務: [operator==: 3つのフィールドがすべて一致するかを返す],
//   引数: [other: 比較する相手],
//   戻り値: [equal: 全フィールドが一致すれば true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool DecisionKey::operator==(const DecisionKey& other) const {
    return position_key == other.position_key && episode_digest == other.episode_digest &&
           config_hash == other.config_hash;
}

// {
//   責務: [make_decision_key: 局面・対局状態ダイジェスト・設定hashから DecisionKey を作る],
//   処理: [1: 局面のSFENを position_key にする] [2: ダイジェストと設定hashをそのまま入れる],
//   引数: [position: 意思決定の局面] [episode_digest: 対局状態のダイジェスト] [config_hash: Objective設定のhash],
//   戻り値: [key: 作成したキー],
//   副作用: [なし],
//   エラー: [なし]
// }
DecisionKey make_decision_key(const shogi::Position& position, std::uint64_t episode_digest,
                              std::uint64_t config_hash) {
    DecisionKey key;
    key.position_key = position.to_sfen();
    key.episode_digest = episode_digest;
    key.config_hash = config_hash;
    return key;
}

// {
//   責務: [decision_key_text: DecisionKey を1行の文字列にする（ログ・キー文字列化用）],
//   処理: [1: SFEN・ダイジェスト（16進16桁）・設定hash（16進16桁）を「|」で連結する],
//   引数: [key: 対象のキー],
//   戻り値: [text: 1行の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string decision_key_text(const DecisionKey& key) {
    return key.position_key + "|" + hex64(key.episode_digest) + "|" + hex64(key.config_hash);
}

} // namespace kadoka::specialty
