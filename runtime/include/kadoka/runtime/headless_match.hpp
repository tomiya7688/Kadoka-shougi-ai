#pragma once

#include "kadoka/impasse.hpp"
#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/runtime/match_clock.hpp"
#include "kadoka/runtime/turn_runner.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::runtime {

enum class AutomaticImpasseRule : std::uint8_t {
    Disabled,
    Jsa500Moves,
};

/* {
  "責務": {"MatchLimits": "headless 対局の手番ごとの探索上限、時計、管理上の手数・再試行・キャンセルの設定をまとめる"},
  "フィールド": {
    "max_engine_attempts_per_turn": "1手番で Engine::search を呼ぶ上限。std::nullopt は無制限、0 は直ちに停止",
    "max_plies": "管理上の手数上限。std::nullopt は無制限、0 は対局を開始せず PlyLimit",
    "automatic_impasse_rule": "JSA 500手規則の有効・無効。手数上限の有無とは独立",
    "mutual_impasse_policy": "合意持将棋が受理された時に使う点数方針",
    "cancel_requested": "管理上の停止要求。true を返すと Unresolved（Cancelled）で止まる。空なら要求なし",
    "mutual_impasse_agreement_enabled": "合意持将棋を認めるか。false なら申し出を受理しない",
    "max_match_duration": "管理上の対局実行時間の上限。std::nullopt は無制限、0 は最初の非終局出力で停止"
  },
  "補足": [
    "既定値の 3 回と 512 手は従来の安全上限で、既定の挙動を変えない",
    "無制限は 0 と同じ意味にしない。無制限の手数は JSA 500手規則の無効化を意味しない",
    "正式終局（詰み・投了・時間切れ・千日手など）は、キャンセル要求より先に判定する"
  ]
} */
struct MatchLimits {
    SearchLimits black_search{};
    SearchLimits white_search{};
    // Empty means no official match clock for that side. SearchLimits may
    // still contain an advisory per-search time budget independently.
    std::optional<PlayerTimeControl> black_time_control{};
    std::optional<PlayerTimeControl> white_time_control{};
    // Total Engine::search calls allowed for one side on one ply. A value of 1
    // means an illegal output is not retried. A value of 0 stops immediately.
    std::optional<std::uint32_t> max_engine_attempts_per_turn{3};
    // Safety guard for malformed engines/games that do not reach another
    // adjudicated result. Repetition is checked before this guard is hit.
    std::optional<std::uint32_t> max_plies{512};
    // Default project rules follow current JSA official rules. Tournament or
    // engine-specific environments may disable this and apply their own
    // maximum-move / impasse policy above the runtime.
    AutomaticImpasseRule automatic_impasse_rule{AutomaticImpasseRule::Jsa500Moves};
    // Used only after an explicit offer is accepted by the opponent.
    MutualImpassePolicy mutual_impasse_policy{MutualImpassePolicy::Jsa24Point};
    std::function<bool()> cancel_requested{};
    bool mutual_impasse_agreement_enabled{true};
    std::optional<std::chrono::milliseconds> max_match_duration{};
};

/* {
  "責務": {"MatchResult": "1局の結果、合法手の履歴、時計、実効上限の記録をまとめる"},
  "フィールド": {
    "limits_record": "この対局に使った describe_match_limits の正規化文字列",
    "limits_hash": "limits_record の識別子"
  },
  "補足": ["上限の記録は run_headless_match が必ず埋める"]
} */
struct MatchResult {
    GameOutcome outcome{};
    Position final_position{};
    std::vector<Move> accepted_moves{};
    std::uint32_t black_illegal_outputs{0};
    std::uint32_t white_illegal_outputs{0};
    MatchClockSnapshot clock{};
    // Runtime diagnostic only. Set when execution stops because the side to
    // move could not continue, without implying an official game loss.
    std::optional<Color> stopped_side{};
    std::string limits_record{};
    std::string limits_hash{};
};

// Runs a GUI-free match using the same validated runtime path for both engines.
// Only accepted legal moves enter accepted_moves and advance final_position.
[[nodiscard]] MatchResult run_headless_match(Engine& black_engine, Engine& white_engine,
                                             const Position& initial_position, const MatchLimits& limits = {});

/* {
  "責務": {"describe_match_limits": "対局の実効上限を、ログや棋譜に保存できる正規化文字列にする"},
  "処理": [
    "1: 手数上限と再試行上限は、無制限を文字列 unlimited、有限を整数で書く",
    "2: 500手規則と合意持将棋の点数方針を、固定の英字名で書く",
    "3: 持ち時間、対局実行時間の上限、合意持将棋の可否も書く",
    "4: 停止要求（cancel_requested）と探索の設定は含めない"
  ],
  "引数": {"limits": "記録する対局上限"},
  "戻り値": {"text": "schema match_limits.v1 を含む JSON 風の正規化文字列"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "未知の列挙値が渡された時"},
  "補足": ["同じ実効値からは常に同じ文字列になる", "既定値（3回・512手）も明示的に書く"]
} */
[[nodiscard]] std::string describe_match_limits(const MatchLimits& limits);

/* {
  "責務": {"match_limits_hash": "describe_match_limits の結果から設定の識別子を作る"},
  "処理": ["1: 正規化文字列の各バイトを FNV-1a 64bit で畳み込む", "2: fnv1a64: 接頭辞と16桁の16進数で返す"],
  "引数": {"limits": "識別子を作る対局上限"},
  "戻り値": {"hash": "fnv1a64:<16桁の16進数>"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "未知の列挙値が渡された時"},
  "補足": ["識別のための値であり、暗号学的な改ざん検出ではない", "正規化文字列も併せて保存する"]
} */
[[nodiscard]] std::string match_limits_hash(const MatchLimits& limits);

} // namespace kadoka::shogi::runtime
