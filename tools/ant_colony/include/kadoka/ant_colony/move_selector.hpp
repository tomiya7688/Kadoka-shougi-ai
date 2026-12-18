#pragma once

#include "kadoka/ant_colony/ant_world.hpp"
#include "kadoka/ant_colony/food_encoding.hpp"
#include "kadoka/ant_colony/genome.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::ant_colony {

// 停止理由。結果の trace に残す。 (#324)
enum class StopReason : std::uint8_t {
    FixedTicks,      // 最大 tick に達した
    Converged,       // 占有率が閾値に達した
    Deadline,        // 壁時計の上限に達した（非決定的）
    Cancelled,       // 取消が要求された
    SingleLegalMove, // 合法手が1つだけで、物理を動かさなかった
    ControlRandom,   // 物理なし対照群が一様乱数で選んだ
};

// 停止理由の文字列表記を返す。
[[nodiscard]] std::string_view to_string(StopReason reason) noexcept;

// 同点の決め方。 (#324)
enum class TieBreak : std::uint8_t {
    LowestFoodId, // food_id の小さい方（公式 Pure の既定）
    Seeded,       // seed から作った乱数で選ぶ
};

/*
{
  "責務": { "SelectionBudget": "1回の着手選択の予算と停止条件を保持する" },
  "フィールド": {
    "max_ticks": "最大 tick 数（固定 tick の上限）",
    "min_ticks": "早期停止を考え始める tick 数",
    "check_interval": "収束と壁時計を確認する tick 間隔",
    "max_wall_ms": "壁時計の上限（ミリ秒）。0 なら無効。非決定的なので再現には使わない",
    "cancelled": "取消を問い合わせる関数。true で取消",
    "tie_break": "同点の決め方",
    "seed": "アリの初期配置と乱数の seed",
    "count_window": "個体数を平均する窓の tick 数（1 なら瞬間値）",
    "allow_early_stop": "収束による早期停止を使うか。pure baseline は false",
    "spec": "盤面設定"
  },
  "処理": ["値を保持する"],
  "補足": [
    "既定値は v1 の仮の値 (#324)",
    "max_wall_ms を使うと結果は実行環境の速さに依存する"
  ]
}
*/
struct SelectionBudget {
    std::size_t max_ticks{300};     // 仮の値 (#324)
    std::size_t min_ticks{30};      // 仮の値 (#324)
    std::size_t check_interval{10}; // 仮の値 (#324)
    double max_wall_ms{0.0};
    std::function<bool()> cancelled{};
    TieBreak tie_break{TieBreak::LowestFoodId};
    std::uint64_t seed{1};
    std::size_t count_window{20}; // 仮の値 (#324)
    bool allow_early_stop{true};
    WorldSpec spec{};
};

/*
{
  "責務": { "SelectionResult": "着手選択の結果と trace を保持する" },
  "フィールド": {
    "move": "選ばれた合法手",
    "move_usi": "選ばれた合法手のUSI文字列",
    "food_id": "選ばれた餌の識別子",
    "food_counts": "餌ごとの窓内の平均個体数",
    "leader_share": "最多の餌の占有率",
    "ticks_used": "使った tick 数",
    "stop_reason": "停止理由",
    "tie_resolved": "同点を決め方で解消したか",
    "unassigned_ants": "どの餌にも数えられなかった瞬間のアリ数（窓の最後の tick）"
  },
  "処理": ["値を保持する"],
  "補足": ["food_counts の合計は、各アリが1つの餌にだけ数えられるため、アリ数を超えない"]
}
*/
struct SelectionResult {
    kadoka::shogi::Move move{};
    std::string move_usi{};
    std::size_t food_id{0};
    std::vector<double> food_counts{};
    double leader_share{0.0};
    std::size_t ticks_used{0};
    StopReason stop_reason{StopReason::FixedTicks};
    bool tie_resolved{false};
    std::size_t unassigned_ants{0};
};

/*
{
  "責務": { "WorldCarry": "Persistent 版で、前の手から引き継ぐ世界と餌の署名を保持する" },
  "フィールド": {
    "food_signature": "引き継いだ世界の餌と配置の署名（遺伝子の署名を含む）",
    "world": "引き継いだ世界",
    "remapped": "直前の呼び出しで署名が変わり、世界を作り直したか"
  },
  "処理": ["署名が一致すれば世界を再利用し、変われば作り直す"],
  "補足": ["餌の対応が変わると前の手の状態は意味を失うため、作り直しを既定とする (#324)"]
}
*/
struct WorldCarry {
    std::uint64_t food_signature{0};
    std::optional<AntWorld> world{};
    bool remapped{false};
};

