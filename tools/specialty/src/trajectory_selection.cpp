#include "kadoka/specialty/trajectory_selection.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace kadoka::specialty {

namespace {

/*
{
  "責務": "軌跡の手の並びを上限の手数で切り捨てたコピーを作る",
  "処理": ["1: moves の先頭 max_length 手だけを取り出す"],
  "引数": {
    "moves": "元の手の並び",
    "max_length": "残す手数の上限"
  },
  "戻り値": "切り捨て後の手の並び",
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::vector<std::string> truncate_moves(const std::vector<std::string>& moves, std::size_t max_length) {
    // 手数が上限以下ならそのままコピーし、超えた分だけ末尾を捨てる
    const std::size_t keep = std::min(moves.size(), max_length);
    return std::vector<std::string>(moves.begin(), moves.begin() + static_cast<std::ptrdiff_t>(keep));
}

} // namespace

/*
{
  "責務": "候補軌跡の中から評価値が最大の軌跡を決定的に選ぶ",
  "処理": [
    "1: limits の max_candidates と max_length が 0 なら拒否する",
    "2: 入力順の先頭から max_candidates 個までを比較対象にする",
    "3: 比較対象の score が有限でなければ拒否する",
    "4: 各候補の moves を max_length 手で切り捨てる",
    "5: score・辞書順の moves・入力位置の順で最良の候補を決める",
    "6: 比較対象が無ければ found が false の結果を返す"
  ],
  "引数": {
    "candidates": "候補軌跡の列",
    "limits": "候補数と手数の上限"
  },
  "戻り値": "選ばれた軌跡の TrajectorySelection",
  "副作用": "なし",
  "エラー": "max_candidates または max_length が 0 なら invalid_argument。比較対象の score が非有限なら invalid_argument"
}
*/
TrajectorySelection select_best_trajectory(std::span<const TrajectoryCandidate> candidates, TrajectoryLimits limits) {
    // 1: 上限が 0 だと比較も切り捨ても意味を持たないので拒否する
    if (limits.max_candidates == 0 || limits.max_length == 0) {
        throw std::invalid_argument("trajectory limits must be positive");
    }

    // 2: 入力順の先頭から上限個までを比較対象にする
    const std::size_t count = std::min(candidates.size(), limits.max_candidates);

    // 3: 比較対象に非有限の score があれば拒否する（NaN は比較を壊すため）
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(candidates[i].score)) {
            throw std::invalid_argument("trajectory score must be finite");
        }
    }

    TrajectorySelection result;
    if (count == 0) {
        // 6: 比較対象が無ければ選択なしを返す
        return result;
    }

    // 4〜5: 手数で切り捨てた軌跡を比べ、score 最大・辞書順最小・入力位置最小の候補を選ぶ
    std::size_t best = 0;
    std::vector<std::string> best_moves = truncate_moves(candidates[0].moves, limits.max_length);
    for (std::size_t i = 1; i < count; ++i) {
        std::vector<std::string> moves = truncate_moves(candidates[i].moves, limits.max_length);
        const double score = candidates[i].score;
        const double best_score = candidates[best].score;
        // 同点の判定を含め、先に見つけた候補（入力位置が小さい候補）を残すため厳密な比較だけで置き換える
        bool better = score > best_score;
        if (score == best_score) {
            better = moves < best_moves;
        }
        if (better) {
            best = i;
            best_moves = std::move(moves);
        }
    }

    result.found = true;
    result.index = best;
    result.moves = std::move(best_moves);
    result.score = candidates[best].score;
    return result;
}

} // namespace kadoka::specialty
