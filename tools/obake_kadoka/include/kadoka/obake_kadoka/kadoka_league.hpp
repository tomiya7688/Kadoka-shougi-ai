#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/obake_kadoka/kadoka_player.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <random>
#include <string>
#include <string_view>

namespace kadoka::obake_kadoka {

// Registry 上の識別子。league の個体 ID の family と model_id に入れる。
inline constexpr std::string_view kKadokaRegistryId = "obake_kadoka";

// {
//   責務: [RandomLegalEngine: Core の合法手から一様に 1 手を選ぶ基準の Engine（固定強さの測定の相手）]
//   フィールド: [
//     rng: seed から作る決定的な乱数生成器
//   ]
//   補足: 合法手が無い局面では投了する。測定の相手としてだけ使う
// }
class RandomLegalEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [RandomLegalEngine: seed から基準 Engine を作る]
    //   引数: [
    //     seed: 乱数の seed
    //   ]
    //   戻り値: [なし]
    //   副作用: なし
    //   エラー: なし
    // }
    explicit RandomLegalEngine(std::uint64_t seed);

    // {
    //   責務: [name: 対局記録に残る名前を返す]
    //   引数: [なし]
    //   戻り値: [ "random_legal" ]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 合法手から一様に 1 手を選ぶ]
    //   処理: [
    //     1 Core の合法手一覧を作る,
    //     2 空なら投了を返す,
    //     3 乱数で 1 手を選ぶ
    //   ]
    //   引数: [
    //     position: 探索対象の局面,
    //     limits: 探索制限（使わない）
    //   ]
    //   戻り値: [ 選んだ手、または投了 ]
    //   副作用: 乱数の内部状態を進める
    //   エラー: なし
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    std::mt19937_64 rng_;
};

// {
//   責務: [make_kadoka_participant: かどかの設定から league の競技個体を作る（段階 2 の登録口）]
//   処理: [
//     1 family と model_id に kKadokaRegistryId を入れ、種別 classical・層 raw にする,
//     2 設定の重みと上限を search_config_hash に入れる,
//     3 個体 ID を生成する
//   ]
//   引数: [
//     config: かどかの設定（数値が変わると hash と ID が変わる）
//   ]
//   戻り値: [ hash と ID を設定した個体 ]
//   副作用: なし
//   エラー: 個体の検査に失敗すると std::invalid_argument
//   補足: 設定の数値は手で決めるため、値を変えた個体は別の ID になる（league の結果で自動的には変わらない）
// }
[[nodiscard]] best::Participant make_kadoka_participant(const KadokaConfig& config);

// {
//   責務: [measure_against: かどかを基準 Engine と指定の回数だけ対局させ、かどかから見た勝ち負けを集計する]
//   処理: [
//     1 先後を交互にして各局を run_headless_match で対局する,
//     2 局ごとに新しい KadokaEngine を作り、seed を局の番号から決める,
//     3 勝者がかどかなら勝ち、相手なら負け、勝者が無ければ引き分けと数える,
//     4 かどかの手が尽きて停止した局は負けと数える,
//     5 Runtime の試行上限を かどかの拒否上限 + 1 に合わせ、最後の 1 回を合法手一覧からの提案にする
//   ]
//   引数: [
//     config: かどかの設定,
//     opponent: 基準の Engine,
//     games: 対局数（0 なら集計は空）,
//     seed: 測定全体の seed,
//     limits: 共通の対局上限
//   ]
//   戻り値: [ かどかから見た対局数、勝ち、引き分け、負け ]
//   副作用: opponent の search が呼ばれる
//   エラー: なし
//   補足: 開始局面は平手の初期局面。同じ引数なら同じ結果になる
// }
[[nodiscard]] LeagueSummary measure_against(const KadokaConfig& config, shogi::Engine& opponent, std::uint32_t games,
                                            std::uint64_t seed, const runtime::MatchLimits& limits);

} // namespace kadoka::obake_kadoka
