#pragma once

/*
技能判定の計測（Issue #335 の Metrics 節）を提供する。
要約: 技能別の成功・失敗・致命・ファンブルの件数と率、1 手あたりの判定数、
同一局面を複数 seed で回したときの思考経路・指し手の分布のエントロピーを、
盤面に依存しない形で集計する。失敗の種類（FailureKind）の語彙も定義する。
失敗の種類を対局結果から自動で判定する規則は対局評価に依存するため、ここでは扱わない。
*/

#include "kadoka/skill_check/skill_check.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::skill_check {

/*
{
  "責務": { "FailureKind": "探索者の失敗の種類（Issue #335 の Failure taxonomy）を表す。語彙のみを定義し、検出は対局評価に依存する（未実装）" },
  "補足": [
    "検出規則は対局評価（#335 の対局結果の集計）が決めるまで実装しない",
    "名前は failure_kind_name で Issue の表記（BAD_LUCK_STREAK など）へ変換する"
  ]
}
*/
enum class FailureKind : std::uint8_t {
    BadLuckStreak,
    SkillMisallocation,
    CriticalWaste,
    FumbleCatastrophe,
    ToolDenialCollapse,
    Overrolling,
    CheckSpam,
    LuckDominatesSkill,
    SkillGrowthStagnation,
    WrongCreditAssignment,
    DifficultyMisestimation,
    ComputeSpikeCritical,
    TimeManagementCheckFailure,
    CharacterBuildOverfit,
};

/*
{
  "責務": { "failure_kind_name": "失敗の種類を Issue の表記（大文字の英語）へ変換する" },
  "引数": { "kind": "失敗の種類" },
  "戻り値": { "name": "BAD_LUCK_STREAK などの名前。定義外の値は空文字列" }
}
*/
std::string_view failure_kind_name(FailureKind kind) noexcept;

/*
{
  "責務": { "SkillOutcomeCounts": "1 つの技能について、判定区分ごとの件数を保持し、率を求める" },
  "フィールド": {
    "success": "Success の件数",
    "failure": "Failure の件数",
    "critical": "Critical の件数",
    "fumble": "Fumble の件数"
  },
  "補足": [
    "成功率は Success と Critical を成功として数える（CheckResult::succeeded と同じ）",
    "件数が 0 の率は値を作らず std::nullopt を返す（0 と区別するため）"
  ]
}
*/
struct SkillOutcomeCounts {
    std::uint64_t success = 0;
    std::uint64_t failure = 0;
    std::uint64_t critical = 0;
    std::uint64_t fumble = 0;

    /*
    {
      "責務": { "total": "4 区分の合計件数を返す" },
      "戻り値": { "total": "判定の総数" }
    }
    */
    [[nodiscard]] std::uint64_t total() const noexcept;

    /*
    {
      "責務": { "succeeded_rate": "成功（Success と Critical）の割合を返す" },
      "戻り値": { "rate": "0 以上 1 以下の割合。判定が 0 件なら std::nullopt" }
    }
    */
    [[nodiscard]] std::optional<double> succeeded_rate() const noexcept;

    /*
    {
      "責務": { "critical_rate": "Critical の割合を返す" },
      "戻り値": { "rate": "0 以上 1 以下の割合。判定が 0 件なら std::nullopt" }
    }
    */
    [[nodiscard]] std::optional<double> critical_rate() const noexcept;

    /*
    {
      "責務": { "fumble_rate": "Fumble の割合を返す" },
      "戻り値": { "rate": "0 以上 1 以下の割合。判定が 0 件なら std::nullopt" }
    }
    */
    [[nodiscard]] std::optional<double> fumble_rate() const noexcept;

    /*
    {
      "責務": { "add": "判定区分を 1 件計上する" },
      "引数": { "outcome": "計上する判定区分" }
    }
    */
    void add(CheckOutcome outcome) noexcept;
};

