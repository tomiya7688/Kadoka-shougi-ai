#include "kadoka/world_model/world_model_planning.hpp"

#include <cctype>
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
  "責務": { "is_blank": "文字列が空、または空白文字だけからなるかを判定する" },
  "処理": ["先頭から各文字が空白かを調べ、空白でない文字が 1 つでもあれば false を返す"],
  "引数": { "text": "判定する文字列" },
  "戻り値": { "blank": "空または空白だけなら true" }
}
*/
bool is_blank(const std::string& text) {
    for (char c : text) {
        // 符号なしに直してから判定し、負の char を未定義にしない
        if (std::isspace(static_cast<unsigned char>(c)) == 0) {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": { "SearchStopped": "予算切れや取消で先読みを途中で止めることを、評価の深い所から根まで伝える内部用の例外値" },
  "フィールド": { "reason": "止まった理由（kBudgetExhausted または kCancelled）" },
  "補足": ["plan_within_budget の中でだけ捕まえる。plan_lookahead は予算を持たないため投げない"]
}
*/
struct SearchStopped {
    StopReason reason;
};

/*
{
  "責務": { "Planner": "1 回の先読みの中で、model・候補集合・任意の予算と取消を保持し、期待値を再帰的に求める" },
  "フィールド": {
    "model_": "状態と行動から次の状態と報酬を返す遷移関数への参照",
    "candidates_": "全手番で使う行動の候補集合への参照",
    "budget_": "model 呼び出しの上限。nullptr なら上限を設けない",
    "cancel_": "取消の確認関数への参照。空なら取消を行わない",
    "model_calls_": "これまでに呼んだ model の回数"
  },
  "処理": [
    "expected は深さ 0 なら 0、そうでなければ全候補の action_value の平均を返す",
    "action_value は model 呼び出しの前に確認し、即時報酬と次の状態での expected の和を返す",
    "model の出力に非有限値があれば std::runtime_error を投げる"
  ],
  "補足": ["参照を保持するため、Planner は呼び出し元の関数の中だけ使う"]
}
*/
class Planner {
  public:
    /*
    {
      "責務": { "Planner": "model・候補集合・予算・取消の参照を受け取り、探索に使う状態を初期化する" },
      "引数": {
        "model": "遷移関数への参照",
        "candidates": "候補集合への参照（空でないこと）",
        "budget": "model 呼び出しの上限への参照。nullptr なら上限なし",
        "cancel": "取消の確認関数への参照。空なら取消なし"
      },
      "副作用": { "なし": "参照を保持し、呼び出し回数を 0 にするだけ" }
    }
    */
    Planner(const TransitionFn& model, const std::vector<std::uint32_t>& candidates, const PlanningBudget* budget,
            const CancelFn& cancel)
        : model_(model), candidates_(candidates), budget_(budget), cancel_(cancel) {}

    /*
    {
      "責務": { "check_stop": "取消が求められていれば、評価を止めるために SearchStopped を投げる" },
      "処理": ["取消の関数が空でなく、真を返したら kCancelled で投げる"],
      "副作用": { "cancel": "取消の関数を 1 回呼ぶ" },
      "エラー": { "SearchStopped": "取消が求められた" }
    }
    */
    void check_stop() const {
        if (cancel_ && cancel_()) {
            throw SearchStopped{StopReason::kCancelled};
        }
    }

    /*
    {
      "責務": { "before_model_call": "model を呼ぶ前に、取消と呼び出し回数の上限を確かめて回数を 1 増やす" },
      "処理": [
        "取消を確かめる",
        "上限があり、呼び出し回数が上限以上なら kBudgetExhausted で投げる",
        "呼び出し回数を 1 増やす"
      ],
      "副作用": { "model_calls_": "呼び出し回数を 1 増やす" },
      "エラー": { "SearchStopped": "取消が求められた、または上限に達した" }
    }
    */
    void before_model_call() {
        check_stop();
        if (budget_ != nullptr && model_calls_ >= budget_->max_model_calls) {
            throw SearchStopped{StopReason::kBudgetExhausted};
        }
        ++model_calls_;
    }

    /*
    {
      "責務": { "model_calls": "これまでに呼んだ model の回数を返す" },
      "戻り値": { "count": "model を呼んだ回数" }
    }
    */
    [[nodiscard]] std::uint64_t model_calls() const {
        return model_calls_;
    }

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
    [[nodiscard]] double expected(const std::vector<double>& state, std::int32_t depth) {
        // 深さ 0 は先読みを行わないので、期待値は 0 とする
        if (depth == 0) {
            return 0.0;
        }
        double sum = 0.0;
        for (std::uint32_t action : candidates_) {
            sum += action_value(state, action, depth);
        }
        // 候補の一様な平均。候補が空の場合は呼び出し側が事前に弾いている
        return sum / static_cast<double>(candidates_.size());
    }

    /*
    {
      "責務": { "action_value": "1 手進めたときの即時報酬と、次の状態での残り段の期待値の和を求める" },
      "処理": [
        "before_model_call で取消と上限を確かめる",
        "model で行動を適用し、次の状態・即時報酬・終局の有無を得る",
        "報酬と次の状態に非有限値がないことを確かめる",
        "終局なら報酬だけを返す。そうでなければ次の状態で depth - 1 段先読みした expected を加えて返す"
      ],
      "引数": {
        "state": "行動を適用する前の状態",
        "action": "適用する行動",
        "depth": "この行動を含む残りの段数。1 以上"
      },
      "戻り値": { "value": "即時報酬と将来の期待値の和" },
      "副作用": { "model": "model を 1 回呼ぶ" },
      "エラー": {
        "std::runtime_error": "model の報酬または次の状態に非有限値がある",
        "SearchStopped": "取消が求められた、または上限に達した"
      }
    }
    */
    [[nodiscard]] double action_value(const std::vector<double>& state, std::uint32_t action, std::int32_t depth) {
        before_model_call();
        TransitionResult result = model_(state, action);
        // モデルの出力が壊れていると、以降の平均がすべて壊れるため、ここで止める
        if (!std::isfinite(result.reward) || !is_finite_all(result.next_state)) {
            throw std::runtime_error("world model returned a non-finite reward or state");
        }
        // 終局の後には先読みを続けないため、期待値は 0 とする
        if (result.terminal) {
            return result.reward;
        }
        return result.reward + expected(result.next_state, depth - 1);
    }

  private:
    // 遷移関数（呼び出し元が所有する）
    const TransitionFn& model_;
    // 候補集合（呼び出し元が所有する）
    const std::vector<std::uint32_t>& candidates_;
    // model 呼び出しの上限（呼び出し元が所有する。nullptr なら上限なし）
    const PlanningBudget* budget_;
    // 取消の確認関数（呼び出し元が所有する）
    const CancelFn& cancel_;
    // これまでの model 呼び出し回数
    std::uint64_t model_calls_{0};
};

/*
{
  "責務": { "validate_request": "先読みの入力が前提を満たすかを検査する" },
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

/*
{
  "責務": { "validate_budget": "予算つき先読みの trace 用の入力（version）が前提を満たすかを検査する" },
  "処理": ["version が空または空白だけなら例外を投げる"],
  "引数": { "budget": "検査する予算" },
  "エラー": { "std::invalid_argument": "version が空または空白だけ" }
}
*/
void validate_budget(const PlanningBudget& budget) {
    if (is_blank(budget.version)) {
        throw std::invalid_argument("planning budget version must not be empty");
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

    // 予算と取消を持たない（nullptr と空の関数）ので、探索は最後まで進む
    const CancelFn no_cancel;
    Planner planner(model, request.candidates, nullptr, no_cancel);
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

/*
{
  "責務": { "select_best_index": "期待値の並びから最大値を持つ要素の添字を選ぶ（同点は先頭を優先する）" },
  "処理": [
    "空の並びなら例外を投げる",
    "各要素の値が有限かを確かめ、有限でなければ例外を投げる",
    "先頭から順に、厳密に大きい値が現れた時だけ添字を更新する"
  ],
  "引数": { "values": "候補と値の並び" },
  "戻り値": { "index": "最大値を持つ要素の添字（同点なら最小の添字）" },
  "エラー": {
    "std::invalid_argument": "values が空",
    "std::runtime_error": "値に非有限値がある"
  },
  "補足": ["同点の扱いを先頭優先に固定し、同じ入力で同じ添字を返すようにしている"]
}
*/
std::size_t select_best_index(const std::vector<ActionValue>& values) {
    if (values.empty()) {
        throw std::invalid_argument("select_best_index requires at least one value");
    }
    for (const ActionValue& item : values) {
        if (!std::isfinite(item.value)) {
            throw std::runtime_error("select_best_index received a non-finite value");
        }
    }
    std::size_t best = 0;
    for (std::size_t i = 1; i < values.size(); ++i) {
        // 同点では既存の添字を残し、先頭の候補を優先する
        if (values[i].value > values[best].value) {
            best = i;
        }
    }
    return best;
}

/*
{
  "責務": { "plan_within_budget": "model 呼び出しの上限と取消の確認つきで先読みし、完了した根候補の結果と停止理由を返す" },
  "処理": [
    "model・request・budget を検査する（plan_lookahead と同じ規則。version が空白だけなら例外）",
    "根候補を順に評価する。各根候補の前と各 model 呼び出しの直前に、取消と呼び出し回数の上限を確かめる",
    "上限に達するか取消されたら、その時点で評価中の根候補を捨てて停止する",
    "完了した根候補だけを ActionValue として並べ、その中から select_best_index で着手を選ぶ"
  ],
  "引数": {
    "model": "状態と行動から次の状態と報酬を返す遷移関数",
    "request": "根の状態・候補集合・深さ",
    "budget": "model 呼び出しの上限・seed・version",
    "is_cancelled": "取消の確認関数。空なら取消を行わない"
  },
  "戻り値": { "outcome": "完了した候補の値・着手・停止理由・trace" },
  "副作用": { "model": "model を最大 budget.max_model_calls 回まで呼ぶ" },
  "エラー": {
    "std::invalid_argument": "plan_lookahead の検査に加え、version が空または空白だけ",
    "std::runtime_error": "model の出力や計算結果が非有限になった"
  },
  "補足": [
    "深さ 0 は model を呼ばないため、取消が無ければ予算が 0 でも kCompleted になる",
    "同じ入力と同じ取消の応答に対して同じ結果を返す（乱数を使わない）"
  ]
}
*/
PlanningOutcome plan_within_budget(const TransitionFn& model, const PlanningRequest& request,
                                   const PlanningBudget& budget, const CancelFn& is_cancelled) {
    validate_request(model, request);
    validate_budget(budget);

    Planner planner(model, request.candidates, &budget, is_cancelled);
    PlanningOutcome outcome;
    outcome.seed = budget.seed;
    outcome.version = budget.version;
    try {
        for (std::uint32_t action : request.candidates) {
            // 深さ 0 では model を呼ばないため、根候補ごとに取消だけ確かめる
            planner.check_stop();
            const double value =
                request.depth == 0 ? 0.0 : planner.action_value(request.root_state, action, request.depth);
            if (!std::isfinite(value)) {
                throw std::runtime_error("planning produced a non-finite value");
            }
            outcome.values.push_back(ActionValue{action, value});
        }
    } catch (const SearchStopped& stopped) {
        // 途中で止まった根候補は捨て、完了したものだけを結果に残す
        outcome.stop_reason = stopped.reason;
    }
    outcome.model_calls = planner.model_calls();
    if (!outcome.values.empty()) {
        outcome.has_choice = true;
        outcome.chosen = outcome.values[select_best_index(outcome.values)];
    }
    return outcome;
}

} // namespace kadoka::world_model
