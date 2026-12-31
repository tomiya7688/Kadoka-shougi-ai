#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::night_ghost {

/* {
  "責務": "[NightGhostConfig: 夜おばけなな の昼夜周期・初期位相・seed・捕獲優先の有無を保持する]",
  "フィールド": "[period_turns: 夜または昼が続く自分の着手数（既定5。周期は暫定で #467）] [phase_offset_turns: 初期位相をずらす自分の着手数] [start_with_night: 初期の自分の着手を夜にするか] [seed: 同順位の選択に使う seed] [prefer_captures: 同じ昼夜の優先度の中で捕獲を先に選ぶか（既定 false）]",
  "補足": "[周期・位相・台詞・捕獲優先は #467 の未確定の提案。既定値は設定で変えられる]"
} */
struct NightGhostConfig {
    unsigned period_turns{5};
    unsigned phase_offset_turns{0};
    bool start_with_night{true};
    std::uint64_t seed{0};
    bool prefer_captures{false};
};

/* {
  "責務": "[Phase: 自分の着手数から決まる夜と昼の状態を表す]",
  "補足": "[Night は駒が住処から出る行動、Day は住処へ帰る行動を優先する]"
} */
enum class Phase : std::uint8_t { Night, Day };

/* {
  "責務": "[MoveReason: 選んだ手が優先された理由を表す。行動ログと台詞の元になる]",
  "補足": "[FallbackNoPreferred は目的に合う合法手が無かったため、合法手から同順位で選んだことを表す]"
} */
enum class MoveReason : std::uint8_t { NightOutward, NightForward, DayHomeward, FallbackNoPreferred };

/* {
  "責務": "[PieceIdentity: 対局内で追跡する1個の駒の識別情報と現在の位置を保持する]",
  "フィールド": "[id: 追跡ID（配列の添字と一致）] [owner: 所有する手番] [home: 住処の升（初期配置の升、または打った升）] [square: 盤上の現在の升（捕獲で消えた場合は空）] [alive: 捕獲されていなければ true]",
  "補足": "[成りではIDを変えない。捕獲された駒のIDは終了し、再利用しない]"
} */
struct PieceIdentity {
    int id{-1};
    shogi::Color owner{shogi::Color::Black};
    shogi::Square home{};
    std::optional<shogi::Square> square{};
    bool alive{true};
};

/* {
  "責務": "[TrackerState: 履歴から再構成した駒の追跡状態を保持する。探索中はコピーだけを扱う]",
  "フィールド": "[pieces: 全IDの駒（添字がIDと一致）] [occupant: 81升ごとの盤上の駒のID（空は -1）] [own_turns: 手番ごとの着手数]",
  "補足": "[履歴だけから作るため、対局ごとの状態リセットは履歴の長さで決まる]"
} */
struct TrackerState {
    std::vector<PieceIdentity> pieces{};
    std::array<int, 81> occupant{};
    std::array<unsigned, 2> own_turns{};
};

/* {
  "責務": "[MoveDecision: 1手の選択結果と行動ログの要素を保持する]",
  "フィールド": "[move: 選んだ合法手] [phase: 選択時の昼夜] [own_turn: 選択時の手番の着手数] [reason: 優先理由] [piece_id: 動かした駒のID（打ち・追跡外は空）] [legal_count: 合法手の数] [tie_count: 最高評価で並んだ手の数]",
  "補足": "[台詞は speech_for で phase と reason から決める]"
} */
struct MoveDecision {
    shogi::Move move{};
    Phase phase{Phase::Night};
    unsigned own_turn{0};
    MoveReason reason{MoveReason::FallbackNoPreferred};
    std::optional<int> piece_id{};
    std::size_t legal_count{0};
    std::size_t tie_count{0};
};

/* {
  "責務": "[validate_config: 昼夜設定が使える値か検査する]",
  "引数": "[config: 検査する設定]",
  "戻り値": "[なし。不正なら例外を投げる]",
  "処理": "[1: period_turns が 0 なら不正とする]",
  "エラー": "[period_turns が 0 なら std::invalid_argument]"
} */
void validate_config(const NightGhostConfig& config);

/* {
  "責務": "[phase_of: 自分の着手数から昼夜を決める]",
  "引数": "[config: 昼夜の周期と位相の設定] [own_turn: 手番の着手数（対局開始からの自分の着手数）]",
  "戻り値": "[夜なら Phase::Night、昼なら Phase::Day]",
  "処理": "[1: 設定を検査する 2: (own_turn + phase_offset_turns) を period_turns で割り、奇偶で夜昼を決める 3: start_with_night が false なら夜昼を入れ替える]",
  "エラー": "[period_turns が 0 なら std::invalid_argument]"
} */
[[nodiscard]] Phase phase_of(const NightGhostConfig& config, unsigned own_turn);

/* {
  "責務": "[track_pieces: 対局履歴から駒の追跡IDを再構成する]",
  "引数": "[history: 初期局面から現在局面までの局面列（末尾が現在局面）]",
  "戻り値": "[追跡状態。初期配置の駒は出発升を住処とする]",
  "処理": "[1: 先頭局面の駒にIDと住処を割り当てる 2: 連続する局面の組から合法手を1つ特定する 3: 捕獲はIDを終了し、打ちは打った升を住処とする新IDにする 4: 成りと移動は同じIDを保つ]",
  "エラー": "[履歴が空、または連続する局面の組が合法手で結ばれない場合は std::invalid_argument]",
  "補足": "[履歴は借用し、変更しない]"
} */
[[nodiscard]] TrackerState track_pieces(std::span<const shogi::Position> history);