// Pure 基準の識別子（#317 の一覧へ登録する名前）。 (#324)
inline constexpr std::string_view kPureMoveSelectionVariant = "pure_ant_colony_move_selection_v1";
inline constexpr std::string_view kPureEvolutionaryVariant = "pure_evolutionary_swarm_game_ai_v1";

/*
{
  "責務": { "pure_baseline_budget": "Pure 基準の予算を作る（固定 tick・瞬間個体数・同点は最小 food_id・早期停止なし）" },
  "処理": ["早期停止を無効にする", "窓を1 tick にして瞬間値を使う", "同点は food_id の小さい方にする", "seed を入れる"],
  "引数": { "seed": "アリの初期配置と乱数の seed" },
  "戻り値": { "budget": "Pure 基準の予算" },
  "補足": ["外部の評価関数を使わず、遺伝子だけを知識とする（reset world）"]
}
*/
[[nodiscard]] SelectionBudget pure_baseline_budget(std::uint64_t seed);

// 責務: 餌の個体数から同点を決めて food_id を選ぶ
// 引数: counts は餌ごとの個体数, tie は同点の決め方, seed は Seeded の乱数の seed, tie_resolved は同点を解消したかの出力
// 戻り値: 選ばれた food_id
// エラー: counts が空のとき std::invalid_argument
[[nodiscard]] std::size_t choose_food(const std::vector<double>& counts, TieBreak tie, std::uint64_t seed,
                                      bool& tie_resolved);

/*
{
  "責務": { "select_move": "局面と遺伝子から、アリの集団の物理シミュレーションで合法手を1つ選ぶ" },
  "処理": [
    "合法手を生成し、0個なら失敗させる",
    "1個なら物理を動かさずに返す",
    "合法手を餌へ対応付け、物理世界を作る",
    "取消・壁時計・固定 tick・収束の順に停止を確かめながら step を進める",
    "窓内の平均個体数で argmax を取り、同点は決め方で解消する"
  ],
  "引数": {
    "position": "局面",
    "genome": "巣の遺伝子",
    "budget": "予算と停止条件",
    "layout_seed": "餌の物理配置の順列の seed（0は恒等）"
  },
  "戻り値": { "result": "選ばれた手と trace" },
  "エラー": {
    "std::invalid_argument": "合法手が無いとき、または遺伝子・予算が不正なとき",
    "std::runtime_error": "FOOD_MAPPING_ERROR（餌と合法手が1対1でないとき）"
  },
  "副作用": { "なし": "局面と遺伝子は変更しない" },
  "補足": ["argmax するのは AI 評価値ではなく、餌に集まったアリ数である"]
}
*/
[[nodiscard]] SelectionResult select_move(const kadoka::shogi::Position& position, const Genome& genome,
                                          const SelectionBudget& budget, std::uint64_t layout_seed = 0);

/*
{
  "責務": { "select_move_persistent": "前の手の世界を引き継ぎながら着手を選ぶ（Persistent World）" },
  "処理": [
    "select_move と同じ餌の対応を作り、署名を計算する",
    "署名が一致すれば引き継いだ世界を使い、変われば新しく作る",
    "固定 tick は今回の呼び出し分だけを数える"
  ],
  "引数": {
    "position": "局面",
    "genome": "巣の遺伝子",
    "budget": "予算と停止条件",
    "carry": "引き継ぐ世界。呼び出しで更新される",
    "layout_seed": "餌の物理配置の順列の seed"
  },
  "戻り値": { "result": "選ばれた手と trace" },
  "エラー": { "std::invalid_argument": "select_move と同じ" },
  "副作用": { "carry": "世界と署名を更新する" },
  "補足": ["合法手が1つのときは世界を更新しない"]
}
*/
[[nodiscard]] SelectionResult select_move_persistent(const kadoka::shogi::Position& position, const Genome& genome,
                                                     const SelectionBudget& budget, WorldCarry& carry,
                                                     std::uint64_t layout_seed = 0);

/*
{
  "責務": { "select_uniform_control": "物理を使わず、合法手から一様乱数で1つ選ぶ（対照群）" },
  "処理": ["合法手を生成する", "seed から作った乱数で添字を選ぶ"],
  "引数": { "position": "局面", "seed": "乱数の seed" },
  "戻り値": { "result": "選ばれた手。stop_reason は ControlRandom" },
  "エラー": { "std::invalid_argument": "合法手が無いとき" },
  "補足": ["物理の寄与を測るための対照。餌の対応は使わない"]
}
*/
[[nodiscard]] SelectionResult select_uniform_control(const kadoka::shogi::Position& position, std::uint64_t seed);

} // namespace kadoka::ant_colony
