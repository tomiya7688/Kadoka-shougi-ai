#pragma once

// {
//   責務: [相手の応手の探索順を、怖さ（王手・強制の取り・犠牲・成り・玉への攻撃・不確かさ・通常）の区分と危険度で並べる FearOrdering v0 を提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::specialty {

// {
//   責務: [OpponentReplyFeatures: 相手の応手1手の怖さの特徴（区分の判定に使う性質と不確かさ・危険度）をまとめる],
//   フィールド: [is_check: 王手かどうか]
//              [is_forcing_capture: 強制の取りかどうか]
//              [is_sacrifice: 犠牲かどうか]
//              [is_promotion: 成りかどうか]
//              [is_king_attack: 玉への攻撃かどうか]
//              [uncertainty: 応手の不確かさ（有限）]
//              [risk: 応手の危険度（有限。大きいほど怖い）]
// }
struct OpponentReplyFeatures {
    // 王手かどうか
    bool is_check = false;
    // 強制の取りかどうか
    bool is_forcing_capture = false;
    // 犠牲かどうか
    bool is_sacrifice = false;
    // 成りかどうか
    bool is_promotion = false;
    // 玉への攻撃かどうか
    bool is_king_attack = false;
    // 応手の不確かさ（有限）
    double uncertainty = 0.0;
    // 応手の危険度（有限。大きいほど怖い）
    double risk = 0.0;
};

// {
//   責務: [fear_ordering: 相手の応手の添字を、区分の優先順（王手、強制の取り、犠牲、成り、玉への攻撃、不確かさ、通常）と同区分内の危険度の降順・添字の昇順で並べる],
//   処理: [1: replies が空なら検査せずに空の列を返す] [2: risk と uncertainty と uncertainty_threshold が有限かを否定形で確かめる] [3: 各応手の区分を最初に当てはまったものに決める] [4: 区分の昇順、危険度の降順、添字の昇順で添字を並べる] [5: 並べた添字の列を返す],
//   引数: [replies: 相手の応手ごとの特徴の列] [uncertainty_threshold: 不確かさの高い応手とみなす閾値（uncertainty がこの値以上なら区分6）],
//   戻り値: [order: replies の添字を探索順に並べた列。replies が空なら空],
//   副作用: [なし],
//   エラー: [risk または uncertainty が非有限なら invalid_argument] [uncertainty_threshold が非有限なら invalid_argument]
// }
[[nodiscard]] std::vector<std::size_t> fear_ordering(std::span<const OpponentReplyFeatures> replies,
                                                     double uncertainty_threshold);

} // namespace kadoka::specialty