/* {
  "責務": "[decide_move: 夜昼の規則と駒の住処から、局面の合法手を1つ選ぶ]",
  "引数": "[position: 手を選ぶ局面] [history: 対局の局面履歴（末尾が position と一致）] [config: 昼夜の設定]",
  "戻り値": "[選んだ手と行動ログの要素]",
  "処理": "[1: 設定と履歴を検査し、駒の追跡状態を作る 2: 自分の着手数から昼夜を決める 3: 各合法手に、住処からの距離と前進の変化で優先値を付ける 4: 最高の優先値の手から seed で同順位の手を1つ選ぶ 5: 優先値が0なら理由を FallbackNoPreferred とする]",
  "エラー": "[設定・履歴が不正、または合法手が無い場合は std::invalid_argument]",
  "副作用": "[なし。履歴と局面は読み取るだけ]"
} */
[[nodiscard]] MoveDecision decide_move(const shogi::Position& position, std::span<const shogi::Position> history,
                                       const NightGhostConfig& config);

/* {
  "責務": "[speech_for: 昼夜と理由から表示用の台詞を決める（案。未確定）]",
  "引数": "[phase: 昼夜] [reason: 優先理由]",
  "戻り値": "[UTF-8の台詞。夜は「おそとにいくの」、昼の帰宅は「おうちにかえるの」、帰れない時は「かえれない……」]",
  "処理": "[1: 夜は外出の台詞を返す 2: 昼は理由が帰宅なら帰宅の台詞、そうでなければ帰れない台詞を返す]",
  "補足": "[台詞は #467 の未確定の提案]"
} */
[[nodiscard]] std::string speech_for(Phase phase, MoveReason reason);

/* {
  "責務": "[action_log_line: 1手の行動ログを1行の文字列にする]",
  "引数": "[decision: 記録する選択結果]",
  "戻り値": "[night_ghost phase=... own_turn=... piece=... reason=... legal=... ties=... の1行]",
  "処理": "[1: 各項目を固定の名前で並べる 2: 駒がない時は piece=none とする]"
} */
[[nodiscard]] std::string action_log_line(const MoveDecision& decision);

/* {
  "責務": "[NightGhostEngine: 夜おばけなな を Core の Engine として動かす。履歴を毎回読み直す]",
  "フィールド": "[config_: 昼夜の設定（探索中に変えない）]",
  "補足": "[探索器の内部状態は持たない。対局ごとのリセットは履歴の長さで決まる]"
} */
class NightGhostEngine final : public shogi::Engine {
  public:
    /* {
      "責務": "[NightGhostEngine: 設定を受け取り探索器を作る]",
      "引数": "[config: 昼夜の設定]",
      "処理": "[1: 設定を検査して保持する]",
      "エラー": "[設定が不正なら std::invalid_argument]"
    } */
    explicit NightGhostEngine(NightGhostConfig config);

    /* {
      "責務": "[name: 探索器の名前を返す]",
      "戻り値": "[night_ghost]"
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": "[search: 履歴なしの局面を対局の開始として扱って手を選ぶ]",
      "引数": "[position: 手を選ぶ局面] [limits: 制限（この探索器では使わない）]",
      "戻り値": "[選んだ手を含む探索結果。info に行動ログを入れる]",
      "処理": "[1: 局面だけを履歴にする 2: 履歴つきの search へ委譲する]"
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /* {
      "責務": "[search: 履歴つき探索要求を処理する]",
      "引数": "[request: 局面・制限・履歴]",
      "戻り値": "[選んだ手を含む探索結果。nodes は合法手の数、info は行動ログ]",
      "処理": "[1: 履歴の末尾と局面の一致を検査する 2: decide_move で手を選ぶ 3: 結果を作る]",
      "エラー": "[履歴が空、末尾が局面と一致しない、または合法手が無い場合は std::invalid_argument]"
    } */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    using shogi::Engine::search;

    /* {
      "責務": "[history_aware: 履歴を使うため true を返す]",
      "戻り値": "[true]"
    } */
    [[nodiscard]] bool history_aware() const override;

  private:
    NightGhostConfig config_;
};

/* {
  "責務": "[make_night_ghost_participant: 夜おばけなな の競技個体（ID付き）を作る]",
  "引数": "[config: 登録する昼夜設定]",
  "戻り値": "[kind=experimental、family=night_ghost、layer=raw、model_id=night_ghost の個体。各 config hash は設定から計算する]",
  "処理": "[1: 設定を検査する 2: 設定の内容から search_config_hash を計算する 3: participant_id で ID を作る]",
  "エラー": "[設定が不正なら std::invalid_argument]"
} */
[[nodiscard]] best::Participant make_night_ghost_participant(const NightGhostConfig& config);

/* {
  "責務": "[register_night_ghost_participant: 夜おばけなな の個体を ParticipantRegistry へ登録する]",
  "引数": "[registry: 登録先] [config: 登録する昼夜設定]",
  "戻り値": "[登録した個体の ParticipantId]",
  "処理": "[1: make_night_ghost_participant で個体を作る 2: register_participant で登録する]",
  "副作用": "[registry に個体を1件追加する]",
  "エラー": "[設定が不正、または同じIDの登録済みは std::invalid_argument]"
} */
best::ParticipantId register_night_ghost_participant(best::ParticipantRegistry& registry,
                                                     const NightGhostConfig& config);

} // namespace kadoka::night_ghost
