#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/muzero/model.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::shogi::muzero {

/*
{
  "責務": { "SearchConfig": "planning の設定" },
  "フィールド": {
    "simulations": "1手の展開回数。仮の値は Preset の軽量 config（#221）",
    "max_children": "潜在木の内部節点で方策上位から残す行動数。仮の値（#221）",
    "c_puct": "探索項の係数。仮の値（#221）"
  }
}
*/
struct SearchConfig {
    std::uint64_t simulations{50}; // 仮の値 #221
    std::size_t max_children{32};  // 仮の値 #221
    double c_puct{1.25};           // 仮の値 #221
};

/*
{
  "責務": { "SearchOutcome": "探索結果と計算量の内訳" },
  "フィールド": {
    "moves": "根の合法手",
    "visits": "moves と同じ順の訪問回数",
    "best": "選んだ手の添字",
    "value": "根の手番から見た平均価値",
    "simulations": "実行した展開回数",
    "rule_calls": "根より下の木で呼んだルール処理の回数（潜在探索は常に 0）"
  }
}
*/
struct SearchOutcome {
    std::vector<Move> moves;
    std::vector<std::uint64_t> visits;
    std::size_t best{0};
    double value{0.0};
    std::uint64_t simulations{0};
    std::uint64_t rule_calls{0};
};

/*
{
  "責務": { "PlanningEngine": "Raw Model と探索を Core の Engine に接続する（Full Engine の接続点）" },
  "処理": [
    "dynamics があれば潜在探索: 根は実際の合法手、内部は dynamics が予測した状態と全行動の方策上位",
    "dynamics が無ければ既知ルール探索: 同じ representation と prediction を実局面に適用する比較基準"
  ],
  "補足": ["潜在探索の内部節点は終局と千日手を知らない。打ち歩詰めなどの反則も根の合法手だけで除く"]
}
*/
class PlanningEngine final : public Engine {
  public:
    /*
    {
      "責務": { "PlanningEngine": "使うモデル部分と設定を受け取る" },
      "引数": {
        "representation": "観測の符号化",
        "dynamics": "nullptr なら既知ルール探索",
        "prediction": "方策と価値",
        "config": "探索設定"
      },
      "エラー": { "std::invalid_argument": "representation か prediction が無い、または simulations か max_children が 0" }
    }
    */
    PlanningEngine(std::shared_ptr<const RepresentationModel> representation,
                   std::shared_ptr<const DynamicsModel> dynamics, std::shared_ptr<const PredictionModel> prediction,
                   SearchConfig config = {});

    [[nodiscard]] std::string name() const override;
    using Engine::search;

    /*
    {
      "責務": { "search": "Engine の探索。node_limit は展開回数、time_limit は時間上限。depth_limit は使わない" },
      "引数": { "position": "局面", "limits": "制限" },
      "戻り値": { "result": "合法手が無ければ Resign。score_cp は価値の1000倍（仮の換算 #221）" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "plan": "根の訪問回数まで返す探索本体（学習の方策目標にも使う）" },
      "引数": { "position": "局面", "limits": "制限" },
      "戻り値": { "outcome": "合法手が無ければ moves は空" }
    }
    */
    [[nodiscard]] SearchOutcome plan(const Position& position, const SearchLimits& limits) const;

  private:
    std::shared_ptr<const RepresentationModel> representation_;
    std::shared_ptr<const DynamicsModel> dynamics_;
    std::shared_ptr<const PredictionModel> prediction_;
    SearchConfig config_;
};

/*
{
  "責務": { "SideStats": "比較対局の片側の勝ち数と計算量" },
  "フィールド": { "wins": "勝ち数", "moves": "指した手数", "nodes": "探索 nodes の合計", "elapsed": "思考時間の合計" }
}
*/
struct SideStats {
    std::uint32_t wins{0};
    std::uint64_t moves{0};
    std::uint64_t nodes{0};
    std::chrono::nanoseconds elapsed{0};
};

/*
{
  "責務": { "MatchReport": "2エンジンの比較対局の集計" },
  "フィールド": { "first": "1つ目の側", "second": "2つ目の側", "draws": "引分（手数上限を含む）" }
}
*/
struct MatchReport {
    SideStats first;
    SideStats second;
    std::uint32_t draws{0};
};

/*
{
  "責務": { "play_match": "任意の Engine 2つを先後交互に対局させ、強さと計算効率を集計する" },
  "処理": [
    "2局ごとに同じランダム開始手順を使い、先後を入れ替える",
    "終局と千日手は Core の判定を使い、手数上限は引分"
  ],
  "引数": {
    "first": "1つ目", "second": "2つ目", "games": "局数", "opening_plies": "ランダム開始手数",
    "max_ply": "手数上限", "seed": "開始手順の種", "limits": "各手の制限"
  },
  "戻り値": { "report": "集計" },
  "エラー": { "std::runtime_error": "Engine が合法でない手を返した" }
}
*/
[[nodiscard]] MatchReport play_match(Engine& first, Engine& second, std::uint32_t games, std::uint32_t opening_plies,
                                     std::uint32_t max_ply, std::uint64_t seed, const SearchLimits& limits);

/*
{
  "責務": { "self_play_samples": "既知ルール探索の自己対局1局を学習標本にする" },
  "処理": ["訪問回数の割合で手を選ぶ", "各局面を開始点に unroll_steps 段の標本を作る", "方策目標は訪問割合、価値目標は対局結果"],
  "引数": { "actor": "着手するエンジン", "unroll_steps": "展開段数", "max_ply": "手数上限", "seed": "着手の種" },
  "戻り値": { "samples": "局面ごとの標本" }
}
*/
[[nodiscard]] std::vector<TrainingSample> self_play_samples(const PlanningEngine& actor, std::size_t unroll_steps,
                                                            std::uint32_t max_ply, std::uint64_t seed);

} // namespace kadoka::shogi::muzero
