#include "kadoka/pareto_selection/pareto_selection.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::pareto_selection {
namespace {

/* {
  "責務": "check_values: 1つの候補の指標値が向きの数と一致し、すべて有限かを確かめる",
  "処理": "1: 向きが1つ以上あるかを確かめる 2: 指標数が向きの数と一致するかを確かめる 3: 各値が有限かを確かめる",
  "引数": "values: 検査する指標値 / directions: 指標ごとの向き",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不正なら invalid_argument"
} */
void check_values(std::span<const double> values, std::span<const Direction> directions) {
    if (directions.empty())
        throw std::invalid_argument("pareto directions must not be empty");
    if (values.size() != directions.size())
        throw std::invalid_argument("metric count must match the number of directions");
    for (const double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument("metric value must be finite");
    }
}

/* {
  "責務": "oriented: 指標値を最大化の向きへそろえる",
  "処理": "1: 最小化の指標なら符号を反転する 2: 最大化の指標ならそのまま返す",
  "引数": "value: 指標値（有限値であること） / direction: 指標の向き",
  "戻り値": "最大化へそろえた値。値が大きいほど良い",
  "副作用": "なし",
  "エラー": "なし（検査は呼び出し側で済ませている）"
} */
double oriented(double value, Direction direction) {
    return direction == Direction::Minimize ? -value : value;
}

/* {
  "責務": "dominates_checked: 検査済みの2候補について支配関係を判定する",
  "処理": "1: 全指標を最大化へそろえて比べる 2: 1つでも a が b に劣れば false 3: 1つ以上で a が b より大きければ true",
  "引数": "a: 検査済みの候補 a の指標値 / b: 検査済みの候補 b の指標値 / directions: 指標ごとの向き（a と b の指標数と一致）",
  "戻り値": "a が b を支配すれば true",
  "副作用": "なし",
  "エラー": "なし（検査は呼び出し側で済ませている）"
} */
bool dominates_checked(std::span<const double> a, std::span<const double> b, std::span<const Direction> directions) {
    bool strictly_better = false;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const double a_value = oriented(a[i], directions[i]);
        const double b_value = oriented(b[i], directions[i]);
        // 1つでも a が b に劣る指標があれば、a は b を支配しない。
        if (a_value < b_value)
            return false;
        if (a_value > b_value)
            strictly_better = true;
    }
    return strictly_better;
}

} // namespace

bool dominates(std::span<const double> a, std::span<const double> b, std::span<const Direction> directions) {
    check_values(a, directions);
    check_values(b, directions);
    return dominates_checked(a, b, directions);
}

std::vector<std::size_t> pareto_front(std::span<const std::vector<double>> candidates,
                                      std::span<const Direction> directions) {
    // 先に全候補を検査し、途中で失敗して一部だけ処理される状態を避ける。
    for (const std::vector<double>& candidate : candidates)
        check_values(candidate, directions);

    std::vector<std::size_t> front;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        bool dominated = false;
        for (std::size_t j = 0; j < candidates.size() && !dominated; ++j) {
            if (j != i && dominates_checked(candidates[j], candidates[i], directions))
                dominated = true;
        }
        // 他のどの候補にも支配されない候補だけを、入力順に残す。
        if (!dominated)
            front.push_back(i);
    }
    return front;
}

} // namespace kadoka::pareto_selection
