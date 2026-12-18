#pragma once

#include "kadoka/ant_colony/colony.hpp"
#include "kadoka/ant_colony/genome.hpp"
#include "kadoka/ant_colony/move_selector.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::ant_colony {

// 対局の結果。先手勝ち・後手勝ち・引き分け。 (#324)
enum class GameResult : std::uint8_t {
    BlackWin,
    WhiteWin,
    Draw,
};

/*
{
  "責務": { "GameOutcome": "巣同士の1局の結果と費用を保持する" },
  "フィールド": {
    "result": "対局の結果",
    "plies": "指された手数",
    "total_ticks": "両者の物理 tick の合計",
    "end_reason": "終局理由（CHECKMATE / NO_LEGAL_MOVES / MAX_PLIES）"
  },
  "処理": ["値を保持する"],
  "補足": ["千日手・持将棋は v1 では扱わず、手数上限を引き分けとする（#217 の履歴判定に依存 #324）"]
}
*/
struct GameOutcome {
    GameResult result{GameResult::Draw};
    std::size_t plies{0};
    std::size_t total_ticks{0};
    std::string end_reason{};
};

/*
{
  "責務": { "play_game": "2つの巣が交互に着手して1局を指し、結果と費用を返す" },
  "処理": [
    "局面の終局判定を先に行う",
    "手番の巣の遺伝子で select_move を呼ぶ",
    "選ばれた手で局面を進める",
    "手数上限に達したら引き分けにする"
  ],
  "引数": {
    "black": "先手の巣の遺伝子",
    "white": "後手の巣の遺伝子",
    "start": "開始局面",
    "budget": "1手あたりの予算（seed は手数ごとに変える）",
    "max_plies": "手数の上限"
  },
  "戻り値": { "outcome": "対局の結果" },
  "エラー": { "std::invalid_argument": "遺伝子または予算が不正なとき" },
  "補足": ["同じ入力と budget.seed なら同じ対局になる（非決定的な壁時計を使わないとき）"]
}
*/
[[nodiscard]] GameOutcome play_game(const Genome& black, const Genome& white, const kadoka::shogi::Position& start,
                                    const SelectionBudget& budget, std::size_t max_plies);

/*
{
  "責務": { "SeedRobustness": "同じ局面と巣を複数の seed で評価した安定性を保持する" },
  "フィールド": {
    "agreement_rate": "最多の手と一致した seed の割合",
    "mode_move": "最多の手のUSI文字列",
    "count_variance": "選ばれた餌の個体数の分散（seed 間）",
    "seeds": "評価に使った seed の数"
  },
  "処理": ["値を保持する"],
  "補足": ["強い巣は単一 seed の偶然で勝つのではなく、seed を変えても同じ手を選ぶことを期待する"]
}
*/
struct SeedRobustness {
    double agreement_rate{0.0};
    std::string mode_move{};
    double count_variance{0.0};
    std::size_t seeds{0};
};

/*
{
  "責務": { "measure_seed_robustness": "複数の seed で select_move を実行し、手の一致と個体数の分散を測る" },
  "処理": ["seed ごとに select_move を実行する", "選ばれた手の最多を数える", "選ばれた餌の個体数の分散を求める"],
  "引数": { "position": "局面", "genome": "巣の遺伝子", "budget": "予算", "seeds": "評価する seed の一覧" },
  "戻り値": { "robustness": "安定性の測定結果" },
  "エラー": { "std::invalid_argument": "seeds が空のとき、または select_move の失敗" }
}
*/
[[nodiscard]] SeedRobustness measure_seed_robustness(const kadoka::shogi::Position& position, const Genome& genome,
                                                     const SelectionBudget& budget,
                                                     const std::vector<std::uint64_t>& seeds);

/*
{
  "責務": { "PermutationAudit": "餌の物理配置を順列で変えたときの手の一致と、絶対位置への偏りを保持する" },
  "フィールド": {
    "layouts": "試した配置の数",
    "agreement_rate": "配置 0（恒等）の手と一致した配置の割合",
    "baseline_move": "配置 0 で選ばれた手",
    "slot_counts": "選ばれた手が置かれた格子位置ごとの回数",
    "max_slot_share": "最も多く選ばれた格子位置の割合",
    "uniform_share": "一様な場合の割合（1 / 格子位置の数）",
    "bias_flagged": "max_slot_share が一様の倍を超えたか（閾値は仮の値 #324）"
  },
  "処理": ["値を保持する"],
  "補足": ["手の意味の符号化と、絶対座標への暗記を分けて検査するための値"]
}
*/
struct PermutationAudit {
    std::size_t layouts{0};
    double agreement_rate{0.0};
    std::string baseline_move{};
    std::vector<std::size_t> slot_counts{};
    double max_slot_share{0.0};
    double uniform_share{0.0};
    bool bias_flagged{false};
};

