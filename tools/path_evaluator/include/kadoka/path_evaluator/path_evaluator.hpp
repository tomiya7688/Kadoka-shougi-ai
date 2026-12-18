#pragma once

/*
{
  "責務": { "path_evaluator": "湯のみコウモリの最小評価器: 現在局面と経路履歴から候補手を順位づける（#57）" },
  "依存": ["kadoka_shogi_ai_package（PathHistory）", "kadoka_shogi_trainer_v1（学習済み統計）", "kadoka_shogi_core（合法手判定）"]
}
*/

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::path_evaluator {

/*
{
  "責務": { "ChoiceStatistics": "1つの局面（経路）に対する候補手の選択記録を保持する" },
  "フィールド": {
    "count": "その局面で取り込まれた件数（1以上）",
    "chosen_counts": "手ごとに選ばれた件数（USI昇順）"
  }
}
*/
struct ChoiceStatistics {
    std::uint64_t count{0};
    std::map<std::string, std::uint64_t> chosen_counts{};
};

/*
{
  "責務": { "RankedCandidate": "候補手と、その評価値を組にする" },
  "フィールド": {
    "move_usi": "候補手のUSI表記",
    "score": "有限の評価値（大きいほど良い）"
  }
}
*/
struct RankedCandidate {
    std::string move_usi{};
    double score{0.0};
};

/*
{
  "責務": { "EvaluationResult": "評価の結果（順位と、どの情報源で評価したか）を保持する" },
  "フィールド": {
    "ranked": "評価値の降順に並べた候補（同点は入力の並び順）",
    "source": "使った情報源の名前（情報源が無ければ \"empty\"）"
  }
}
*/
struct EvaluationResult {
    std::vector<RankedCandidate> ranked{};
    std::string source{};
};

/*
{
  "責務": { "PathFeatureSource": "経路履歴から候補手の選択記録を引く情報源の共通インターフェース（履歴特徴の差し込み口）" },
  "処理": ["情報源の名前を返す", "経路履歴に対応する選択記録があれば返す"]
}
*/
class PathFeatureSource {
  public:
    /*
    {
      "責務": { "~PathFeatureSource": "派生情報源を基底ポインタ経由で安全に破棄する" },
      "副作用": { "なし": "" }
    }
    */
    virtual ~PathFeatureSource() = default;

    /*
    {
      "責務": { "name": "情報源の表示名を返す（評価結果の source に使う）" },
      "引数": {},
      "戻り値": { "name": "情報源の名前" }
    }
    */
    [[nodiscard]] virtual std::string name() const = 0;

    /*
    {
      "責務": { "lookup": "経路履歴に対応する選択記録を引く" },
      "処理": ["履歴の現在局面と保持着手列から情報源のkeyを作る", "記録があり件数が1以上なら返す"],
      "引数": { "history": "現在局面と経路履歴" },
      "戻り値": { "choice": "記録があれば選択記録、無ければ nullopt" }
    }
    */
    [[nodiscard]] virtual std::optional<ChoiceStatistics>
    lookup(const kadoka::shogi::ai_package::PathHistory& history) const = 0;
};

/*
{
  "責務": { "TrainerModelSource": "学習器（TrainerV1）の統計を情報源として提供する" },
  "処理": ["学習器のkeyの作り方で履歴からkeyを作る", "統計の中から該当するkeyを探す"],
  "フィールド": { "trainer_": "統計を持つ学習器（keyの作り方は学習器の mode に従う）" }
}
*/
class TrainerModelSource final : public PathFeatureSource {
  public:
    /*
    {
      "責務": { "TrainerModelSource": "学習済みの学習器を情報源として包む" },
      "処理": ["学習器を所有する"],
      "引数": { "trainer": "情報源にする学習器（移動して所有する）" },
      "戻り値": { "source": "情報源" }
    }
    */
    explicit TrainerModelSource(kadoka::trainer_v1::TrainerV1 trainer);

    /*
    {
      "責務": { "name": "情報源の名前を返す" },
      "引数": {},
      "戻り値": { "name": "keyの作り方に応じた trainer_history または trainer_position" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "lookup": "履歴に対応する統計を学習器から引く" },
      "処理": ["現在局面と着手列から学習器と同じkeyを作る", "統計にあり件数が1以上なら選択記録を返す"],
      "引数": { "history": "現在局面と経路履歴" },
      "戻り値": { "choice": "統計があれば選択記録、無ければ nullopt" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] std::optional<ChoiceStatistics>
    lookup(const kadoka::shogi::ai_package::PathHistory& history) const override;

  private:
    kadoka::trainer_v1::TrainerV1 trainer_;
};

/*
{
  "責務": { "PathAwareEvaluator": "現在局面と経路履歴を入力に、合法な候補手を評価値の順に並べる" },
  "処理": [
    "候補手が合法かを確かめる",
    "情報源を順に引き、最初に記録が見つかった情報源で評価する",
    "記録が無ければ一様な評価値で並べる"
  ],
  "フィールド": {
    "sources_": "情報源の順（先頭ほど優先する）",
    "smoothing_": "平滑化の係数（有限かつ正）"
  }
}
*/
class PathAwareEvaluator {
  public:
    /*
    {
      "責務": { "PathAwareEvaluator": "情報源の順と平滑化の係数を指定して評価器を作る" },
      "処理": ["係数が有限かつ正か確かめる", "情報源の順を保持する"],
      "引数": {
        "sources": "情報源の順（空なら常に空モデルとして評価する）",
        "smoothing": "平滑化の係数（既定値は仮の値。実測後に定義する #57）"
      },
      "戻り値": { "evaluator": "評価器" },
      "エラー": { "std::invalid_argument": "係数が有限でない、または正でない場合。空の情報源を含む場合" }
    }
    */
    explicit PathAwareEvaluator(std::vector<std::unique_ptr<PathFeatureSource>> sources,
                                double smoothing = 1.0 /* 仮の値: 平滑化の係数。実測後に定義（#57） */);

    /*
    {
      "責務": { "evaluate": "経路履歴の現在局面に対する候補手を評価し、順位をつける" },
      "処理": [
        "候補が空でなく、重複が無く、現在局面で合法かを確かめる",
        "情報源を順に引く",
        "記録があれば平滑化した選択頻度 (c + s) / (n + s * k) を評価値にする",
        "記録が無ければ全候補を0とする",
        "評価値の降順に並べる（同点は入力順）"
      ],
      "引数": {
        "history": "現在局面と経路履歴",
        "candidates": "候補手のUSI表記（現在局面で合法な手）"
      },
      "戻り値": { "result": "順位づけした候補と使った情報源の名前" },
      "副作用": { "なし": "" },
      "エラー": { "std::invalid_argument": "候補が空文字・重複・非合法の場合、または現在局面SFENが不正な場合" },
      "補足": ["候補が空のときは ranked が空で source は \"empty\" になる", "n は記録の件数、c は候補の選択件数、k は候補数、s は平滑化の係数"]
    }
    */
    [[nodiscard]] EvaluationResult evaluate(const kadoka::shogi::ai_package::PathHistory& history,
                                            std::span<const std::string> candidates) const;

  private:
    std::vector<std::unique_ptr<PathFeatureSource>> sources_;
    double smoothing_;
};

} // namespace kadoka::path_evaluator
