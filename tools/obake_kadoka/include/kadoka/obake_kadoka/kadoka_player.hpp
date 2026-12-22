#pragma once

#include "kadoka/position.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace kadoka::obake_kadoka {

namespace runtime = kadoka::shogi::runtime;
using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Piece;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

// {
//   責務: [KadokaConfig: かどかの候補評価と再試行の数値を保持する。league の結果で adjust_config_from_league が更新する]
//   フィールド: [
//     material_weight: 取れる駒の駒価値に掛ける係数（既定 30。#216 の事前登録値）,
//     king_guard_weight: 指した後に玉の隣に見える自分の駒数に掛ける係数（既定 30。#216 の事前登録値）,
//     mobility_weight: 候補の駒の粗い機動性に掛ける係数（既定 4。#216 の事前登録値）,
//     noise_weight: seed 付き乱数の揺れ幅（既定 8。#216 の仮の初期値。league で調整する）,
//     many_places_threshold: many_places と判定する粗い機動性の下限（#216 の仮の初期値）,
//     max_attempts_per_turn: 同一手番で Kadoka が提案を試す上限（既定 3。#216 で決定）
//   ]
// }
struct KadokaConfig {
    double material_weight = 30.0;
    double king_guard_weight = 30.0;
    double mobility_weight = 4.0;
    double noise_weight = 8.0;
    std::uint32_t many_places_threshold = 4;
    std::uint32_t max_attempts_per_turn = 3;
};

// {
//   責務: [LeagueSummary: 1 つの設定で行った対局の集計を保持する。adjust_config_from_league の入力]
//   フィールド: [
//     games: 対局数,
//     wins: かどかの勝ち数,
//     draws: 引き分け数,
//     losses: かどかの負け数
//   ]
// }
struct LeagueSummary {
    std::uint32_t games = 0;
    std::uint32_t wins = 0;
    std::uint32_t draws = 0;
    std::uint32_t losses = 0;
};

// {
//   責務: [KadokaCandidate: 盤面から粗く作った 1 手の候補と、その評価の内訳を保持する]
//   フィールド: [
//     usi: 候補の USI 表記,
//     move: PlayerAction へ渡す Move,
//     moved_piece: 動かす駒の種類,
//     captured_value: 移動先に見える相手駒の駒価値（無ければ 0）,
//     guard_count: 指した後に玉の隣に見える自分の駒数（玉が無ければ 0）,
//     rough_mobility: 動かす駒の粗い移動先数,
//     score: 駒損・玉の安全・機動性の重み付き和（乱数を含まない）
//   ]
// }
struct KadokaCandidate {
    std::string usi;
    Move move{};
    PieceType moved_piece = PieceType::None;
    std::uint32_t captured_value = 0;
    std::uint32_t guard_count = 0;
    std::uint32_t rough_mobility = 0;
    double score = 0.0;
};

// {
//   責務: [KadokaChoice: 1 手番の提案結果と、理由コードの列（Thought Trace の最小形）を保持する]
//   フィールド: [
//     action: 提案する PlayerAction（投了の場合は resign）,
//     usi: 提案した手の USI 表記（投了や終局の場合は空）,
//     reasons: 理由コードの列（selected_here, can_capture, many_places, legal_fallback, no_candidate, retry_exhausted）
//   ]
// }
struct KadokaChoice {
    runtime::PlayerAction action{};
    std::string usi;
    std::vector<std::string> reasons;
};

// {
//   責務: [material_value: 駒種ごとの駒価値の表を返す。候補の駒損評価に使う]
//   引数: [
//     type: 駒種
//   ]
//   戻り値: [
//     駒価値（歩 1、香・桂 3、銀 5、金と成駒 6、角と馬 8、飛 10、龍 12、玉 0）
//   ]
//   副作用: なし
//   エラー: なし
//   補足: 値は #216 で事前登録した表。league の調整対象ではない
// }
std::uint32_t material_value(PieceType type);

// {
//   責務: [generate_candidates: 盤面を素朴に見て、手番側の粗い候補一覧を作る。合法手生成は行わない]
//   処理: [
//     1 盤上の手番側の駒を左上から順に見る,
//     2 駒種ごとの粗い方向（飛び駒は最初の駒で止まる）で移動先を作る,
//     3 自駒のある移動先を除く,
//     4 移動先の相手駒価値、指した後の玉の隣の自駒数、粗い機動性から重み付き和を作る,
//     5 USI 文字列の昇順に並べる
//   ]
//   引数: [
//     position: 観測した局面（手番は position.side_to_move()）,
//     config: 重みを持つ設定
//   ]
//   戻り値: [
//     候補の列。玉が無い局面、または動ける駒が無い局面では空
//   ]
//   副作用: なし
//   エラー: なし
//   補足: 二歩、打ち歩詰め、王手放置、成りの判定は行わない。段階 1 では駒打ちと成りを候補にしない（#216 の段階 2 以降）
// }
std::vector<KadokaCandidate> generate_candidates(const Position& position, const KadokaConfig& config);

// {
//   責務: [KadokaRetryState: 同一手番で直前に拒否された候補と、拒否の回数を保持する]
//   フィールド: [
//     max_attempts: 同一手番で試す上限,
//     rejection_count: 拒否された回数,
//     last_rejected: 直前に拒否された候補の USI（無ければ空）
//   ]
// }
class KadokaRetryState {
  public:
    // {
    //   責務: [KadokaRetryState: 再試行の上限を設定して空の状態を作る]
    //   引数: [
    //     max_attempts: 同一手番で試す上限（0 は拒否できないため std::invalid_argument）
    //   ]
    //   戻り値: [なし]
    //   副作用: なし
    //   エラー: 上限が 0 の場合 std::invalid_argument
    // }
    explicit KadokaRetryState(std::uint32_t max_attempts);