/*
{
  "責務": { "audit_encoding_permutation": "餌の配置を layout_seeds の順列で変え、手の一致と格子位置の偏りを測る" },
  "処理": [
    "配置 0（恒等）で基準の手を選ぶ",
    "各 layout_seed で select_move を実行し、基準との一致を数える",
    "選ばれた手が置かれた格子位置を数え、最多の割合を求める",
    "最多の割合が一様の倍を超えたら偏りありとする"
  ],
  "引数": { "position": "局面", "genome": "巣の遺伝子", "budget": "予算", "layout_seeds": "試す配置の seed（0 は含めない）" },
  "戻り値": { "audit": "検査結果" },
  "エラー": { "std::invalid_argument": "layout_seeds が空のとき、または select_move の失敗" }
}
*/
[[nodiscard]] PermutationAudit audit_encoding_permutation(const kadoka::shogi::Position& position, const Genome& genome,
                                                          const SelectionBudget& budget,
                                                          const std::vector<std::uint64_t>& layout_seeds);

// 責務: 失敗の分類の名前。結果と報告に使う (#324)
enum class FailureKind : std::uint8_t {
    EncodingBias,         // 手の符号化に偏りがある（一致率が低い）
    WorldPositionOverfit, // 絶対座標への暗記がある（配置で偏る）
    NoConvergence,        // 固定 tick で占有率が閾値に届かなかった
    RandomSwarmCollapse,  // どの餌にも集まらなかった
    PrematureConvergence, // 窓が埋まる前に収束とみなした
    PheromoneLockIn,      // 未実装 (#324)
    GeneticCollapse,      // 巣の多様性が無い
    LineageOverfit,       // 未実装 (#324)
    SeedOverfit,          // seed によって手が変わる
    PhysicsInstability,   // 位置・速度が有限でない
    ComputeTimeout,       // 壁時計の上限に達した
    FoodMappingError,     // 餌と合法手が1対1でない
};

// 責務: 失敗の分類を文字列にする
[[nodiscard]] std::string_view to_string(FailureKind kind) noexcept;

/*
{
  "責務": { "classify_selection_failures": "1回の選択と安定性の結果から、該当する失敗の分類を返す" },
  "処理": [
    "壁時計による停止を ComputeTimeout とする",
    "全餌が0の場合を RandomSwarmCollapse とする",
    "固定 tick で占有率が閾値未満なら NoConvergence とする",
    "窓が埋まる前に収束したら PrematureConvergence とする",
    "安定性の一致率が閾値未満なら SeedOverfit とする",
    "配置検査で一致率が閾値未満なら EncodingBias、偏りがあれば WorldPositionOverfit とする"
  ],
  "引数": {
    "result": "選択結果",
    "budget": "使った予算",
    "robustness": "安定性（無ければ null）",
    "audit": "配置検査（無ければ null）",
    "physics_finite": "物理の状態が有限だったか"
  },
  "戻り値": { "kinds": "該当する分類の一覧（該当が無ければ空）" },
  "補足": ["閾値はすべて仮の値 (#324)。実測後に決める", "PheromoneLockIn と LineageOverfit は v1 では判定しない (#324)"]
}
*/
[[nodiscard]] std::vector<FailureKind> classify_selection_failures(const SelectionResult& result,
                                                                   const SelectionBudget& budget,
                                                                   const SeedRobustness* robustness,
                                                                   const PermutationAudit* audit, bool physics_finite);

/*
{
  "責務": { "classify_population_failures": "巣の集合から、遺伝の崩壊（多様性の欠如）を検出する" },
  "処理": ["各巣の遺伝子のハッシュを集める", "異なるハッシュが1つ以下なら GeneticCollapse とする"],
  "引数": { "colonies": "検査する巣の集合" },
  "戻り値": { "kinds": "該当する分類の一覧（該当が無ければ空）" },
  "補足": ["巣が1つ以下のときは判定しない"]
}
*/
[[nodiscard]] std::vector<FailureKind> classify_population_failures(const std::vector<Colony>& colonies);

// 責務: 数値の母分散を返す
// 引数: values は標本
// 戻り値: 母分散。空なら0
[[nodiscard]] double population_variance(const std::vector<double>& values);

} // namespace kadoka::ant_colony
