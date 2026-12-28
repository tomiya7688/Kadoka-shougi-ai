#pragma once

/* {"責務": "誰かのメモ帳（#441）の発見経路の頑健化。相手の代替応答を複数の方策で試して到達率を測り、表の方策へ蒸留し、固定の方策で着手を返す", "依存": ["memo_explorer", "kadoka_shogi_core"]} */

#include "kadoka/engine.hpp"
#include "kadoka/memo/memo_explorer.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace kadoka::memo {

/* {"責務": "NamedPolicy: 名前と版で区別する相手の方策", "フィールド": {"name": "名前", "policy": "方策"}} */
struct NamedPolicy {
    std::string name{};
    Policy policy{};
};

/* {"責務": "ReachStats: ある相手に対する到達の計測", "フィールド": {"opponent": "相手の名前", "trials": "試行数", "reached": "目標の局面へ到達した数", "deviated": "相手が経路から外れた数", "recovered": "外れた後に到達した数", "lower": "到達率の Wilson 95% 下限", "upper": "同じく上限"}} */
struct ReachStats {
    std::string opponent{};
    std::uint32_t trials = 0;
    std::uint32_t reached = 0;
    std::uint32_t deviated = 0;
    std::uint32_t recovered = 0;
    double lower = 0.0;
    double upper = 1.0;
};

/* {"責務": "PathClass: 到達経路の分類", "値": {"Cooperative": "相手の応答を試していない共同到達経路（未試行であり到達不能ではない）", "Unreached": "試したがどの相手にも閾値を満たさない", "SpecificOpponent": "一部の相手だけ閾値を満たす", "Robust": "すべての相手で閾値を満たす"}} */
enum class PathClass { Cooperative, Unreached, SpecificOpponent, Robust };

/* {"責務": "PathRobustness: 経路1本の測定結果", "フィールド": {"trajectory": "経路", "stats": "相手ごとの計測"}} */
struct PathRobustness {
    std::vector<std::string> trajectory{};
    std::vector<ReachStats> stats{};
};

/* {"責務": "measureRobustness: 起点の手番側を自分とし、相手の手番は各方策に選ばせて経路の目標局面への到達を測る。自分は、局面が経路上にあればその手、無ければ一様に選ぶ（回復）。経路の手数の2倍まで（仮の値、#441）で打ち切る", "引数": {"initial_sfen": "起点", "trajectory": "目標への経路", "opponents": "相手の方策", "trials": "相手ごとの試行数", "seed": "乱数の seed"}, "戻り値": "相手ごとの計測", "エラー": "経路が再生できなければ std::invalid_argument", "副作用": "なし"} */
PathRobustness measureRobustness(const std::string& initial_sfen, const std::vector<std::string>& trajectory,
                                 const std::vector<NamedPolicy>& opponents, std::uint32_t trials, std::uint64_t seed);

/* {"責務": "classifyPath: 到達率の Wilson 下限を閾値と比べて分類する。閾値は呼び出し側が pilot 後に決める（#441）", "引数": {"measured": "測定結果", "threshold": "到達率の閾値 0..1"}, "戻り値": "分類", "副作用": "なし"} */
PathClass classifyPath(const PathRobustness& measured, double threshold);

/* {"責務": "TablePolicy: 発見経路を蒸留した固定の表の方策（局面→着手の重み）。対局中は版を固定し、archive を参照しない", "フィールド": {"version": "方策の版", "table": "手数を除く局面の鍵から着手の重み"}} */
struct TablePolicy {
    std::uint32_t version = 1;
    std::map<std::string, std::map<std::string, double>> table{};
};

/* {"責務": "positionKeyOf: 手数を除く局面の鍵（盤面・手番・駒台）を返す", "引数": {"position": "局面"}, "戻り値": "鍵", "副作用": "なし"} */
std::string positionKeyOf(const kadoka::shogi::Position& position);

/* {"責務": "distillPaths: 経路の自分側の着手を、相手ごとの到達率の最小値を重みにして表へ足す（behavior cloning）。weight_by_robustness が false なら重み 1（robustification なしの比較用）", "引数": {"initial_sfen": "起点", "paths": "測定済みの経路", "version": "方策の版", "weight_by_robustness": "頑健さで重み付けするか"}, "戻り値": "表の方策", "エラー": "再生できない経路は std::invalid_argument", "副作用": "なし"} */
TablePolicy distillPaths(const std::string& initial_sfen, const std::vector<PathRobustness>& paths,
                         std::uint32_t version, bool weight_by_robustness);

/* {"責務": "MoveDecision: 固定方策の着手の結果", "フィールド": {"move": "USI の着手（無ければ空）", "stop_reason": "table / fallback / no_legal_moves", "trace": "固有の trace"}} */
struct MoveDecision {
    std::string move{};
    std::string stop_reason{};
    std::string trace{};
};

/* {"責務": "decideMove: 表に合法手があれば重みが最大の手（同点は USI の昇順で先）、無ければ seed で合法手から選ぶ", "引数": {"policy": "固定の方策", "position": "局面", "seed": "予備の選択の seed"}, "戻り値": "着手と停止理由と trace", "副作用": "なし"} */
MoveDecision decideMove(const TablePolicy& policy, const kadoka::shogi::Position& position, std::uint64_t seed);

/* {"責務": "MemoEngine: 固定の表の方策を Core の Engine として提供する adapter。archive を持たず、盤面を巻き戻さない。Registry への登録は未接続（#498）", "フィールド": {"policy_": "固定の方策", "seed_": "予備の選択の seed"}} */
class MemoEngine final : public kadoka::shogi::Engine {
  public:
    /* {"責務": "MemoEngine: 方策と seed を固定して作る", "引数": {"policy": "固定の方策", "seed": "seed"}, "戻り値": "なし"} */
    MemoEngine(TablePolicy policy, std::uint64_t seed);

    /* {"責務": "name: AI の名前を返す", "引数": {}, "戻り値": "誰かのメモ帳"} */
    [[nodiscard]] std::string name() const override;

    using kadoka::shogi::Engine::search;

    /* {"責務": "search: decideMove の結果を返す。合法手が無ければ投了", "引数": {"position": "局面", "limits": "探索の制限（表引きのため使わない）"}, "戻り値": "探索結果", "副作用": "なし"} */
    [[nodiscard]] kadoka::shogi::SearchResult search(const kadoka::shogi::Position& position,
                                                     const kadoka::shogi::SearchLimits& limits) override;

  private:
    TablePolicy policy_;
    std::uint64_t seed_;
};

} // namespace kadoka::memo