/*
{
  "責務": { "SkillCheckMetrics": "判定と手を集計し、技能別の率と 1 手あたりの判定数を求める" },
  "補足": [
    "record_check は技能別の件数だけを増やす",
    "record_move は 1 手で行った判定数を記録し、1 手あたりの判定数の分母にする",
    "同じ探索器の結果を集計するため、1 個体の計測に使う"
  ]
}
*/
class SkillCheckMetrics {
  public:
    /*
    {
      "責務": { "record_check": "1 回の判定を、その技能の区分別件数へ計上する" },
      "引数": { "result": "判定の記録" },
      "副作用": { "内部": "技能別の件数を 1 増やす" }
    }
    */
    void record_check(const CheckResult& result);

    /*
    {
      "責務": { "record_move": "1 手で行った判定数を記録する" },
      "引数": { "check_count": "その手で行った判定の数" },
      "副作用": { "内部": "手の数を 1 増やし、判定の総数に check_count を加える" }
    }
    */
    void record_move(std::uint64_t check_count) noexcept;

    /*
    {
      "責務": { "counts_for": "指定した技能の区分別件数を返す" },
      "引数": { "skill": "技能 id" },
      "戻り値": { "counts": "件数。一度も判定されていない技能なら std::nullopt" }
    }
    */
    [[nodiscard]] std::optional<SkillOutcomeCounts> counts_for(const std::string& skill) const;

    /*
    {
      "責務": { "per_skill": "技能ごとの区分別件数の表を返す" },
      "戻り値": { "table": "技能 id をキーにした件数の表（キー順）" }
    }
    */
    [[nodiscard]] const std::map<std::string, SkillOutcomeCounts>& per_skill() const noexcept;

    /*
    {
      "責務": { "checks_per_move": "1 手あたりの判定数の平均を返す" },
      "戻り値": { "average": "判定の総数を手の数で割った値。手が 0 件なら std::nullopt" }
    }
    */
    [[nodiscard]] std::optional<double> checks_per_move() const noexcept;

    /*
    {
      "責務": { "moves": "記録した手の数を返す" },
      "戻り値": { "count": "record_move の呼び出し回数" }
    }
    */
    [[nodiscard]] std::uint64_t moves() const noexcept;

  private:
    std::map<std::string, SkillOutcomeCounts> per_skill_;
    std::uint64_t moves_ = 0;
    std::uint64_t checks_ = 0;
};

/*
{
  "責務": { "LabelDistribution": "同一局面を複数 seed で回したときの、ラベル（思考経路や指し手）の出現件数を保持し、エントロピーを求める" },
  "補足": [
    "思考経路の分布は format_thought_path の文字列をラベルにする",
    "指し手の分布は呼び出し側が手を表す文字列をラベルにする（本クラスは手の意味を解釈しない）",
    "エントロピーは自然対数（nats）で表す"
  ]
}
*/
class LabelDistribution {
  public:
    /*
    {
      "責務": { "add": "ラベルの出現を 1 件計上する" },
      "引数": { "label": "計上するラベル" },
      "副作用": { "内部": "件数を 1 増やす" }
    }
    */
    void add(const std::string& label);

    /*
    {
      "責務": { "total": "計上した出現件数の合計を返す" },
      "戻り値": { "count": "出現件数の合計" }
    }
    */
    [[nodiscard]] std::uint64_t total() const noexcept;

    /*
    {
      "責務": { "distinct": "出現したラベルの種類数を返す" },
      "戻り値": { "count": "異なるラベルの数" }
    }
    */
    [[nodiscard]] std::size_t distinct() const noexcept;

    /*
    {
      "責務": { "entropy_nats": "出現割合から Shannon エントロピー（自然対数）を求める" },
      "処理": ["各ラベルの割合 p について -p ln p を合計する", "出現が 1 種類なら 0 になる"],
      "戻り値": { "entropy": "エントロピー（nats）。出現件数が 0 なら std::nullopt" }
    }
    */
    [[nodiscard]] std::optional<double> entropy_nats() const;

    /*
    {
      "責務": { "counts": "ラベルごとの出現件数の表を返す" },
      "戻り値": { "table": "ラベルをキーにした件数の表（キー順）" }
    }
    */
    [[nodiscard]] const std::map<std::string, std::uint64_t>& counts() const noexcept;

  private:
    std::map<std::string, std::uint64_t> counts_;
    std::uint64_t total_ = 0;
};

