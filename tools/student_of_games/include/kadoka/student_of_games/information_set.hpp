#pragma once

/*
{
  "責務": { "information_set": "完全情報と不完全情報を同じ式で扱うための、隠れた状態の信念・信念による期待値・行動選択の純粋部品を提供する（Student of Games 型の入口。#219）" },
  "処理": ["信念を隠れた状態の有限な確率分布として表す", "観測の尤度で信念を Bayes 更新する", "行動ごとの評価を信念で期待値にまとめる", "最も良い行動を選ぶ"],
  "補足": ["依存: 標準ライブラリのみ", "Core局面・学習器・self-play への接続は含まない（ActionValueSource の実装として後続で作る）"]
}
*/

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::student_of_games {

/*
{
  "責務": { "Belief": "隠れた状態（相手の手札など）の有限な確率分布（信念）を保持し、観測による Bayes 更新と期待値の計算を行う" },
  "フィールド": { "probabilities_": "隠れた状態ごとの確率。非負で合計は1" },
  "処理": ["重みを検証して合計1へ正規化する", "観測の尤度を掛けて合計1へ正規化する（Bayes更新）", "隠れた状態ごとの値の期待値を求める"],
  "補足": ["隠れた状態が1つだけの点質量の信念は、完全情報の局面と同じ値を返す（退化ケース）"]
}
*/
class Belief {
  public:
    /*
    {
      "責務": { "Belief": "重みから信念を作り、合計1へ正規化する" },
      "処理": ["重みが空でなく、全て有限で非負かを検証する", "合計が正かを検証する", "合計で割って確率にする"],
      "引数": { "weights": "隠れた状態ごとの非負の重み" },
      "エラー": { "invalid_argument": "空、非有限、負の重み、または合計が0の場合" }
    }
    */
    explicit Belief(std::vector<double> weights);

    /*
    {
      "責務": { "uniform": "隠れた状態が count 個あり、どれも同じ確率の信念を作る" },
      "処理": ["count が0でないかを検証する", "1/count の確率を並べる"],
      "引数": { "count": "隠れた状態の数（1以上）" },
      "戻り値": { "belief": "一様分布の信念" },
      "エラー": { "invalid_argument": "count が0の場合" }
    }
    */
    [[nodiscard]] static Belief uniform(std::size_t count);

    /*
    {
      "責務": { "point": "隠れた状態が1つに確定している信念（点質量）を作る。完全情報の局面に対応する" },
      "処理": ["index が count の範囲内かを検証する", "index の確率を1、それ以外を0にする"],
      "引数": { "count": "隠れた状態の数（1以上）", "index": "確定している隠れた状態の添字" },
      "戻り値": { "belief": "点質量の信念" },
      "エラー": { "invalid_argument": "count が0、または index が範囲外の場合" }
    }
    */
    [[nodiscard]] static Belief point(std::size_t count, std::size_t index);

    /*
    {
      "責務": { "size": "隠れた状態の数を返す" },
      "戻り値": { "count": "隠れた状態の数" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

    /*
    {
      "責務": { "probabilities": "隠れた状態ごとの確率を返す" },
      "戻り値": { "probabilities": "添字順の確率（合計1）" },
      "副作用": {},
      "エラー": {}
    }
    */
    [[nodiscard]] std::span<const double> probabilities() const noexcept;

    /*
    {
      "責務": { "update": "観測の尤度（隠れた状態ごとの P(観測 | 状態)）で信念を Bayes 更新する" },
      "処理": ["尤度の個数と有限・非負を検証する", "確率に尤度を掛ける", "合計が正かを検証する", "合計で正規化する"],
      "引数": { "likelihoods": "隠れた状態ごとの観測の尤度（非負・有限）" },
      "副作用": { "probabilities_": "更新後の確率に置き換える" },
      "エラー": { "invalid_argument": "個数が違う、非有限・負の尤度、または観測の起こる確率が0の場合（矛盾する観測）" }
    }
    */
    void update(std::span<const double> likelihoods);

    /*
    {
      "責務": { "expectation": "隠れた状態ごとの値を信念で重み付けした期待値を返す" },
      "処理": ["値の個数と有限性を検証する", "確率と値の積の和を求める"],
      "引数": { "values": "隠れた状態ごとの値（有限）" },
      "戻り値": { "value": "期待値" },
      "副作用": {},
      "エラー": { "invalid_argument": "個数が違う、または非有限の値がある場合" }
    }
    */
    [[nodiscard]] double expectation(std::span<const double> values) const;

  private:
    // 隠れた状態ごとの確率（非負・合計1）
    std::vector<double> probabilities_;
};

/*
{
  "責務": { "ActionValueSource": "信念から行動ごと・隠れた状態ごとの評価を返す交換可能な口。Core局面・学習器・self-play に接続する実装は後続で作る" },
  "処理": ["信念を受け取る", "行動ごとに隠れた状態別の評価の表を返す"],
  "補足": ["この口だけでは試験対象の実装が無い（依存: Core局面・学習器・self-play が main に無いため、接続先は未実装）", "テストでは固定値を返す偽の実装で結線を確かめる"]
}
*/
class ActionValueSource {
  public:
    /*
    {
      "責務": { "~ActionValueSource": "派生クラスを基底ポインタ経由で安全に破棄する" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    virtual ~ActionValueSource() = default;

    /*
    {
      "責務": { "evaluate": "信念のもとで行動ごとの、隠れた状態別の評価（手番側から見て高いほど良い）を返す" },
      "処理": ["実装ごとに探索・学習器で評価を求める"],
      "引数": { "belief": "現在の信念" },
      "戻り値": { "rows": "行動ごとの評価の表。各行は belief.size() 個の有限値" },
      "副作用": "実装ごとに異なる（探索木や学習器の状態を変えてよい）",
      "エラー": { "invalid_argument": "実装が行数や列数の合わない表を返した場合は呼び出し側が検出する" }
    }
    */
    [[nodiscard]] virtual std::vector<std::vector<double>> evaluate(const Belief& belief) const = 0;
};

/*
{
  "責務": { "action_values": "行動ごとの隠れた状態別の評価を信念で期待値にまとめる" },
  "処理": ["各行の個数が信念の大きさと一致するかを検証する", "行ごとに信念の期待値を求める"],
  "引数": { "belief": "信念", "values_per_action": "行動ごとの、隠れた状態別の評価の表" },
  "戻り値": { "values": "行動ごとの期待値。行動が無ければ空" },
  "副作用": {},
  "エラー": { "invalid_argument": "行の個数が合わない、または非有限の評価がある場合" }
}
*/
std::vector<double> action_values(const Belief& belief, std::span<const std::span<const double>> values_per_action);

/*
{
  "責務": { "select_best_action": "行動ごとの値のうち最も大きい行動の添字を返す" },
  "処理": ["値が有限かを検証する", "最大の添字を求める（同点は先の添字）"],
  "引数": { "values": "行動ごとの値" },
  "戻り値": { "index": "選んだ行動の添字。行動が無ければ nullopt" },
  "副作用": {},
  "エラー": { "invalid_argument": "非有限の値がある場合" }
}
*/
std::optional<std::size_t> select_best_action(std::span<const double> values);

/*
{
  "責務": { "regret_matching_strategy": "行動ごとの累積後悔から次の方策（行動確率）を求める。正の後悔に比例し、正の後悔が無ければ一様にする（regret matching の1手分の写像）" },
  "処理": ["後悔が全て有限かを検証する", "正の後悔だけを取り出して合計する", "合計で割って確率にする", "合計が0なら行動数で一様に割る"],
  "引数": { "regrets": "行動ごとの累積後悔（有限）" },
  "戻り値": { "strategy": "行動ごとの確率（合計1）。行動が無ければ空" },
  "副作用": {},
  "補足": ["乱数を使わない純粋な計算である。反復による後悔の更新と均衡計算は含まない（後続）"],
  "エラー": { "invalid_argument": "非有限の後悔がある場合、または正の後悔の合計が有限でない（オーバーフロー）場合" }
}
*/
std::vector<double> regret_matching_strategy(std::span<const double> regrets);

/*
{
  "責務": { "choose_action": "ActionValueSource に信念を渡し、信念のもとで最も良い行動の添字を返す" },
  "処理": ["source.evaluate で表を得る", "表の形を検証する", "action_values で期待値にまとめる", "select_best_action で選ぶ"],
  "引数": { "source": "行動評価の供給元", "belief": "現在の信念" },
  "戻り値": { "index": "選んだ行動の添字。行動が無ければ nullopt" },
  "副作用": "source.evaluate の副作用をそのまま含む",
  "エラー": { "invalid_argument": "表の形が合わない、または非有限の評価がある場合" }
}
*/
std::optional<std::size_t> choose_action(const ActionValueSource& source, const Belief& belief);

} // namespace kadoka::student_of_games
