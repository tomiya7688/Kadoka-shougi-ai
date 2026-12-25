#pragma once

#include "kadoka/position.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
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
//   責務: [KadokaConfig: かどかの候補評価と再試行の数値を保持する。league の結果を見て手で決める。自動では変えない]
//   フィールド: [
//     material_weight: 取れる駒の駒価値に掛ける係数（既定 30。#216 の事前登録値）,
//     king_guard_weight: 指した後に玉の隣に見える自分の駒数に掛ける係数（既定 30。#216 の事前登録値）,
//     mobility_weight: 候補の駒の粗い機動性に掛ける係数（既定 4。#216 の事前登録値）,
//     noise_weight: seed 付き乱数の揺れ幅（既定 8。#216 の仮の初期値。手で決める。自動更新なし）,
//     many_places_threshold: many_places と判定する粗い機動性の下限（#216 の仮の初期値）,
//     max_attempts_per_turn: 同一手番で Kadoka が提案を試す上限（既定 3。#216 で決定）,
//     memory_weight: 一局の中で拒否された候補 1 回あたりの減点（既定 6。#216 の仮の初期値。league の結果で自動的には変えない）,
//     hypothesis_weight: 一局のルール仮説（駒種・相対方向・取る有無）の評価に掛ける係数（既定 6。#216 の仮の初期値。自動更新なし）,
//     distraction_rate: 1 手番で気散らし（みかん等）が起きる確率（既定 0.2。#216 の仮の初期値。手で決める。自動更新なし）,
//     distraction_budget_drop: 気散らしが起きた時に探索予算へ掛ける減少量（既定 0.1。#216 の仮の初期値）
//   ]
// }
struct KadokaConfig {
    double material_weight = 30.0;
    double king_guard_weight = 30.0;
    double mobility_weight = 4.0;
    double noise_weight = 8.0;
    std::uint32_t many_places_threshold = 4;
    std::uint32_t max_attempts_per_turn = 3;
    double memory_weight = 6.0;
    double hypothesis_weight = 6.0;
    double distraction_rate = 0.2;
    double distraction_budget_drop = 0.1;
};

// {
//   責務: [LeagueSummary: 1 つの設定で行った対局の集計を保持する。league の結果を手で設定へ反映する時の参照。自動では設定を変えない]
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
//     score: 駒損・玉の安全・機動性の重み付き和（乱数を含まない）,
//     hypothesis: ルール仮説の キー（駒種・相対方向・距離・取る有無）。拒否と受理の統計を引く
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
    std::string hypothesis;
};

// {
//   責務: [KadokaChoice: 1 手番の提案結果と、理由コードの列（Thought Trace の最小形）を保持する]
//   フィールド: [
//     action: 提案する PlayerAction（投了の場合は resign）,
//     usi: 提案した手の USI 表記（投了や終局の場合は空）,
//     reasons: 理由コードの列（selected_here, can_capture, many_places, legal_fallback, no_candidate, retry_exhausted）,
//     distraction: 今回の気散らしの理由コード（mikan, window, sound のいずれか。起きなければ空）,
//     budget_scale: 探索予算に掛ける倍率（気散らしが起きれば 1 から distraction_budget_drop を引いた値。通常は 1）,
//     hypothesis: 提案した手のルール仮説キー（合法手一覧からの提案は空）
//   ]
// }
struct KadokaChoice {
    runtime::PlayerAction action{};
    std::string usi;
    std::vector<std::string> reasons;
    std::string distraction;
    double budget_scale = 1.0;
    std::string hypothesis;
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
//   責務: [KadokaEpisodeMemory: 一局の中で拒否された候補と受理の回数を覚え、同じ拒否の繰り返しを減点する（段階 2）]
//   フィールド: [
//     rejected: USI ごとの拒否回数,
//     accepted_count: 受理された手の回数,
//     hypotheses: ルール仮説のキーごとの拒否回数と受理回数
//   ]
//   補足: 対局をまたいで持ち越さない。終局・新規対局では reset で完全に空へ戻す
// }
class KadokaEpisodeMemory {
  public:
    // {
    //   責務: [record_rejection: Core が拒否した候補を一局の記憶へ加える]
    //   引数: [
    //     usi: 拒否された候補の USI,
    //     hypothesis: 拒否された候補のルール仮説キー（空なら仮説は更新しない）
    //   ]
    //   戻り値: [なし]
    //   副作用: その USI の拒否回数を 1 増やし、仮説キーの拒否回数を 1 増やす
    //   エラー: なし
    // }
    void record_rejection(const std::string& usi, const std::string& hypothesis = "");

    // {
    //   責務: [record_acceptance: Core が受理した手を一局の記憶へ加える]
    //   引数: [
    //     usi: 受理された手の USI,
    //     hypothesis: 受理された手のルール仮説キー（空なら仮説は更新しない）
    //   ]
    //   戻り値: [なし]
    //   副作用: 受理回数を 1 増やし、仮説キーの受理回数を 1 増やす
    //   エラー: なし
    // }
    void record_acceptance(const std::string& usi, const std::string& hypothesis = "");