/*
{
  "責務": { "SeedSpread": "同一条件を複数 seed で回したときの得点の散らばりを保持する（Luck vs Skill の計測）" },
  "フィールド": {
    "count": "得点の件数",
    "mean": "平均。件数が 0 なら std::nullopt",
    "variance": "標本分散（件数 - 1 で割る）。件数が 2 未満なら std::nullopt"
  },
  "補足": [
    "得点は呼び出し側が決める（対局なら game_score_for_black の 1・0.5・0）",
    "計算量（compute）の散らばりにも同じ型を使える"
  ]
}
*/
struct SeedSpread {
    std::size_t count = 0;
    std::optional<double> mean;
    std::optional<double> variance;
};

/*
{
  "責務": { "summarize_seed_scores": "複数 seed の得点から件数・平均・標本分散を求める" },
  "処理": ["件数と合計から平均を求める", "平均からの二乗偏差の和を件数 - 1 で割って標本分散にする"],
  "引数": { "scores": "seed ごとの得点（有限値）" },
  "戻り値": { "spread": "件数・平均・標本分散" },
  "補足": ["空の入力は件数 0 で、平均と分散は std::nullopt になる"]
}
*/
[[nodiscard]] SeedSpread summarize_seed_scores(const std::vector<double>& scores);

/*
{
  "責務": { "game_score_for_black": "対局結果名を先手側の得点（先手勝ち 1、引き分け 0.5、後手勝ち 0）へ変換する" },
  "引数": { "result": "対局結果名（black_win・white_win・draw）" },
  "戻り値": { "score": "先手側の得点" },
  "エラー": { "std::invalid_argument": "定義外の結果名" }
}
*/
[[nodiscard]] double game_score_for_black(std::string_view result);

/*
{
  "責務": { "upset_rate": "番狂わせ（下位側の勝ち）の割合を求める" },
  "引数": {
    "upsets": "下位側が勝った対局数",
    "decided_games": "勝敗が付いた対局数（引き分けは含めない）"
  },
  "戻り値": { "rate": "割合。勝敗が付いた対局が 0 件なら std::nullopt" },
  "補足": ["どちらが下位かの判定（レーティング等）は呼び出し側が決める"]
}
*/
[[nodiscard]] std::optional<double> upset_rate(std::uint64_t upsets, std::uint64_t decided_games) noexcept;

/*
{
  "責務": { "CatastrophicRule": "大敗（破滅的敗北）の判定規則を保持する" },
  "フィールド": {
    "deficit_threshold": "敗者の駒価値差（歩 = 1 換算）の閾値。この値以上の負けを大敗とする。仮の値（#335。対局評価で実測後に定義し直す）"
  },
  "補足": [
    "駒価値差は呼び出し側が盤面から求める（盤面特徴量 #217 に依存するため、ここでは数値だけを受け取る）",
    "既定値 8.0 は角 1 枚分の目安（#335）。手数や評価値を基準にしない理由は設計書の「大敗の判定」を参照"
  ]
}
*/
struct CatastrophicRule {
    double deficit_threshold{8.0};
};

/*
{
  "責務": { "is_catastrophic_loss": "1 局の負けが大敗かを、敗者の駒価値差から判定する" },
  "処理": ["駒価値差が閾値以上なら大敗とする"],
  "引数": {
    "loser_material_deficit": "敗者の駒価値差（歩 = 1 換算、0 以上の有限値）",
    "rule": "大敗の判定規則"
  },
  "戻り値": { "catastrophic": "大敗なら true" },
  "エラー": { "std::invalid_argument": "駒価値差が負または有限でない" }
}
*/
[[nodiscard]] bool is_catastrophic_loss(double loser_material_deficit, const CatastrophicRule& rule);

/*
{
  "責務": { "catastrophic_loss_rate": "負けのうち大敗だった割合を求める" },
  "引数": {
    "catastrophic_losses": "大敗の対局数",
    "losses": "負けの対局数"
  },
  "戻り値": { "rate": "割合。負けの対局が 0 件なら std::nullopt" },
  "補足": ["大敗の判定は is_catastrophic_loss が行う。ここは件数の割合だけを求める"]
}
*/
[[nodiscard]] std::optional<double> catastrophic_loss_rate(std::uint64_t catastrophic_losses,
                                                           std::uint64_t losses) noexcept;

} /* namespace kadoka::shogi::skill_check */
