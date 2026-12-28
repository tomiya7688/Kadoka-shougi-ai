#pragma once

// {
//   責務: [MTD(f)の探索を、反復深化・零窓のfail-soft αβ・置換表（上下界つき）で最善手を求める純粋アルゴリズムとして提供する],
//   依存: [kadoka_shogi_core（合法手の生成と局面遷移）] [kadoka_shogi_alpha_beta（評価関数の境界と詰み点）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace kadoka::mtdf {

// {
//   責務: [Driver: 根の窓の動かし方（比較用の切り替え）を表す],
//   処理: [Mtdf: 零窓を繰り返して値を収束させる] [Aspiration: 前の値の周りの窓で探索し、外れた側を開いて再探索する（同じαβと置換表を使う対照）]
// }
enum class Driver : std::uint8_t {
    Mtdf,
    Aspiration,
};

// {
//   責務: [MtdfOptions: MTD(f)探索の深さ・ノード数・時間・置換表の設定を保持する],
//   フィールド: [max_depth: 反復深化の最大の深さ（1以上）] [node_limit: 探索ノード数の上限（1以上）]
//   [time_limit: 探索の時間の上限（空なら時間制限なし）] [use_transposition_table: 置換表を使うか（比較用に切れる）]
//   [tt_max_entries: 置換表に入れる局面数の上限（超えたら新しい局面を入れない）]
//   [use_previous_guess: 前の深さの値を次の深さの初期推定にするか（偽なら毎回、局面の評価値を初期推定にする）]
//   [driver: 根の窓の動かし方] [aspiration_window: Aspiration の時の窓の半幅（1以上）]
//   [cancel: 取り消しフラグ（空なら取り消しなし。呼び出し中に寿命が尽きないこと）]
//   [history: 対局の局面列（古い順。末尾は探索する局面。空なら千日手を判定しない。呼び出し中に寿命が尽きないこと）],
//   補足: [既定値は暫定の値 #554。対局試験で変えた時は設定の hash も変える]
// }
struct MtdfOptions {
    int max_depth = 3;                  // 暫定値 #554
    std::uint64_t node_limit = 1000000; // 暫定値 #554
    std::optional<std::chrono::milliseconds> time_limit{};
    bool use_transposition_table = true;
    std::size_t tt_max_entries = 65536; // 暫定値 #554
    bool use_previous_guess = true;
    Driver driver = Driver::Mtdf;
    int aspiration_window = 50; // 暫定値 #554
    const std::atomic<bool>* cancel = nullptr;
    std::span<const shogi::Position> history{};
};

// {
//   責務: [MtdfResult: 探索の結果（最善手・評価値・完了した深さ・ノード数・零窓探索の回数）を保持する],
//   フィールド: [best_move: 最善手（合法手が無い局面では空）] [score: 最善手の評価値（手番側の視点）]
//   [depth_reached: 完了した最大の深さ（1つも完了しなければ0）] [nodes: 探索したノード数の合計]
//   [zero_window_searches: 根の窓探索の回数の合計（MTD(f)では零窓探索。再探索を含む）]
//   [stopped: 期限・ノード上限・取り消しで途中終了したか] [tt_entries: 探索の終わりの置換表の項目数（メモリ量の指標）],
//   補足: [stopped の時の best_move と score は、完了した最後の深さの結果（完了が無ければ合法手の先頭と静的評価）]
// }
struct MtdfResult {
    std::optional<shogi::Move> best_move{};
    int score = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    std::uint64_t zero_window_searches = 0;
    bool stopped = false;
    std::size_t tt_entries = 0;
};

// {
//   責務: [MtdfSearch: 評価関数を受け取り、MTD(f)で局面の最善手を選ぶ],
//   処理: [1: 設定を検証する] [2: 深さ1から順に、前の値を初期推定にしてMTD(f)で値を収束させる]
//   [3: 途中で期限やノード上限に達した深さの結果は捨て、最後に完了した深さの結果を返す],
//   フィールド: [evaluator_: 葉の局面を評価する評価関数（参照。探索中は変更しない）]
// }
class MtdfSearch {
  public:
    // {
    //   責務: [MtdfSearch: 評価関数を参照して探索器を作る],
    //   引数: [evaluator: 葉の評価に使う評価関数（呼び出し中に寿命が尽きないこと）],
    //   戻り値: [search: 作った探索器],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit MtdfSearch(const alpha_beta::Evaluator& evaluator);

    // {
    //   責務: [search: 局面の最善手と評価値を求める],
    //   処理: [1: 設定を検証する] [2: 合法手を生成する] [3: 深さごとにMTD(f)で値を求める] [4: 期限・ノード上限・取り消しで止まれば、その深さの結果は捨てる],
    //   引数: [position: 探索する局面（変更しない）] [options: 探索の設定],
    //   戻り値: [result: 最善手・評価値・完了した深さ・ノード数・零窓探索の回数・途中終了の有無],
    //   副作用: [なし（局面は変更しない。置換表は呼び出しの中だけ使い、返さない）],
    //   エラー: [max_depth・node_limit が0以下、time_limit が0以下、または tt_max_entries が0で置換表を使う時、aspiration_window が0以下で Aspiration の時、history の末尾が position と違う時は invalid_argument]
    // }
    [[nodiscard]] MtdfResult search(const shogi::Position& position, const MtdfOptions& options) const;

    // {
    //   責務: [probe: 零窓（beta-1, beta）の fail-soft αβ を1回だけ行う（境界の整合の検証用）],
    //   処理: [1: 設定を検証する] [2: 指定の深さで根を零窓探索する],
    //   引数: [position: 局面（合法手があること）] [depth: 深さ（1以上）] [beta: 窓の上端] [options: 探索の設定（max_depth と driver は使わない）],
    //   戻り値: [value: beta 未満なら真の値の上界、beta 以上なら下界。打ち切り・合法手なしは空],
    //   副作用: [なし],
    //   エラー: [search と同じ条件、または depth が0以下なら invalid_argument]
    // }
    [[nodiscard]] std::optional<int> probe(const shogi::Position& position, int depth, int beta,
                                           const MtdfOptions& options) const;

  private:
    const alpha_beta::Evaluator& evaluator_;
};

} // namespace kadoka::mtdf