    // {
    //   責務: [hypothesis_score: ルール仮説の拒否と受理の回数から、粗い評価値を返す]
    //   引数: [
    //     hypothesis: 評価するルール仮説のキー
    //   ]
    //   戻り値: [
    //     (受理回数 - 拒否回数) / (1 + 受理回数 + 拒否回数)。未知のキーは 0。値は -1 より大きく 1 より小さい
    //   ]
    //   副作用: なし
    //   エラー: なし
    //   補足: 回数が増えるほど 0 から離れるが、有界なので一つの仮説が他の評価を支配しない
    // }
    [[nodiscard]] double hypothesis_score(const std::string& hypothesis) const;

    // {
    //   責務: [reset: 終局または新規対局で記憶を完全に空へ戻す]
    //   引数: [なし]
    //   戻り値: [なし]
    //   副作用: 拒否の記録と受理回数を消す
    //   エラー: なし
    // }
    void reset();

    // {
    //   責務: [penalty: 候補の拒否回数に応じた減点を返す]
    //   引数: [
    //     usi: 減点する候補の USI,
    //     weight: 拒否 1 回あたりの減点（memory_weight）
    //   ]
    //   戻り値: [
    //     weight に拒否回数を掛けた値（拒否が無ければ 0）
    //   ]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] double penalty(const std::string& usi, double weight) const;

    // {
    //   責務: [accepted_count: 受理された手の回数を返す]
    //   引数: [なし]
    //   戻り値: [受理回数]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] std::uint32_t accepted_count() const;

  private:
    // 仮説キーごとの拒否回数と受理回数
    struct HypothesisCounts {
        std::uint32_t rejected = 0;
        std::uint32_t accepted = 0;
    };

    std::map<std::string, std::uint32_t> rejected_{};
    std::uint32_t accepted_count_{0};
    std::map<std::string, HypothesisCounts> hypotheses_{};
};

// {
//   責務: [KadokaDistractionEvent: 1 手番の気散らしの有無と理由コードを保持する]
//   フィールド: [
//     active: 気散らしが起きたか,
//     code: 理由コード（mikan, window, sound のいずれか。起きなければ空）,
//     budget_scale: 探索予算に掛ける倍率
//   ]
// }
struct KadokaDistractionEvent {
    bool active = false;
    std::string code;
    double budget_scale = 1.0;
};

// {
//   責務: [KadokaDistraction: 気散らし（みかん等）の発生を seed 付きで決め、理由コードと予算の倍率を返す]
//   フィールド: [
//     rng: 手の選択の乱数とは別の seed から作る乱数（呼び出し回数で列が決まる）
//   ]
//   補足: 1 回の roll で必ず乱数を 2 個引く。手の選択には影響しない（presentation と decision を分ける）
// }
class KadokaDistraction {
  public:
    // {
    //   責務: [KadokaDistraction: seed から気散らしの乱数列を作る]
    //   引数: [
    //     seed: 気散らし専用の seed
    //   ]
    //   戻り値: [なし]
    //   副作用: なし
    //   エラー: なし
    // }
    explicit KadokaDistraction(std::uint64_t seed);

    // {
    //   責務: [roll: 1 手番ぶんの気散らしを決める]
    //   処理: [
    //     1 乱数を 2 個引く（1 個目で発生を決め、2 個目で理由を決める）,
    //     2 発生確率が distraction_rate 未満なら理由コードと予算倍率を作る
    //   ]
    //   引数: [
    //     config: distraction_rate と distraction_budget_drop を持つ設定
    //   ]
    //   戻り値: [気散らしの結果]
    //   副作用: 乱数の内部状態を進める
    //   エラー: 設定が不正な場合は std::invalid_argument
    // }
    [[nodiscard]] KadokaDistractionEvent roll(const KadokaConfig& config);

  private:
    std::mt19937_64 rng_;
};

// {
//   責務: [KadokaPlayer: 盤面の粗い候補から seed 付き乱数で 1 手を選ぶ、軽量な Player（段階 2）]
//   フィールド: [
//     config: 重みと上限の設定,
//     rng: seed から作る決定的な乱数生成器（呼び出し順で列が決まる）,
//     retry: 同一手番の拒否状態,
//     memory: 一局の記憶（拒否と受理の回数）,
//     distraction: 気散らしの発生（手の選択とは別の乱数）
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

    // {
    //   責務: [reset_episode: 終局または新規対局で一局の記憶と再試行の状態を空へ戻す]
    //   引数: [なし]
    //   戻り値: [なし]
    //   副作用: 記憶と拒否の状態を消す。乱数の列は変えない
    //   エラー: なし
    // }
    void reset_episode();

    // {
    //   責務: [episode_memory: 一局の記憶を読み取り専用で返す]
    //   引数: [なし]
    //   戻り値: [一局の記憶への参照]
    //   副作用: なし
    //   エラー: なし
    // }
    [[nodiscard]] const KadokaEpisodeMemory& episode_memory() const;

  private:
    KadokaConfig config_{};
    std::mt19937_64 rng_;
    KadokaRetryState retry_;
    KadokaEpisodeMemory memory_{};
    KadokaDistraction distraction_;
};

} // namespace kadoka::obake_kadoka
