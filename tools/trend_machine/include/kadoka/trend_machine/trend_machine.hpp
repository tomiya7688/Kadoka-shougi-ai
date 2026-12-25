#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::shogi::trend_machine {

/*
{
  "責務": { "TrendScope": "最新の相手着手を引く範囲を表す。Global は全対戦相手を1つの時系列として扱い、PerOpponent は相手ごとに別々の最新を保つ" },
  "補足": [
    "Global が official v0（TREND_LATEST）、PerOpponent は研究用（TREND_PER_OPPONENT、Issue #415）",
    "どちらも局面は完全一致（Exact match）だけで引く"
  ]
}
*/
enum class TrendScope : std::uint8_t {
    Global,
    PerOpponent,
};

/*
{
  "責務": { "TrendObservation": "対戦相手が実際に指した1手の観測を保持する。append-only ログの1行に当たる" },
  "フィールド": {
    "position_key": "観測時の局面（指す前の局面）の PositionKey。canonical_position_key の結果",
    "move": "相手が指した合法手（観測時に Core の合法手と照合済み）",
    "sequence_id": "DB 内で単調増加する順序番号。最新性の正本であり、timestamp は使わない（1 から始まる）",
    "opponent_id": "相手の識別子。由来であり検索の必須キーではない（Global では参照しない）",
    "source_game_id": "観測元の対局識別子。監査と再現に使う"
  },
  "補足": ["sequence_id は TrendMemory::observe が割り当てる。外部から作る場合は replay で検証される"]
}
*/
struct TrendObservation {
    std::string position_key{};
    Move move{};
    std::uint64_t sequence_id{0};
    std::string opponent_id{};
    std::string source_game_id{};
};

/*
{
  "責務": { "選択理由の定数": "TrendSelection::reason と統計関数で同じ文字列を使うための定数（Issue #415）" },
  "補足": [
    "kTrendHitReason は完全一致の最新手を指した場合、kRandomUnobservedReason は未観測の局面、kRandomIllegalLatestReason は最新手が現局面で不合法な場合"
  ]
}
*/
inline constexpr std::string_view kTrendHitReason = "trend_hit";
inline constexpr std::string_view kRandomUnobservedReason = "random_unobserved";
inline constexpr std::string_view kRandomIllegalLatestReason = "random_illegal_latest";

/*
{
  "責務": { "TrendSelection": "1回の着手選択の結果と、その根拠（診断用）を保持する" },
  "フィールド": {
    "move": "選んだ合法手。Core の合法手生成の要素と一致する",
    "reason": "選択理由。trend_hit（完全一致の最新手を指した）、random_unobserved（未観測の局面）、random_illegal_latest（最新手が現局面で不合法）のいずれか",
    "trend_age_sequence": "最新観測からの sequence 差（TrendAge の診断値）。最新手が無いときは nullopt"
  },
  "補足": ["最新性だけで選ぶ。勝率・評価値・探索深さは選択に使わない"]
}
*/
struct TrendSelection {
    Move move{};
    std::string reason{};
    std::optional<std::uint64_t> trend_age_sequence{};
};

/*
{
  "責務": { "canonical_position_key": "盤面・手番・持ち駒から、Exact match 用の正準な局面キーを作る" },
  "処理": [
    "81 マスを順に、空なら 0、駒なら種類と先後の記号を書く",
    "手番と先手・後手の持ち駒を続けて書く",
    "手数（ply）は含めない。同じ盤面・手番・持ち駒なら同じキーになる"
  ],
  "引数": { "position": "キーを作る局面" },
  "戻り値": { "key": "正準化された局面キー" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": ["空マスの色は比べない（Piece の色は空マスでは意味を持たないため）"]
}
*/
[[nodiscard]] std::string canonical_position_key(const Position& position);

/*
{
  "責務": { "same_move": "2つの指し手が同一かを判定する" },
  "処理": ["移動元（打ちなら空）、移動先、打つ駒、成りの有無を比べる"],
  "引数": {
    "lhs": "比較する一方の指し手",
    "rhs": "比較するもう一方の指し手"
  },
  "戻り値": { "same": "4 項目が一致すれば true" }
}
*/
[[nodiscard]] bool same_move(const Move& lhs, const Move& rhs);

