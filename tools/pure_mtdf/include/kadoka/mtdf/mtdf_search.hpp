#pragma once

// {
//   責務: [MTD(f) 探索の設定・結果・探索器を提供する。反復深化で前回値を初期推定にし、ゼロ幅αβとTTで上下界を収束させる],
//   依存: [kadoka_shogi_core（合法手の生成・局面遷移）] [kadoka_shogi_alpha_beta（評価関数の境界と詰み点）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <atomic>
#include <cstdint>
#include <optional>

namespace kadoka::mtdf {

// {
//   責務: [MtdfOptions: 探索の深さ・ノード数・時間の上限と外部からの取消フラグを保持する],
//   フィールド: [max_depth: 反復深化の最大の深さ（1以上、既定3）（仮の値（#554））]
//   [node_limit: 探索ノード数の上限（1以上、既定1000000。alpha_beta::SearchOptions と同じ既定値）（仮の値（#554））]
//   [time_limit_ms: 探索の時間の上限（ミリ秒、1以上。空なら時間制限なし。既定は空）]
//   [cancel: 取消フラグ（参照。nullptr なら取消なし。true になると探索は次のノードで予算切れとして止まる。既定は nullptr）],
//   補足: [quiescence・履歴依存の終局（千日手など）は未実装（依存: #554）] [cancel の共通Engineとの接続は未実装（依存: #554）]
// }
struct MtdfOptions {
    int max_depth = 3;
    std::int64_t node_limit = 1000000;
    std::optional<std::int64_t> time_limit_ms{};
    const std::atomic<bool>* cancel = nullptr;
};

// {
//   責務: [MtdfResult: 探索の結果（最善手・評価値・完了した深さ・ノード数・TT命中数・根の探索回数）を保持する],
//   フィールド: [best_move: 最善手（合法手が無い局面では空。予算切れで1深さも完了しない時は合法手の先頭）]
//   [score: 最善手の評価値（手番側の視点）] [depth_reached: 完了した最大の深さ（完了が無ければ0）]
//   [nodes: 探索したノード数の合計] [tt_hits: TTの枝刈りに使った回数]
//   [probes: 根の探索（ゼロ幅の探索と最終の窓の探索）を呼んだ回数。再探索回数の検証に使う],
//   補足: [depth_reached が0で best_move がある時は、1手先の静的評価による合法fallbackである]
// }
struct MtdfResult {
    std::optional<shogi::Move> best_move{};
    int score = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::uint64_t tt_hits = 0;
    std::uint64_t probes = 0;
};

// {
//   責務: [MtdfSearch: 評価関数を参照して MTD(f) の反復深化探索で局面の最善手を選ぶ。探索ごとにTTを作り直し、状態を共有しない],
//   処理: [1: 設定を検証する] [2: 深さ1から順に、前回値を初期推定としてMTD(f)の収束を行う] [3: 予算切れの深さは捨てる]
//   [4: 収束した値で根の最善手を確定する],
//   フィールド: [evaluator_: 葉の局面を評価する評価関数（参照。探索中は変更しない）]
// }
class MtdfSearch {
  public:
    // {
    //   責務: [MtdfSearch: 評価関数を参照して探索器を作る],
    //   引数: [evaluator: 葉の評価に使う評価関数（探索器の寿命の間に尽きないこと）],
    //   戻り値: [search: 作った探索器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit MtdfSearch(const alpha_beta::Evaluator& evaluator);

    // {
    //   責務: [search: 局面の最善手と評価値を MTD(f) で求める],
    //   処理: [1: max_depth・node_limit・time_limit_ms（指定時）を検証する] [2: 合法手が無ければ詰み相当の結果を返す]
    //   [3: 深さごとに MTD(f) を収束させる] [4: 予算切れの深さの結果は捨てる] [5: 完了が無ければ合法fallbackを返す],
    //   引数: [position: 探索する局面（変更しない）] [options: 探索の設定],
    //   戻り値: [result: 最善手・評価値・完了した深さ・ノード数・TT命中数],
    //   副作用: [なし（局面は変更しない）。評価関数を呼ぶ],
    //   エラー: [max_depth・node_limit・time_limit_ms（指定時）が0以下ならinvalid_argument]
    // }
    [[nodiscard]] MtdfResult search(const shogi::Position& position, const MtdfOptions& options) const;

  private:
    const alpha_beta::Evaluator& evaluator_;
};

} // namespace kadoka::mtdf
