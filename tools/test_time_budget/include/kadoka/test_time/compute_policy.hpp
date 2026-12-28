#pragma once

#include "kadoka/test_time/test_time_budget.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::test_time {

/*
{
  "責務": "次の計算の選び方（打ち切り、深く読む、候補を広げる）を表す",
  "フィールド": { "stop": "打ち切る", "deepen": "同じ候補を深く読む", "branch_expand": "候補を広げる" }
}
*/
enum class ComputeAction { stop, deepen, branch_expand };

/*
{
  "責務": "計算を続けるか決める時点の観測値を保持する",
  "フィールド": {
    "candidate_gap_cp": "最善候補と次点候補の評価値差（0以上）",
    "confidence": "現在の確信度（0から1）",
    "confidence_change": "直前の計算による確信度の変化（-1から1）",
    "difficulty": "局面の難しさ（0から1）",
    "remaining_units": "この局面でまだ使える量（node数または ms）",
    "spent_units": "この局面で使った量"
  }
}
*/
struct ComputeState {
    double candidate_gap_cp = 0.0;
    double confidence = 0.0;
    double confidence_change = 0.0;
    double difficulty = 0.5;
    std::uint64_t remaining_units = 0;
    std::uint64_t spent_units = 0;
};

/*
{
  "責務": "計算を1回足した結果の学習用の記録を保持する",
  "フィールド": {
    "state": "計算を足す前の観測値",
    "action": "足した計算（stop は指定できない）",
    "gain": "計算で減った損失（後悔値の減少量。悪化すれば負）"
  }
}
*/
struct ComputeSample {
    ComputeState state;
    ComputeAction action = ComputeAction::deepen;
    double gain = 0.0;
};

/*
{
  "責務": "追加の計算の期待価値を、行動ごとの線形回帰で学習して行動を選ぶ",
  "処理": [
    "fit で記録からリッジ回帰の重みを求める",
    "decide は 予測した価値 - 単価 * 使用量 が最大で正の行動を選び、無ければ stop を返す"
  ],
  "フィールド": {
    "weights_": "行動（deepen、branch_expand の順）ごとの重み",
    "trained_": "行動ごとに学習記録があったか"
  },
  "補足": ["記録の無い行動は選ばない"]
}
*/
class LearnedComputePolicy {
  public:
    static constexpr std::size_t feature_count = 7;
    using Weights = std::array<double, feature_count>;

    // { "責務": "記録から重みを学習する", "引数": { "samples": "学習記録", "ridge": "正の正則化係数" }, "戻り値": "学習済み方策", "エラー": "記録が空、値が不正、ridge が正でない場合は std::invalid_argument" }
    [[nodiscard]] static LearnedComputePolicy fit(const std::vector<ComputeSample>& samples, double ridge = 1e-3);

    // { "責務": "行動の価値を予測する", "引数": { "state": "観測値", "action": "stop 以外の行動" }, "戻り値": "予測した損失の減少量。stop と未学習の行動は 0", "エラー": "観測値が不正なら std::invalid_argument" }
    [[nodiscard]] double predict_gain(const ComputeState& state, ComputeAction action) const;

    /*
    {
      "責務": "観測値から次の行動を選ぶ",
      "処理": ["使える量を超える行動と未学習の行動を除き、純価値が最大で正の行動を返す。同点は deepen を優先する"],
      "引数": {
        "state": "観測値",
        "deepen_units": "deepen の使用量",
        "expand_units": "branch_expand の使用量",
        "unit_price": "使用量1単位の価値への換算（0以上）"
      },
      "戻り値": "選んだ行動",
      "エラー": "観測値や単価が不正なら std::invalid_argument"
    }
    */
    [[nodiscard]] ComputeAction decide(const ComputeState& state, std::uint64_t deepen_units,
                                       std::uint64_t expand_units, double unit_price) const;

    // { "責務": "学習結果を版付きの文字列にする", "戻り値": "parse で読める文字列" }
    [[nodiscard]] std::string serialize() const;

    // { "責務": "serialize の文字列から方策を復元する", "引数": { "text": "保存した文字列" }, "戻り値": "方策", "エラー": "版や形式が不正なら std::invalid_argument" }
    [[nodiscard]] static LearnedComputePolicy parse(std::string_view text);

  private:
    std::array<Weights, 2> weights_{};
    std::array<bool, 2> trained_{};
};

/*
{
  "責務": "1局面の逐次計算を表す接続口。実探索への接続は利用側が実装する（#213、#242）",
  "処理": ["observe で観測し、cost を確かめて apply で計算を足す", "regret は評価専用で方策へ渡さない"]
}
*/
class ComputeEnvironment {
  public:
    // { "責務": "派生クラスを基底経由で解放できるようにする" }
    virtual ~ComputeEnvironment() = default;
    // { "責務": "現在状態を複製する", "戻り値": "独立した複製" }
    [[nodiscard]] virtual std::unique_ptr<ComputeEnvironment> clone() const = 0;
    // { "責務": "観測値を返す", "戻り値": "remaining_units と spent_units は呼び出し側が上書きする" }
    [[nodiscard]] virtual ComputeState observe() const = 0;
    // { "責務": "行動の使用量を返す", "引数": { "action": "stop 以外の行動" }, "戻り値": "正の使用量。実行できなければ std::nullopt" }
    [[nodiscard]] virtual std::optional<std::uint64_t> cost(ComputeAction action) const = 0;
    // { "責務": "行動の計算を1回実行する", "引数": { "action": "cost が値を返す行動" } }
    virtual void apply(ComputeAction action) = 0;
    // { "責務": "現在の選択手の損失を返す（評価用の正解との差）", "戻り値": "0以上の損失" }
    [[nodiscard]] virtual double regret() const = 0;
};