/*
{
  "責務": { "TrendMemory": "相手の着手を append-only ログに追記し、局面ごとの最新観測を索引として保つ永続 DB の本体" },
  "処理": [
    "observe で、局面の合法手に含まれる着手だけを受け付け、sequence_id を割り当ててログへ追記する",
    "同時に、全対戦相手の最新（Global）と相手ごとの最新（PerOpponent）の索引を更新する",
    "latest は完全一致の局面だけを引く。索引は追記の都度更新し、ログから replay で同じ索引を再構築できる"
  ],
  "フィールド": {
    "log_": "観測の append-only ログ。sequence_id の昇順",
    "global_latest_": "PositionKey から全相手横断の最新観測への索引",
    "opponent_latest_": "（PositionKey, opponent_id）から相手ごとの最新観測への索引",
    "next_sequence_": "次に割り当てる sequence_id"
  },
  "補足": [
    "局面の合法性は Core の generate_legal_moves だけで判定し、AI 側で再実装しない",
    "LIVE_TREND（観測を即時反映）はこの DB が直接行う。GAME_COMMIT（対局終了時に反映）は TrendGameCommitBuffer が保留と確定を行う（Issue #415）"
  ]
}
*/
class TrendMemory {
  public:
    /*
    {
      "責務": { "observe": "相手が局面で指した手を観測としてログへ追記し、索引を更新する" },
      "処理": [
        "局面の合法手から move と一致するものを探す",
        "一致しなければ不正として例外を投げ、DB を変更しない",
        "PositionKey と sequence_id を付けて追記し、Global と PerOpponent の索引を更新する"
      ],
      "引数": {
        "position": "相手が指す前の局面",
        "move": "相手が指した手",
        "opponent_id": "相手の識別子",
        "source_game_id": "観測元の対局識別子"
      },
      "戻り値": { "sequence_id": "割り当てた順序番号" },
      "副作用": { "log_・索引・next_sequence_": "観測1件分だけ更新される" },
      "エラー": { "std::invalid_argument": "move が局面の合法手に無い" }
    }
    */
    std::uint64_t observe(const Position& position, const Move& move, std::string_view opponent_id,
                          std::string_view source_game_id);

    /*
    {
      "責務": { "latest": "局面が完全一致する観測のうち最新のものを引く" },
      "処理": [
        "局面から PositionKey を作る",
        "Global なら全相手横断の最新、PerOpponent なら（局面, opponent_id）の最新を索引から引く"
      ],
      "引数": {
        "position": "現在の局面",
        "scope": "引く範囲",
        "opponent_id": "PerOpponent のときの相手。Global では参照しない"
      },
      "戻り値": { "observation": "最新観測。未観測なら nullopt" },
      "副作用": { "なし": "DB は変更しない" }
    }
    */
    [[nodiscard]] std::optional<TrendObservation> latest(const Position& position, TrendScope scope,
                                                         std::string_view opponent_id) const;

    /*
    {
      "責務": { "history": "局面が完全一致する全観測（全相手横断）を、sequence_id 昇順で返す（TrendHistory の同一局面履歴。Issue #415）" },
      "処理": [
        "局面から PositionKey を作り、同じ局面に対応するログの位置を索引から引く",
        "位置の順に観測を複製して返す。ログは sequence_id 昇順のため、戻り値も昇順になる"
      ],
      "引数": { "position": "現在の局面" },
      "戻り値": { "observations": "同一局面の観測列。未観測なら空" },
      "副作用": { "なし": "DB は変更しない" },
      "補足": [
        "相手別の履歴は、戻り値を opponent_id で絞って得る（PerOpponent の専用索引は持たない）",
        "局面の完全一致だけを見る。類似局面の検索はしない（Issue #415 の Exact match only）"
      ]
    }
    */
    [[nodiscard]] std::vector<TrendObservation> history(const Position& position) const;

    /*
    {
      "責務": { "observation_count": "ログに保持している観測の件数を返す" },
      "戻り値": { "count": "観測件数" }
    }
    */
    [[nodiscard]] std::size_t observation_count() const noexcept;

