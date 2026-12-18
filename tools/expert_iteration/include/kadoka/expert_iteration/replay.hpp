#pragma once

#include "kadoka/expert_iteration/sample.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": "出所ごとに古い順に上限まで保持する replay buffer。忘却を防ぐため、出所を偏らせずに取り出す",
  "処理": [
    "1: add で出所ごとの deque に追加し、上限を超えた古いものを捨てる",
    "2: sample_balanced で balanced_source_quota により出所ごとの件数を決める",
    "3: 出所ごとに seed から決まる順で件数分を取り出す"
  ],
  "フィールド": {
    "capacity_per_source": "出所ごとの上限件数（仮の値 #313）",
    "sources_": "出所名から保持サンプルへの対応（出所名の順に並ぶ）"
  }
}
*/
class ReplayBuffer {
  public:
    // {
    //   "責務": "出所ごとの上限を設定して空の buffer を作る",
    //   "引数": {"capacity_per_source": "出所ごとの上限件数（1以上）"},
    //   "戻り値": "なし"
    // }
    explicit ReplayBuffer(std::size_t capacity_per_source);

    // {
    //   "責務": "学習サンプルを出所の末尾へ追加し、上限を超えた古いものを捨てる",
    //   "処理": ["1: 出所の deque の末尾へ入れる", "2: 上限を超えたら先頭を捨てる"],
    //   "引数": {"source": "出所の種類", "example": "学習サンプル"},
    //   "戻り値": "なし"
    // }
    void add(const std::string& source, ExItSample example);

    // {
    //   "責務": "全出所の保持件数の合計を返す",
    //   "戻り値": "件数"
    // }
    std::size_t size() const;

    // {
    //   "責務": "指定の出所の保持件数を返す",
    //   "引数": {"source": "出所の種類"},
    //   "戻り値": "件数（無い出所は 0）"
    // }
    std::size_t size_of(const std::string& source) const;

    // {
    //   "責務": "出所の在庫に応じて均等に total 件を取り出す。同じ入力と seed なら同じ結果になる",
    //   "処理": [
    //     "1: 出所ごとの在庫を集め、balanced_source_quota で件数を決める",
    //     "2: 出所ごとに seed から Fisher-Yates で順序を作り、件数分を取る"
    //   ],
    //   "引数": {"total": "取り出す件数", "seed": "順序を決める種"},
    //   "戻り値": "取り出したサンプル"
    // }
    std::vector<ExItSample> sample_balanced(std::size_t total, std::uint64_t seed) const;

  private:
    std::size_t capacity_;
    std::map<std::string, std::deque<ExItSample>> sources_;
};

/*
{
  "責務": "AI Pool の対局の、自分の1手分の記録（局面の特徴量と指した着手番号）を保持する",
  "フィールド": {
    "position_key": "局面の識別子",
    "features": "Student の入力特徴量",
    "played_index": "自分が指した着手の方策上の番号"
  }
}
*/
struct PoolGameStep {
    std::string position_key;
    std::vector<float> features;
    std::uint32_t played_index = 0;
    // 駒割りから作った自分の側の価値（-1 から 1）。勝敗だけでは引き分けの局の価値が 0 になるため併用する（Issue #313）
    double material_value = 0.0;
};

// 価値目標の混合の重み: 目標 = 重み × 勝敗 + (1 − 重み) × 駒割りの価値。0.5 は勝敗と駒割りを同じに扱う（仮の値 #313）
inline constexpr double kOutcomeMixWeight = 0.5;

/*
{
  "責務": "AI Pool の対局1局の記録を保持する",
  "フィールド": {
    "opponent_id": "相手の個体ID",
    "league_id": "自己リーグID",
    "participant_id": "自分の個体ID",
    "result_for_own": "自分側視点の結果（1、0、-1）",
    "steps": "自分の各手"
  }
}
*/
struct PoolGame {
    std::string opponent_id;
    std::string league_id;
    std::string participant_id;
    double result_for_own = 0.0;
    std::vector<PoolGameStep> steps;
};

/*
{
  "責務": "AI Pool の対局から、自分の手ごとの学習サンプルを作る（他個体の棋譜は取り込まない）",
  "処理": [
    "1: 結果が -1 から 1 の範囲か確かめる",
    "2: 各手について、指した着手1つ（訪問数1）と結果を目標にしたサンプルを作る",
    "3: 教師は game_outcome（1手分の実績、深さ1、確信度1）として記録する"
  ],
  "引数": {"game": "対局記録"},
  "戻り値": "サンプルの列。範囲外の結果なら空"
}
*/
std::vector<ExItSample> ingest_pool_game(const PoolGame& game);

} // namespace kadoka::expert_iteration
