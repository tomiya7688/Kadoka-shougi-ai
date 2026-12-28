#pragma once

#include "kadoka/position.hpp"
#include "kadoka/weed/board_convnext.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::weed {

/*
{
  "責務": {"Evaluation": "1局面の評価（合法手ごとの事前確率と手番側の価値）を保持する"},
  "処理": ["1: 評価結果を格納する"],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "priors": "渡した合法手と同じ順の確率",
    "value": "手番側から見た価値（勝率 - 負率、-1〜1）"
  }
}
*/
struct Evaluation {
    std::vector<float> priors;
    double value = 0.0;
};

/*
{
  "責務": {"PolicyValueModel": "Raw・Integrated・Full が使う評価の口。泉（#397）もこの形で接続すれば同じ探索を使える"},
  "処理": ["1: 局面と合法手から Evaluation を返す"],
  "引数": {},
  "戻り値": []
}
*/
class PolicyValueModel {
  public:
    virtual ~PolicyValueModel() = default;

    /*
    {
      "責務": {"evaluate": "局面の合法手の事前確率と価値を返す"},
      "処理": ["1: 派生クラスが推論する"],
      "引数": {"position": "局面", "legal_moves": "合法手（空でない）"},
      "戻り値": "評価"
    }
    */
    virtual Evaluation evaluate(const kadoka::shogi::Position& position,
                                std::span<const kadoka::shogi::Move> legal_moves) const = 0;
};

/*
{
  "責務": {"WeedModel": "BoardConvNeXtModel を共有の特徴量と行動符号化で PolicyValueModel にする"},
  "処理": [
    "1: 入力面と Policy の数が共有契約と一致することを確認する",
    "2: 局面を符号化して推論し、合法手だけの softmax を返す"
  ],
  "引数": {"model": "推論モデル（このオブジェクトより長く生きること）"},
  "戻り値": "なし（コンストラクタ）",
  "エラー": "大きさが共有契約と違えば std::invalid_argument"
}
*/
class WeedModel final : public PolicyValueModel {
  public:
    explicit WeedModel(const BoardConvNeXtModel& model);

    /*
    {
      "責務": {"evaluate": "Weed の推論で事前確率と価値を返す"},
      "処理": ["1: 符号化する", "2: 推論する", "3: 合法手の確率と 勝率-負率 を返す"],
      "引数": {"position": "局面", "legal_moves": "合法手"},
      "戻り値": "評価"
    }
    */
    Evaluation evaluate(const kadoka::shogi::Position& position,
                        std::span<const kadoka::shogi::Move> legal_moves) const override;

  private:
    const BoardConvNeXtModel& model_;
};

/*
{
  "責務": {"PlayMode": "Raw・Integrated・Full の3段階と、Value だけの参照方式を表す"},
  "処理": ["1: 段階を列挙する"],
  "引数": {},
  "戻り値": []
}
*/
enum class PlayMode {
    kRaw,
    kValueOnly,
    kIntegrated,
    kFull,
};

/*
{
  "責務": {"StopReason": "着手の決定が止まった理由を表す"},
  "処理": ["1: 理由を列挙する"],
  "引数": {},
  "戻り値": []
}
*/
enum class StopReason {
    kRawPolicy,
    kValueOnly,
    kNodeBudget,
    kTimeBudget,
    kCancelled,
    kTerminal,
};

/*
{
  "責務": {"SearchBudget": "1手の予算（探索回数・時間・取消）を保持する"},
  "処理": ["1: 予算を格納する"],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "max_simulations": "探索回数の上限（Full は安全用の上限）",
    "time_ms": "Full の1手の時間（ミリ秒）。Raw と Integrated は使わない",
    "c_puct": "PUCT の探索の強さ（仮の値 #398）",
    "cancel": "true になったら探索を止める。null なら取消なし",
    "now_ms": "単調増加の時刻（ミリ秒）。空なら steady_clock を使う"
  }
}
*/
struct SearchBudget {
    uint32_t max_simulations = 128; // 仮の値 #398
    double time_ms = 1000.0;        // 仮の値 #398
    double c_puct = 1.5;            // 仮の値 #398
    const std::atomic<bool>* cancel = nullptr;
    std::function<double()> now_ms{};
};

/*
{
  "責務": {"MoveResult": "1手の結果と固有の trace を保持する"},
  "処理": ["1: 結果を格納する"],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "move": "選んだ手。終局なら無し",
    "stop_reason": "停止理由",
    "value": "手番側から見た価値の見積り",
    "simulations": "実行した探索回数",
    "evaluations": "モデルを呼んだ回数"
  }
}
*/
struct MoveResult {
    std::optional<kadoka::shogi::Move> move;
    StopReason stop_reason = StopReason::kTerminal;
    double value = 0.0;
    uint32_t simulations = 0;
    uint32_t evaluations = 0;
};

/*
{
  "責務": {"time_budget_ms": "残り時間と加算時間から1手の時間を決める（Full の time manager）"},
  "処理": [
    "1: 残り時間の 1/30 と加算の 0.8 倍を足す（仮の値 #398）",
    "2: 残り時間の半分を超えないようにする（仮の値 #398）",
    "3: 秒読みがあれば、その 0.8 倍を足す（仮の値 #398）"
  ],
  "引数": {"remaining_ms": "残り時間", "increment_ms": "加算時間", "byoyomi_ms": "秒読み"},
  "戻り値": "1手に使う時間（ミリ秒、0 以上）"
}
*/
double time_budget_ms(double remaining_ms, double increment_ms, double byoyomi_ms);

/*
{
  "責務": {"choose_move": "局面の履歴と予算から、指定の段階で着手を1つ選ぶ"},
  "処理": [
    "1: 千日手と合法手なしを終局として返す",
    "2: Raw は Policy の最大、ValueOnly は1手先の Value の最良を選ぶ",
    "3: Integrated は回数予算、Full は時間予算の PUCT で訪問回数の最大を選ぶ",
    "4: 同点は事前確率、次に合法手の生成順で決める"
  ],
  "引数": {
    "model": "評価モデル",
    "history": "開始局面から現在局面までの列（空は不可）",
    "mode": "段階",
    "budget": "予算"
  },
  "戻り値": "着手と停止理由と trace",
  "エラー": "history が空なら std::invalid_argument",
  "補足": "乱数を使わないので同じ入力は同じ手になる（Full の時間打ち切りを除く）"
}
*/
MoveResult choose_move(const PolicyValueModel& model, std::span<const kadoka::shogi::Position> history, PlayMode mode,
                       const SearchBudget& budget);

} // namespace kadoka::weed