    /*
    {
      "責務": { "position_count": "Global の索引にある局面数を返す（DBPositionCount の診断値）" },
      "戻り値": { "count": "観測された異なる PositionKey の件数" }
    }
    */
    [[nodiscard]] std::size_t position_count() const noexcept;

    /*
    {
      "責務": { "max_sequence_id": "割り当て済みの最大の sequence_id を返す。観測が無ければ 0" },
      "戻り値": { "sequence_id": "最大の sequence_id" }
    }
    */
    [[nodiscard]] std::uint64_t max_sequence_id() const noexcept;

    /*
    {
      "責務": { "log": "append-only ログを読み取り専用で返す（監査・snapshot 用）" },
      "戻り値": { "observations": "sequence_id 昇順の観測列" }
    }
    */
    [[nodiscard]] const std::vector<TrendObservation>& log() const noexcept;

    /*
    {
      "責務": { "replay": "保存されていた観測列から、同じ索引を持つ DB を再構築する（snapshot の再現に使う）" },
      "処理": [
        "sequence_id で安定ソートし、順序番号が 0 や重複なら不正として例外を投げる",
        "ソート済みの列を追記順として索引を作り直す",
        "次の sequence_id は最後の値の次にする"
      ],
      "引数": { "observations": "保存されていた観測列。順不同でもよい" },
      "戻り値": { "memory": "再構築された DB" },
      "エラー": { "std::invalid_argument": "sequence_id が 0 または重複している" }
    }
    */
    [[nodiscard]] static TrendMemory replay(std::vector<TrendObservation> observations);

    /*
    {
      "責務": { "snapshot_upto": "指定の sequence_id 以下の観測だけを持つ DB を作る。過去時点の再現で、未来の観測を混ぜないために使う（Issue #415 の Snapshot / replay）" },
      "処理": [
        "log_ のうち sequence_id が max_sequence_id 以下のものを、追記順を保ったまま集める",
        "集めた観測を replay して索引を作り直す"
      ],
      "引数": { "max_sequence_id": "含める最大の sequence_id。0 なら観測を含まない空の DB" },
      "戻り値": { "memory": "過去時点の観測だけを持つ新しい DB" },
      "副作用": { "なし": "元の DB は変更しない" },
      "補足": ["戻り値の max_sequence_id() は、含まれた観測の最大値になる（観測が無ければ 0）"]
    }
    */
    [[nodiscard]] TrendMemory snapshot_upto(std::uint64_t max_sequence_id) const;

  private:
    /*
    {
      "責務": { "index_observation": "log_ の末尾に追加済みの1件を、Global・PerOpponent・同一局面履歴の索引へ反映する" },
      "処理": [
        "PositionKey で Global の最新と履歴の位置を更新する",
        "（PositionKey, opponent_id）で PerOpponent の最新を更新する"
      ],
      "引数": { "observation": "log_ の末尾に既に追加した観測。sequence_id は既存より大きいこと" },
      "副作用": {
        "global_latest_・opponent_latest_": "同じ局面の既存より新しい観測で置き換える",
        "history_index_": "log_ の末尾の位置（size - 1）を局面の履歴に追加する"
      },
      "補足": ["log_ に追加する前に呼ぶと、履歴の位置がずれるため呼んではならない"]
    }
    */
    void index_observation(const TrendObservation& observation);

    std::vector<TrendObservation> log_{};
    std::map<std::string, TrendObservation> global_latest_{};
    std::map<std::pair<std::string, std::string>, TrendObservation> opponent_latest_{};
    std::map<std::string, std::vector<std::size_t>> history_index_{};
    std::uint64_t next_sequence_{1};
};

