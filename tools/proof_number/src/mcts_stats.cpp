#include "kadoka/proof_number/mcts_stats.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace kadoka::proof_number {

namespace {

/* {"責務": "check_value: 根側視点の価値が有限で [-1, 1] の範囲にあるか確認する。範囲外の値を統計へ入れないための共通の検査", "処理": ["1: 有限でなければ例外を送出する", "2: 絶対値が 1 を超えれば例外を送出する"], "引数": {"value": "検査する価値"}, "戻り値": {}, "副作用": "なし", "エラー": {"std::invalid_argument": "有限でない、または [-1, 1] の範囲外の場合"}} */
void check_value(double value) {
    if (!std::isfinite(value))
        throw std::invalid_argument("統計の価値が有限ではありません");
    if (value < -1.0 || value > 1.0)
        throw std::invalid_argument("統計の価値が [-1, 1] の範囲外です");
}

} // namespace

/* {"責務": "mean_value: 統計量から平均価値 Q を求める", "処理": ["1: 訪問回数が 0 なら空を返す", "2: W を N で割って返す"], "引数": {"stats": "統計量"}, "戻り値": {"mean": "平均価値。未訪問なら空"}, "副作用": "なし", "エラー": "なし"} */
std::optional<double> mean_value(const VisitStats& stats) {
    if (stats.visits == 0)
        return std::nullopt;
    return stats.value_sum / static_cast<double>(stats.visits);
}

/* {"責務": "value_for_side: 根側視点の価値を節点の手番の視点へ直す", "処理": ["1: 価値を検査する", "2: OR（根側の手番）ならそのまま返す", "3: AND（相手側の手番）なら符号を反転して返す"], "引数": {"root_value": "根側視点の価値", "type": "節点の手番"}, "戻り値": {"value": "節点の手番の視点の価値"}, "副作用": "なし", "エラー": {"std::invalid_argument": "価値が不正な場合"}} */
double value_for_side(double root_value, NodeType type) {
    check_value(root_value);
    return type == NodeType::Or ? root_value : -root_value;
}

/* {"責務": "backup: 1節点の統計へ、節点の手番の視点の価値を1回分加える", "処理": ["1: 価値を検査する", "2: 訪問回数を1増やす", "3: 価値を合計へ加える"], "引数": {"stats": "更新する統計量", "value": "節点の手番の視点の価値"}, "戻り値": {}, "副作用": "stats を変更する", "エラー": {"std::invalid_argument": "価値が不正な場合（stats は変更しない）"}} */
void backup(VisitStats& stats, double value) {
    check_value(value);
    stats.visits += 1;
    stats.value_sum += value;
}

/* {"責務": "backup_path: 選択経路の各節点へ、視点を直した価値を backup する", "処理": ["1: 経路と手番の長さが一致するか確認する", "2: 根側視点の価値を検査する", "3: 各節点について視点を直し、backup する（検査は先に終える）"], "引数": {"path": "経路上の統計量（先頭が根）", "types": "経路上の各節点の手番", "root_value": "根側視点の価値"}, "戻り値": {}, "副作用": "path の各統計量を変更する", "エラー": {"std::invalid_argument": "長さが一致しない、または価値が不正な場合（path は変更しない）"}} */
void backup_path(std::span<VisitStats> path, std::span<const NodeType> types, double root_value) {
    if (path.size() != types.size())
        throw std::invalid_argument("経路と手番の長さが一致しません");
    check_value(root_value);
    for (std::size_t i = 0; i < path.size(); ++i)
        backup(path[i], value_for_side(root_value, types[i]));
}

} // namespace kadoka::proof_number
