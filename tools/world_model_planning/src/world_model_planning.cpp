#include "kadoka/world_model/world_model_planning.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::world_model {
namespace {

/*
{
  "責務": { "is_finite_all": "数値列の全成分が有限値（NaN と無限大を除く）かを判定する" },
  "処理": ["先頭から各成分が有限かを調べ、1 つでも有限でなければ false を返す"],
  "引数": { "values": "判定する数値列" },
  "戻り値": { "finite": "全成分が有限なら true" }
}
*/
bool is_finite_all(const std::vector<double>& values) {
    // 空の列は全成分が有限とみなす
    for (double v : values) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": { "Planner": "1 回の plan_lookahead の中で、model と候補集合を保持し、先読みの期待値を再帰的に求める" },
  "フィールド": {
    "model_": "状態と行動から次の状態と報酬を返す遷移関数への参照",
    "candidates_": "全手番で使う行動の候補集合への参照"
  },
  "処理": [
    "expected は深さ 0 なら 0、そうでなければ全候補の action_value の平均を返す",
    "action_value は model で 1 手進め、即時報酬と次の状態での expected の和を返す",
    "model の出力に非有限値があれば std::runtime_error を投げる"
  ],
  "補足": ["参照を保持するため、Planner は plan_lookahead の呼び出し中だけ使う"]
}
*/
class Planner {
  public:
    /*
    {
      "責務": { "Planner": "model と候補集合の参照を受け取り、探索に使う状態を初期化する" },
      "引数": {
        "model": "遷移関数への参照",
        "candidates": "候補集合への参照（空でないこと）"
      },
      "副作用": { "なし": "参照を保持するだけで、値は変更しない" }
    }
    */
    Planner(const TransitionFn& model, const std::vector<std::uint32_t>& candidates)
        : model_(model), candidates_(candidates) {}

    /*
    {
      "責務": { "expected": "状態から残り depth 段の先読みの期待値を、候補の一様な平均として求める" },
      "処理": [
        "depth が 0 なら、model を呼ばずに 0 を返す",
        "全候補について action_value を求め、その平均を返す"
      ],
      "引数": {
        "state": "先読みを始める状態",
        "depth": "残りの段数。0 以上"
      },
      "戻り値": { "value": "候補の平均の期待値" },
      "副作用": { "model": "候補数の depth 乗回まで model を呼ぶ" }
    }
    */
    [[nodiscard]] double expected(const std::vector<double>& state, std::int32_t depth) const {
        // 深さ 0 は先読みを行わないので、期待値は 0 とする
        if (depth == 0) {
            return 0.0;
        }
        double sum = 0.0;
        for (std::uint32_t action : candidates_) {
            sum += action_value(state, action, depth);
        }
        // 候補の一様な平均。候補が空の場合は plan_lookahead が事前に弾いている
        return sum / static_cast<double>(candidates_.size());
    }

    /*
    {
      "責務": { "action_value": "1 手進めたときの即時報酬と、次の状態での残り段の期待値の和を求める" },
      "処理": [
        "model で行動を適用し、次の状態と即時報酬を得る",
        "報酬と次の状態に非有限値がないことを確かめる",
        "即時報酬に、次の状態で depth - 1 段先読みした expected を加えて返す"
      ],
      "引数": {
        "state": "行動を適用する前の状態",
        "action": "適用する行動",
        "depth": "この行動を含む残りの段数。1 以上"
      },
      "戻り値": { "value": "即時報酬と将来の期待値の和" },
      "副作用": { "model": "model を 1 回呼ぶ" },
      "エラー": { "std::runtime_error": "model の報酬または次の状態に非有限値がある" }
    }
    */
    [[nodiscard]] double action_value(const std::vector<double>& state, std::uint32_t action,
                                      std::int32_t depth) const {
        TransitionResult result = model_(state, action);
        // モデルの出力が壊れていると、以降の平均がすべて壊れるため、ここで止める
        if (!std::isfinite(result.reward) || !is_finite_all(result.next_state)) {
            throw std::runtime_error("world model returned a non-finite reward or state");
        }
        return result.reward + expected(result.next_state, depth - 1);
    }

  private:
    // 遷移関数（呼び出し元が所有する）
    const TransitionFn& model_;
    // 候補集合（呼び出し元が所有する）
    const std::vector<std::uint32_t>& candidates_;
};

/*
{
  "責務": { "validate_request": "plan_lookahead の入力が先読みの前提を満たすかを検査する" },
  "処理": [
    "model が空（呼び出せない）なら例外を投げる",
    "depth が負なら例外を投げる",
    "candidates が空なら例外を投げる",
    "root_state に非有限値があれば例外を投げる"
  ],
  "引数": {
    "model": "遷移関数",
    "request": "検査する先読みの要求"
  },
  "エラー": {
    "std::invalid_argument": "model が空、depth が負、candidates が空、root_state に非有限値がある"
  },
  "補足": ["検査は値を変更しない。通ったものだけ先読みに進める"]
}
*/
void validate_request(const TransitionFn& model, const PlanningRequest& request) {
    // 空の std::function は呼び出せないため、先に弾く
    if (!model) {
        throw std::invalid_argument("world model transition function must not be empty");
    }
    if (request.depth < 0) {
        throw std::invalid_argument("planning depth must be 0 or greater");
    }
    if (request.candidates.empty()) {
        throw std::invalid_argument("planning candidates must not be empty");
    }
    if (!is_finite_all(request.root_state)) {
        throw std::invalid_argument("root state must contain only finite values");
    }
}

} // namespace

/*
{
  "責務": { "plan_lookahead": "世界モデル上で指定の深さまで先読みし、根の各候補の期待値を平均で返す" },
  "処理": [
    "validate_request で入力を検査する",
    "深さ 0 なら model を呼ばず、全候補の値を 0 とする",
    "深さが 1 以上なら、各根候補について Planner::action_value で期待値を求める",
    "候補の並び順に ActionValue を作り、値が有限であることを確かめて返す"
  ],
  "引数": {
    "model": "状態と行動から次の状態と報酬を返す遷移関数",
    "request": "根の状態・候補集合・深さ"
  },
  "戻り値": { "values": "候補と同じ並びの ActionValue の配列" },
  "副作用": { "model": "model 自体の副作用に従う。本関数は状態を保持しない" },
  "エラー": {
    "std::invalid_argument": "model が空、depth が負、candidates が空、root_state に非有限値がある",
    "std::runtime_error": "model の報酬や次の状態に非有限値がある、または計算結果が非有限になった"
  },
  "補足": [
    "同じ入力に対して同じ結果を返す（乱数を使わない）",
    "計算量は候補数を k とすると深さに対して O(k^depth) 回の model 呼び出し"
  ]
}
*/
std::vector<ActionValue> plan_lookahead(const TransitionFn& model, const PlanningRequest& request) {
    validate_request(model, request);

    Planner planner(model, request.candidates);
    std::vector<ActionValue> values;
    values.reserve(request.candidates.size());
    for (std::uint32_t action : request.candidates) {
        // 深さ 0 は model を呼ばず 0 とする。深さ 1 以上は根の行動から先読みする
        const double value = request.depth == 0 ? 0.0 : planner.action_value(request.root_state, action, request.depth);
        // 途中の和が溢れて無限大や NaN になった場合は、結果として返さない
        if (!std::isfinite(value)) {
            throw std::runtime_error("planning produced a non-finite value");
        }
        values.push_back(ActionValue{action, value});
    }
    return values;
}

} // namespace kadoka::world_model