/*
{
  "責務": { "select_trend_move": "最新の相手着手を指す。最新が無い・現局面で不合法なら seed 付きの一様ランダムで合法手を選ぶ" },
  "処理": [
    "合法手を Core の generate_legal_moves で得る。無ければ例外を投げる",
    "完全一致の最新観測があり、その手が合法手に含まれるなら、その手を trend_hit として返す",
    "最新観測はあるが合法手に無いなら random_illegal_latest、無ければ random_unobserved として一様ランダムに選ぶ",
    "乱数は seed から毎回作り直すため、同じ入力なら同じ手を返す（棄却サンプリングで偏りを避ける）"
  ],
  "引数": {
    "position": "現在の局面",
    "memory": "参照する DB",
    "scope": "最新を引く範囲",
    "opponent_id": "PerOpponent のときの相手",
    "seed": "ランダム選択の種。参加者の識別子に含めて再現可能にする"
  },
  "戻り値": { "selection": "選んだ手と理由、TrendAge の診断値" },
  "副作用": { "なし": "DB と局面は変更しない" },
  "エラー": { "std::invalid_argument": "局面に合法手が無い" }
}
*/
[[nodiscard]] TrendSelection select_trend_move(const Position& position, const TrendMemory& memory, TrendScope scope,
                                               std::string_view opponent_id, std::uint64_t seed);

/*
{
  "責務": { "TrendPositionStatistics": "同一局面の観測履歴から求める研究指標（診断用）を保持する" },
  "フィールド": {
    "observation_count": "履歴の観測件数（Issue #415 の ObservationCount の局所値）",
    "change_count": "隣り合う観測で最新手が変わった回数（TrendChangeCount）。初回の観測は変化に数えない",
    "unique_move_count": "履歴に現れた異なる手の数（UniqueTrendMoves）",
    "current_run_length": "末尾から連続して最新と同じ手が続く観測件数（TrendLifetime の暫定値。Issue #415 に式の定義なし）",
    "volatility": "遷移（観測件数 - 1）のうち最新手が変わった割合（TrendVolatility の暫定値。Issue #415 に式の定義なし）。0 件・1 件は 0"
  },
  "補足": ["暫定値の式は Issue #415 の仕様不足のため、設計書の未解決事項に記録する"]
}
*/
struct TrendPositionStatistics {
    std::size_t observation_count{0};
    std::size_t change_count{0};
    std::size_t unique_move_count{0};
    std::size_t current_run_length{0};
    double volatility{0.0};
};

/*
{
  "責務": { "position_trend_statistics": "同一局面の観測履歴から研究指標を求める純粋関数（Issue #415 の TrendChangeCount・UniqueTrendMoves・TrendLifetime・TrendVolatility）" },
  "処理": [
    "先頭から順に、隣り合う観測の手が違う回数を変化回数として数える",
    "異なる手の数を same_move で数える",
    "末尾から、末尾の手と同じ手が続く件数を数える",
    "変化回数を（観測件数 - 1）で割って volatility を求める。観測が 1 件以下なら 0"
  ],
  "引数": { "history": "同一局面の観測列。sequence_id 昇順であること（TrendMemory::history の戻り値）" },
  "戻り値": { "statistics": "求めた指標。空の履歴なら全て 0" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "sequence_id が昇順でない、または重複している" }
}
*/
[[nodiscard]] TrendPositionStatistics position_trend_statistics(const std::vector<TrendObservation>& history);

/*
{
  "責務": { "TrendSelectionStatistics": "一連の着手選択の結果から、命中率と fallback 率を保持する（Issue #415 の ExactTrendHitRate・RandomFallbackRate）" },
  "フィールド": {
    "selection_count": "集計した選択の件数",
    "trend_hit_count": "trend_hit の件数",
    "random_fallback_count": "random_unobserved と random_illegal_latest の件数",
    "exact_hit_rate": "trend_hit の割合。件数 0 のときは 0",
    "random_fallback_rate": "fallback の割合。件数 0 のときは 0"
  }
}
*/
struct TrendSelectionStatistics {
    std::size_t selection_count{0};
    std::size_t trend_hit_count{0};
    std::size_t random_fallback_count{0};
    double exact_hit_rate{0.0};
    double random_fallback_rate{0.0};
};

/*
{
  "責務": { "summarize_selections": "選択理由の列から命中率と fallback 率を求める純粋関数" },
  "処理": [
    "reason が kTrendHitReason なら命中、kRandomUnobservedReason か kRandomIllegalLatestReason なら fallback として数える",
    "割合は件数で割る。件数 0 のときは 0 を返し、0 除算を避ける"
  ],
  "引数": { "selections": "select_trend_move の結果の列" },
  "戻り値": { "statistics": "件数と割合" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "未知の選択理由が含まれる" }
}
*/
[[nodiscard]] TrendSelectionStatistics summarize_selections(const std::vector<TrendSelection>& selections);

