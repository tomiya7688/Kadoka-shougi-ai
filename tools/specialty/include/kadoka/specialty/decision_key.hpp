#pragma once

// {
//   責務: [意思決定のキャッシュキー（DecisionKey）を提供する。局面だけでなく対局状態ダイジェストと設定hashを含め、履歴が違う同一局面を別の決定として扱う],
//   依存: [kadoka_shogi_core（Position）]
// }

#include "kadoka/position.hpp"

#include <cstdint>
#include <string>

namespace kadoka::specialty {

// {
//   責務: [DecisionKey: 1回の意思決定を一意に識別するキー（PositionKey + EpisodeStateDigest + objective_config_hash）],
//   フィールド: [position_key: 局面のSFEN] [episode_digest: 対局状態のダイジェスト] [config_hash: Objective設定のhash],
//   副作用: [なし],
//   エラー: [なし]
// }
struct DecisionKey {
    std::string position_key;
    std::uint64_t episode_digest{0};
    std::uint64_t config_hash{0};

    // {
    //   責務: [operator==: 3つのフィールドがすべて一致するかを返す],
    //   引数: [other: 比較する相手],
    //   戻り値: [equal: 全フィールドが一致すれば true],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] bool operator==(const DecisionKey& other) const;
};

// {
//   責務: [make_decision_key: 局面・対局状態ダイジェスト・設定hashから DecisionKey を作る],
//   処理: [1: 局面のSFENを position_key にする] [2: ダイジェストと設定hashをそのまま入れる],
//   引数: [position: 意思決定の局面] [episode_digest: 対局状態のダイジェスト] [config_hash: Objective設定のhash],
//   戻り値: [key: 作成したキー],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] DecisionKey make_decision_key(const shogi::Position& position, std::uint64_t episode_digest,
                                            std::uint64_t config_hash);

// {
//   責務: [decision_key_text: DecisionKey を1行の文字列にする（ログ・キー文字列化用）],
//   処理: [1: SFEN・ダイジェスト（16進16桁）・設定hash（16進16桁）を「|」で連結する],
//   引数: [key: 対象のキー],
//   戻り値: [text: 1行の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string decision_key_text(const DecisionKey& key);

} // namespace kadoka::specialty