using EnvironmentSet = std::vector<std::unique_ptr<ComputeEnvironment>>;

/*
{
  "責務": "環境を複製して各行動を試し、学習記録を集める",
  "処理": ["各時点で実行できる行動を記録し、損失の減少が最大の行動で先へ進む。元の環境は変更しない"],
  "引数": { "environments": "学習用の局面", "units_per_position": "1局面で使える量" },
  "戻り値": "学習記録",
  "エラー": "null の環境や使用量 0 は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<ComputeSample> collect_samples(const EnvironmentSet& environments,
                                                         std::uint64_t units_per_position);

/*
{
  "責務": "1回の評価の集計を保持する",
  "フィールド": {
    "mean_regret": "局面あたりの平均損失",
    "total_units": "使った量の合計",
    "easy_units": "開始時に易しい局面で使った量の合計",
    "easy_positions": "易しい局面の数"
  }
}
*/
struct RunSummary {
    double mean_regret = 0.0;
    std::uint64_t total_units = 0;
    std::uint64_t easy_units = 0;
    std::size_t easy_positions = 0;
};

/*
{
  "責務": "固定配分を評価する",
  "処理": ["各局面で予算の範囲内の deepen を繰り返す"],
  "引数": { "environments": "評価局面", "units_per_position": "1局面の固定量", "easy_threshold": "易しいとみなす難しさの上限（仮の値 0.5、#242）" },
  "戻り値": "集計",
  "エラー": "局面が空、null、使用量 0 は std::invalid_argument"
}
*/
[[nodiscard]] RunSummary run_fixed(const EnvironmentSet& environments, std::uint64_t units_per_position,
                                   double easy_threshold = 0.5);

/*
{
  "責務": "学習した方策を、固定配分と同じ合計予算で評価する",
  "処理": [
    "合計予算は 局面数 * units_per_position とする",
    "各局面の上限は 残り予算 - 後続局面 * min_units と max_units の小さい方とする",
    "stop か実行不能になるまで行動を繰り返し、余りは後続局面へ回す"
  ],
  "引数": {
    "environments": "評価局面（入力順に処理する）",
    "units_per_position": "比較する固定配分の1局面の量",
    "policy": "学習した方策",
    "unit_price": "使用量1単位の価値への換算",
    "limits": "min_units と max_units を使う",
    "easy_threshold": "易しいとみなす難しさの上限（仮の値 0.5、#242）"
  },
  "戻り値": "集計",
  "エラー": "局面が空、null、または min_units が units_per_position を超える場合は std::invalid_argument"
}
*/
[[nodiscard]] RunSummary run_learned(const EnvironmentSet& environments, std::uint64_t units_per_position,
                                     const LearnedComputePolicy& policy, double unit_price, const BudgetPolicy& limits,
                                     double easy_threshold = 0.5);

/*
{
  "責務": "学習用局面で損失が最小の単価を候補から選ぶ",
  "処理": ["各候補を run_learned で評価し、平均損失、次に使用量が小さいものを選ぶ"],
  "引数": { "candidates": "単価の候補", "environments": "学習用局面", "units_per_position": "1局面の量", "policy": "方策", "limits": "配分規則" },
  "戻り値": "選んだ単価",
  "エラー": "候補が空、または run_learned が拒否する入力は std::invalid_argument"
}
*/
[[nodiscard]] double select_unit_price(const std::vector<double>& candidates, const EnvironmentSet& environments,
                                       std::uint64_t units_per_position, const LearnedComputePolicy& policy,
                                       const BudgetPolicy& limits);

/*
{
  "責務": "同一持ち時間の対局結果の判定を保持する",
  "フィールド": {
    "score": "学習配分側の得点率（引き分けは0.5）",
    "lower": "95%区間の下端",
    "upper": "95%区間の上端",
    "improved": "下端が0.5を超えるか"
  }
}
*/
struct MatchVerdict {
    double score = 0.0;
    double lower = 0.0;
    double upper = 0.0;
    bool improved = false;
};

/*
{
  "責務": "固定配分との対局結果から勝率が上がったか判定する",
  "処理": ["得点率の95%区間を Wilson の方法で求める。対局の実行は利用側が行う（#242）"],
  "引数": { "wins": "学習配分側の勝ち数", "draws": "引き分け数", "losses": "負け数" },
  "戻り値": "判定",
  "エラー": "対局数が 0 の場合は std::invalid_argument"
}
*/
[[nodiscard]] MatchVerdict judge_matches(std::uint64_t wins, std::uint64_t draws, std::uint64_t losses);

} // namespace kadoka::test_time
