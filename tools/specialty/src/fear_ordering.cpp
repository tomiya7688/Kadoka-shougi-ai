#include "kadoka/specialty/fear_ordering.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace kadoka::specialty {

namespace {

// {
//   責務: [fear_section: 応手の特徴から探索区分（1..7）を決める],
//   処理: [1: 王手を区分1とする] [2: 強制の取りを区分2とする] [3: 犠牲を区分3とする] [4: 成りを区分4とする] [5: 玉への攻撃を区分5とする] [6: 不確かさが閾値以上なら区分6とする] [7: 以上のどれにも当てはまらなければ区分7（通常）とする],
//   引数: [reply: 応手の特徴] [uncertainty_threshold: 不確かさの閾値],
//   戻り値: [section: 探索区分（小さいほど先に探索する）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t fear_section(const OpponentReplyFeatures& reply, const double uncertainty_threshold) {
    // 最初に当てはまった区分を採る（判定順は仕様の 1 から 7）
    if (reply.is_check)
        return 1;
    if (reply.is_forcing_capture)
        return 2;
    if (reply.is_sacrifice)
        return 3;
    if (reply.is_promotion)
        return 4;
    if (reply.is_king_attack)
        return 5;
    if (reply.uncertainty >= uncertainty_threshold)
        return 6;
    return 7;
}

} // namespace

// {
//   責務: [fear_ordering: 相手の応手の添字を、区分の優先順と同区分内の危険度の降順・添字の昇順で並べる],
//   処理: [1: replies が空なら検査せずに空の列を返す] [2: risk と uncertainty と uncertainty_threshold が有限かを否定形で確かめる] [3: 各応手の区分を最初に当てはまったものに決める] [4: 区分の昇順、危険度の降順、添字の昇順で添字を並べる] [5: 並べた添字の列を返す],
//   引数: [replies: 相手の応手ごとの特徴の列] [uncertainty_threshold: 不確かさの高い応手とみなす閾値（uncertainty がこの値以上なら区分6）],
//   戻り値: [order: replies の添字を探索順に並べた列。replies が空なら空],
//   副作用: [なし],
//   エラー: [risk または uncertainty が非有限なら invalid_argument] [uncertainty_threshold が非有限なら invalid_argument]
// }
std::vector<std::size_t> fear_ordering(std::span<const OpponentReplyFeatures> replies,
                                       const double uncertainty_threshold) {
    // 空なら検査より先に空の列を返す（scariest_response と同じ方針）
    if (replies.empty())
        return {};

    // 否定形で書き、NaN や inf も非有限として扱う
    if (!std::isfinite(uncertainty_threshold))
        throw std::invalid_argument("fear_ordering: uncertainty_threshold must be finite");
    for (const OpponentReplyFeatures& reply : replies) {
        if (!std::isfinite(reply.risk))
            throw std::invalid_argument("fear_ordering: risk must be finite");
        if (!std::isfinite(reply.uncertainty))
            throw std::invalid_argument("fear_ordering: uncertainty must be finite");
    }

    // 各応手の区分を先に決めておく（比較のたびに判定し直さない）
    std::vector<std::size_t> sections(replies.size());
    for (std::size_t i = 0; i < replies.size(); ++i)
        sections[i] = fear_section(replies[i], uncertainty_threshold);

    // 添字を 0 から順に並べ、区分の昇順・危険度の降順・添字の昇順で比べる
    std::vector<std::size_t> order(replies.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](const std::size_t a, const std::size_t b) {
        // 区分が小さいほど先に探索する
        if (sections[a] != sections[b])
            return sections[a] < sections[b];
        // 同区分では危険度が大きいほど先に探索する
        if (replies[a].risk != replies[b].risk)
            return replies[a].risk > replies[b].risk;
        // 同値なら元の添字の小さい順（安定）
        return a < b;
    });
    return order;
}

} // namespace kadoka::specialty
