#pragma once

// {
//   責務: [砂漠のおてんば姫（#304）段階2の Core adapter を提供する。合法手を候補にして評価関数の値で sabaku_core の select_move に選ばせ、Engine の search へ接続する],
//   依存: [kadoka_shogi_core（Engine・Position・generate_legal_moves）] [kadoka_shogi_sabaku（select_move）]
// }

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace kadoka::sabaku {

// {
//   責務: [SabakuScoreFunction: 局面と合法手から、手番側から見たスコア（センチポーン相当）を返す評価の型],
//   戻り値: [score: 有限のスコア。評価なしなら nullopt（その手は候補から外れる）]
// }
using SabakuScoreFunction = std::function<std::optional<double>(const shogi::Position&, const shogi::Move&)>;

// {
//   責務: [SabakuEngineConfig: 砂漠のおてんば姫 adapter の設定（評価関数・同点用の seed）を保持する],
//   フィールド: [score: 評価関数（必須。空なら invalid_argument）] [seed: 同点の決定に使う乱数種（同じ局面・同じ seed は同じ手）]
// }
struct SabakuEngineConfig {
    SabakuScoreFunction score;
    std::uint64_t seed = 0;
};

// {
//   責務: [SabakuEngine: 合法手を guided な評価で採点し、sabaku_core の select_move で1手を選ぶ Engine の adapter を表す。履歴は使わない（history_aware は false）],
//   フィールド: [config_: 評価関数と seed]
//   補足: [search(request) は Engine の既定の互換アダプタで履歴を検証してから search(position, limits) を呼ぶ]
// }
class SabakuEngine final : public shogi::Engine {
  public:
    // 履歴つき search(const SearchRequest&) は基底の互換アダプタを使うため、名前隠蔽を避けて公開する
    using shogi::Engine::search;

    // {
    //   責務: [SabakuEngine: 設定を保持して adapter を作る],
    //   引数: [config: 評価関数と seed],
    //   戻り値: [],
    //   エラー: [評価関数が空なら std::invalid_argument]
    // }
    explicit SabakuEngine(SabakuEngineConfig config);

    // {
    //   責務: [name: Engine の表示名を返す],
    //   引数: [],
    //   戻り値: [name: 「砂漠のおてんば姫」],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 合法手を採点し、選んだ1手を返す。終局（合法手なし）は投了として返す],
    //   処理: [1: 合法手を生成する] [2: 合法手が無ければ Resign を返す] [3: 各手を評価して候補を作る]
    //         [4: select_move で1手を選ぶ（node_limit を予算とし、無ければ1）] [5: Completed 以外は runtime_error]
    //   引数: [position: 探索対象の局面] [limits: 制限（node_limit のみ予算に使う）],
    //   戻り値: [result: 選んだ手と評価値（センチポーン相当に丸めた値）、検討数],
    //   副作用: [評価関数を呼ぶ],
    //   エラー: [評価が1手も無い場合は runtime_error、評価関数が非有限値を返すと invalid_argument]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    SabakuEngineConfig config_;
};

} // namespace kadoka::sabaku