/*
{
  "責務": { "TrendMachineConfig": "Trend Machine の選択範囲・相手・乱数の種を保持する" },
  "フィールド": {
    "scope": "最新を引く範囲。既定は Global（official v0）",
    "opponent_id": "PerOpponent で引く相手。Global では使わない",
    "seed": "ランダム選択の種。既定の 1 は暫定値（Issue #415 の seed 設計で決める）"
  }
}
*/
struct TrendMachineConfig {
    TrendScope scope{TrendScope::Global};
    std::string opponent_id{};
    std::uint64_t seed{1};
};

/*
{
  "責務": { "PendingObservation": "GAME_COMMIT 用に、対局中に観測した相手の1手を保留する。確定までは DB に入らない" },
  "フィールド": {
    "position": "相手が指す前の局面の複製。確定時に observe へ渡す",
    "move": "相手が指した合法手（保留時に合法性を照合済み）",
    "opponent_id": "相手の識別子。由来であり検索の必須キーではない"
  }
}
*/
struct PendingObservation {
    Position position;
    Move move{};
    std::string opponent_id{};
};

/*
{
  "責務": { "TrendGameCommitBuffer": "GAME_COMMIT の保留所。対局ごとに相手の着手を溜め、対局終了時にまとめて DB へ確定する" },
  "処理": [
    "stage で合法性を照合してから対局 ID ごとの保留列へ積む。不正な手は例外で拒否し、保留を変えない",
    "commit_game で対局の保留列を記録順に TrendMemory::observe へ渡し、保留列を空にする",
    "確定の順は commit_game の呼び出し順になり、sequence_id もその順で割り当たる（並列対局でも呼び出し順を再現すれば決定論）"
  ],
  "フィールド": {
    "pending_": "対局 ID から保留中の観測列（記録順）への対応"
  },
  "補足": [
    "保留中の観測は DB に無いため、同じ対局中の再出現には使われない（LIVE_TREND との違い）",
    "対局を破棄する経路は未定義のため、確定されない保留は残る（対局ハーネスの仕様で決める）"
  ]
}
*/
class TrendGameCommitBuffer {
  public:
    /*
    {
      "責務": { "stage": "相手の着手を対局の保留列へ積む（DB へは入れない）" },
      "処理": [
        "局面の合法手に move と一致するものが無ければ std::invalid_argument を投げ、保留を変えない",
        "一致した合法手と局面の複製を対局 ID の保留列の末尾へ積む"
      ],
      "引数": {
        "game_id": "対局の識別子",
        "position": "相手が指す前の局面",
        "move": "相手が指した手",
        "opponent_id": "相手の識別子"
      },
      "副作用": { "pending_": "対局 ID の保留列に1件追加される" },
      "エラー": { "std::invalid_argument": "move が局面の合法手に無い" }
    }
    */
    void stage(std::string_view game_id, const Position& position, const Move& move, std::string_view opponent_id);

    /*
    {
      "責務": { "commit_game": "対局の保留を記録順に DB へ確定し、その対局の保留を空にする" },
      "処理": [
        "対局 ID の保留列を先頭から順に TrendMemory::observe へ渡す",
        "確定後に対局 ID の保留列を削除する"
      ],
      "引数": {
        "memory": "確定先の DB",
        "game_id": "確定する対局の識別子"
      },
      "戻り値": { "committed": "確定した観測の件数。保留が無い対局なら 0" },
      "副作用": { "memory": "観測が記録順に追記される", "pending_": "対局 ID の保留を削除する" }
    }
    */
    std::size_t commit_game(TrendMemory& memory, std::string_view game_id);

    /*
    {
      "責務": { "pending_count": "対局の保留中の観測件数を返す" },
      "引数": { "game_id": "対局の識別子" },
      "戻り値": { "count": "保留中の件数。保留が無ければ 0" }
    }
    */
    [[nodiscard]] std::size_t pending_count(std::string_view game_id) const;

  private:
    std::map<std::string, std::vector<PendingObservation>, std::less<>> pending_{};
};