    // {
    //   責務: [record_rejection: Core が拒否した候補を記録する]
    //   引数: [
    //     usi: 拒否された候補の USI
    //   ]
    //   戻り値: [なし]
    //   副作用: 拒否回数を 1 増やし、直前拒否候補を置き換える
    //   エラー: なし
    // }
    void record_rejection(const std::string& usi);

    // {
    //   責務: [reset: 手番が受理されたので再試行の状態を空へ戻す]
    //   引数: [なし]
    //   戻り値: [なし]
    //   副作用: 拒否回数と直前拒否候補を消す
    //   エラー: なし
    // }
    void reset();

    // {
    //   責務: [exhausted: 同一手番の上限に達したかを返す]
    //   引数: [なし]
    //   戻り値: [
    //     拒否回数が上限以上なら true
    //   ]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] bool exhausted() const;

    // {
    //   責務: [last_rejected_usi: 直前に拒否された候補の USI を返す]
    //   引数: [なし]
    //   戻り値: [
    //     直前拒否候補の USI。無ければ空文字
    //   ]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] const std::string& last_rejected_usi() const;

    // {
    //   責務: [rejection_count: 拒否された回数を返す]
    //   引数: [なし]
    //   戻り値: [
    //     拒否回数
    //   ]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] std::uint32_t rejection_count() const;

  private:
    std::uint32_t max_attempts_{0};
    std::uint32_t rejection_count_{0};
    std::string last_rejected_{};
};

// {
//   責務: [KadokaPlayer: 盤面の粗い候補から seed 付き乱数で 1 手を選ぶ、軽量な Player（段階 1）]
//   フィールド: [
//     config: 重みと上限の設定,
//     rng: seed から作る決定的な乱数生成器（呼び出し順で列が決まる）,
//     retry: 同一手番の拒否状態
//   ]
// }
class KadokaPlayer {
  public:
    // {
    //   責務: [KadokaPlayer: 設定と seed から、決定的な提案列を持つ Player を作る]
    //   引数: [
    //     config: 重みと上限の設定（重みは 0 以上の有限値。違反は std::invalid_argument）,
    //     seed: 乱数の seed
    //   ]
    //   戻り値: [なし]
    //   副作用: なし
    //   エラー: 重みが負または非有限、または上限が 0 の場合 std::invalid_argument
    // }
    KadokaPlayer(KadokaConfig config, std::uint64_t seed);

    // {
    //   責務: [propose: 現在の観測から 1 手を提案する。直前拒否候補は除外する]
    //   処理: [
    //     1 観測の sfen を Position にする。手番が観測と違えば拒否する,
    //     2 手番の玉が無ければ終局として nullopt を返す,
    //     3 上限に達していれば legal_fallback から選ぶ。無ければ投了する,
    //     4 候補を作り、重み付き和に seed 付きの揺れを足す,
    //     5 直前拒否候補を除いた中で最大の候補を選ぶ（同点は乱数で決める）,
    //     6 理由コードを付けて返す
    //   ]
    //   引数: [
    //     observation: 公開された対局観測（sfen と手番）,
    //     legal_fallback: 上限到達時に使う合法手の USI 列（呼び出し側が Core から渡す。無ければ nullptr）
    //   ]
    //   戻り値: [
    //     提案。手番の玉が無い局面は nullopt
    //   ]
    //   副作用: 乱数の内部状態を進める
    //   エラー: sfen が不正、または observation の手番と sfen の手番が違う場合 std::invalid_argument
    // }
    [[nodiscard]] std::optional<KadokaChoice> propose(const runtime::PlayerObservation& observation,
                                                      const std::vector<std::string>* legal_fallback = nullptr);

    // {
    //   責務: [report: Core が返した結果を再試行状態へ反映する]
    //   引数: [
    //     proposed: 直前に propose が返した提案,
    //     result: Core の判定結果（Accepted なら再試行状態を空へ、Illegal なら拒否として記録）
    //   ]
    //   戻り値: [なし]
    //   副作用: 再試行状態を変更する。投了や空の提案は無視する
    //   エラー: なし
    // }
    void report(const KadokaChoice& proposed, const runtime::ActionResult& result);

    // {
    //   責務: [retry_state: 同一手番の再試行状態を読み取り専用で返す]
    //   引数: [なし]
    //   戻り値: [
    //     再試行状態への参照
    //   ]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] const KadokaRetryState& retry_state() const;

  private:
    KadokaConfig config_{};
    std::mt19937_64 rng_;
    KadokaRetryState retry_;
};

// {
//   責務: [adjust_config_from_league: league の結果から揺れの幅を 1 回分だけ調整した設定を返す。段階 1 の更新関数の入口]
//   処理: [
//     1 対局数が 0 なら設定を変えず返す,
//     2 勝率（勝ち + 引き分けの半分）を求める,
//     3 勝率が目標より高ければ揺れの幅を増やし、低ければ減らす（盤面評価は変えない）,
//     4 揺れの幅を 0 から上限の範囲に収める
//   ]
//   引数: [
//     current: 現在の設定,
//     summary: league の集計,
//     target_win_rate: 目標勝率（0 から 1 の有限値）
//   ]
//   戻り値: [
//     更新後の設定。noise_weight 以外は変えない
//   ]
//   副作用: なし
//   エラー: 目標勝率が範囲外または非有限の場合 std::invalid_argument
//   補足: 学習率 16 と揺れの上限 64 は #216 の仮の値。league を繰り返して決める
// }
KadokaConfig adjust_config_from_league(const KadokaConfig& current, const LeagueSummary& summary,
                                       double target_win_rate);

} // namespace kadoka::obake_kadoka
