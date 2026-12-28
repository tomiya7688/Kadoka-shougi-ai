#pragma once

/*
{
  "責務": { "inaniwa_core": "Core の盤面・合法手・終局・反復の判定から稲庭の特徴量を作り、固定条件の着手決定・対局・Registry 登録を提供する（#347）" },
  "依存": ["kadoka_shogi_core", "kadoka_shogi_inaniwa", "kadoka_shogi_best_manifest", "kadoka_shogi_dataset_transformer"]
}
*/

#include "kadoka/inaniwa/inaniwa_lab.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::best {
class ParticipantRegistry;
}

namespace kadoka::inaniwa {

/*
{
  "責務": { "PositionAnalysis": "ある側から見た局面の稲庭特徴量を表す" },
  "フィールド": {
    "features": "適合度の入力", "waiting": "待機手の余力", "break_inputs": "打開責任の入力",
    "commitment": "相手の譲歩量の入力", "breach": "自陣に相手の駒があるか", "in_check": "王手を受けているか"
  }
}
*/
struct PositionAnalysis {
    InaniwaFeatures features{};
    WaitingMoves waiting{};
    BreakInputs break_inputs{};
    CommitmentFeatures commitment{};
    bool breach = false;
    bool in_check = false;
};

/*
{
  "責務": { "analyze_position": "盤面と合法手から稲庭側の特徴量を作る" },
  "処理": ["相手の手は手番を入れ替えた局面で数える。王手中は相手の手を数えず打開手段ありとして扱う"],
  "引数": { "position": "局面", "side": "稲庭側" },
  "戻り値": "PositionAnalysis"
}
*/
[[nodiscard]] PositionAnalysis analyze_position(const shogi::Position& position, shogi::Color side);

/*
{
  "責務": { "StopReason": "着手決定が止まった理由を表す" }
}
*/
enum class StopReason {
    Completed,
    Cancelled,
    BudgetExhausted,
    Terminal,
    NoCandidates,
};

/*
{
  "責務": { "DecisionRequest": "固定条件の着手決定の入力を表す" },
  "フィールド": {
    "version": "版", "genome": "設定", "repetition": "反復の扱い", "seed": "評価順の seed", "budget": "評価する候補の上限",
    "reference": "指定した場合は Pure / Reference の1項だけで選ぶ", "is_cancelled": "取消の確認",
    "win_value": "着手後局面の指定側の勝率（0〜1）", "tactical_safety": "着手後局面の指定側の戦術的安全（0〜1）"
  }
}
*/
struct DecisionRequest {
    std::string version;
    Genome genome{};
    RepetitionPolicy repetition{};
    std::uint64_t seed = 0;
    std::size_t budget = 1;
    std::optional<PureReference> reference{};
    std::function<bool()> is_cancelled{};
    std::function<double(const shogi::Position&, shogi::Color)> win_value{};
    std::function<double(const shogi::Position&, shogi::Color)> tactical_safety{};
};

/*
{
  "責務": { "TraceEntry": "評価した候補の固有 trace を表す" },
  "フィールド": {
    "move": "USI 表記", "value": "選択値", "pwin": "勝率", "safety": "戦術的安全", "affinity": "適合度",
    "break_responsibility": "打開責任", "cycle": "反復の分類"
  }
}
*/
struct TraceEntry {
    std::string move;
    double value = 0.0;
    double pwin = 0.0;
    double safety = 0.0;
    double affinity = 0.0;
    double break_responsibility = 0.0;
    CycleVerdict cycle = CycleVerdict::Neutral;
};

/*
{
  "責務": { "Decision": "着手決定の出力を表す" },
  "フィールド": {
    "move": "着手（無い場合は空）", "stop_reason": "停止理由", "version": "版", "exit": "離脱の判断",
    "counterattack": "反撃の発火", "crop": "現局面の作物状態", "trace": "固有 trace"
  }
}
*/
struct Decision {
    std::optional<shogi::Move> move{};
    StopReason stop_reason = StopReason::Completed;
    std::string version;
    ExitDecision exit = ExitDecision::Stay;
    bool counterattack = false;
    CropState crop = CropState::Outside;
    std::vector<TraceEntry> trace;
};

/*
{
  "責務": { "decide_fixed": "稲庭の制約で着手を選ぶ" },
  "処理": [
    "終局・合法手なしを先に返す", "反復の裁定は Core に任せ、引き分けは draw_value、連続王手は勝敗にする",
    "構造の変わらない反復稼ぎと、安全床を下回る手は、他に候補があれば除く",
    "離脱と判断すれば勝率で、留まるなら勝率に適合度と打開責任を加えた値で選ぶ。反撃の発火時は相手の過伸びへの利得を含む勝率で選ぶ"
  ],
  "引数": { "history": "現局面を末尾に持つ局面の列", "request": "条件" },
  "戻り値": "Decision",
  "エラー": "空の history、評価関数の未設定、予算 0、範囲外の評価値は invalid_argument"
}
*/
[[nodiscard]] Decision decide_fixed(std::span<const shogi::Position> history, const DecisionRequest& request);

/*
{
  "責務": { "play_match": "稲庭側と相手を固定条件で1局対局させて記録する" },
  "引数": {
    "start": "開始局面", "request": "稲庭側の条件", "opponent_name": "相手の系統名", "inaniwa_is_black": "稲庭側が先手か",
    "opponent": "局面の列から着手を返す関数（空を返すと投了）", "max_plies": "手数の上限（到達は引き分け）"
  },
  "戻り値": "MatchRecord",
  "エラー": "opponent 未設定や非合法手は invalid_argument"
}
*/
[[nodiscard]] MatchRecord
play_match(const shogi::Position& start, const DecisionRequest& request, std::string_view opponent_name,
           bool inaniwa_is_black,
           const std::function<std::optional<shogi::Move>(std::span<const shogi::Position>)>& opponent, int max_plies);

/*
{
  "責務": { "register_inaniwa_presets": "稲庭本体と Pure / Reference の5参照を Registry に登録する" },
  "引数": { "registry": "登録先", "model_version": "版" }
}
*/
void register_inaniwa_presets(kadoka::best::ParticipantRegistry& registry, std::string_view model_version);

} // namespace kadoka::inaniwa