/*
{
  "責務": { "kPureLatestOpponentMoveName など": "Issue #415 の Pure / Reference 名を文字列定数として保持する" },
  "補足": [
    "pure_latest_opponent_move_v1 は TrendMachineEngine の名前。残り3つは対局ハーネス（LIVE / GAME_COMMIT / PER_OPPONENT）の設定名で、対局ハーネス未実装のため参照のみ",
    "GUI（Trend Dashboard）は Issue #415 の仕様不足のため未実装"
  ]
}
*/
inline constexpr std::string_view kPureLatestOpponentMoveName = "pure_latest_opponent_move_v1";
inline constexpr std::string_view kPureTrendLiveWriteName = "pure_trend_live_write_v1";
inline constexpr std::string_view kPureTrendGameCommitName = "pure_trend_game_commit_v1";
inline constexpr std::string_view kPurePerOpponentLatestName = "pure_per_opponent_latest_v1";

/*
{
  "責務": { "make_trend_machine_participant": "Registry に登録する pure_latest_opponent_move_v1 の個体を作る（Issue #415 の Pure/Reference 登録）" },
  "処理": [
    "family に kPureLatestOpponentMoveName、kind に classical、layer に raw、model_id に trend_machine を設定する",
    "scope・opponent_id・seed から search_config_hash を作る。limit と orchestrator は使わないため固定値の hash を入れる",
    "participant_id で個体 ID を計算する"
  ],
  "引数": { "config": "登録する設定（選択範囲・相手・乱数の種）" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" },
  "副作用": { "なし": "DB や設定は変更しない" },
  "補足": [
    "DB のスナップショット ID（max_sequence_id・schema_version・ruleset）は個体 ID に含めていない。schema_version と ruleset の定義が仕様不足のため（Issue #415）",
    "観測 DB を使う対局では、この個体 ID だけでは過去時点の再現が決まらない"
  ]
}
*/
[[nodiscard]] kadoka::best::Participant make_trend_machine_participant(const TrendMachineConfig& config);

/*
{
  "責務": { "TrendMachineEngine": "DB の最新手を指す名前なしの Engine。探索はせず、履歴も使わない" },
  "処理": [
    "search で select_trend_move を呼び、選んだ手を best_move に入れる",
    "info に選択理由（trend_hit など）を書く。評価値・ノード数・深さは 0"
  ],
  "フィールド": {
    "memory_": "参照と観測追記を行う DB",
    "config_": "選択範囲・相手・乱数の種"
  },
  "補足": [
    "観測の書き込みは memory() で DB を取り出して observe する。対局ハーネス側の責務",
    "Registry 登録と対局ハーネスは未実装（Issue #415 の Pure/Reference と GUI）"
  ]
}
*/
class TrendMachineEngine final : public Engine {
  public:
    /*
    {
      "責務": { "TrendMachineEngine": "DB と設定を受けて Engine を作る" },
      "引数": {
        "memory": "参照する DB。所有権を移す",
        "config": "選択範囲・相手・乱数の種"
      }
    }
    */
    TrendMachineEngine(TrendMemory memory, TrendMachineConfig config);

    /*
    {
      "責務": { "name": "個体名を返す" },
      "戻り値": { "name": "pure_latest_opponent_move_v1（Issue #415 の Pure/Reference 名）" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "現局面で trend 選択を行い、選んだ手を返す" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限。本 Engine は使わない"
      },
      "戻り値": { "result": "best_move に選んだ手、info に選択理由を入れた結果" },
      "エラー": { "std::invalid_argument": "局面に合法手が無い" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "memory": "DB を書き換え可能な参照で返す（相手の着手を observe で書く経路）" },
      "戻り値": { "memory": "DB への参照" }
    }
    */
    [[nodiscard]] TrendMemory& memory() noexcept;

    /*
    {
      "責務": { "memory": "DB を読み取り専用の参照で返す" },
      "戻り値": { "memory": "DB への const 参照" }
    }
    */
    [[nodiscard]] const TrendMemory& memory() const noexcept;

  private:
    TrendMemory memory_;
    TrendMachineConfig config_;
};

} // namespace kadoka::shogi::trend_machine
