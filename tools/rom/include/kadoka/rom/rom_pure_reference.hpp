#pragma once

// ロムの Pure / Reference 参照実装（pure_*_v1）。ROM の統合版の部品を使わず、Core の合法手と利き判定だけで計算する。
// 依存: kadoka_shogi_core

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace kadoka::rom {

/*
{
  "責務": {
    "PureRomId": "位置を入力に指し手を選ぶ ROM の参照実装（pure_*_v1）の識別子を表す"
  },
  "値": {
    "ContactAvoidance": "pure_contact_avoidance_v1",
    "DisengagementGain": "pure_disengagement_gain_v1",
    "EscapeNetwork": "pure_escape_network_v1",
    "PursuitCost": "pure_pursuit_cost_v1",
    "SlugfestAvoidance": "pure_slugfest_avoidance_v1",
    "SafeHit": "pure_safe_hit_v1"
  }
}
*/
enum class PureRomId : std::uint8_t {
    ContactAvoidance,
    DisengagementGain,
    EscapeNetwork,
    PursuitCost,
    SlugfestAvoidance,
    SafeHit,
};

/*
{
  "責務": {
    "PureRomManifest": "参照実装の manifest（#317 の項目のうち本実装に関係するもの）を表す"
  },
  "フィールド": {
    "machine_name": "機械名（pure_*_v1）",
    "implementation_version": "実装の版",
    "helper_components": "使う補助部品",
    "forbidden_components": "使ってはいけない統合版の部品"
  },
  "補足": [
    "#317 の共通登録口は main に無いため未登録"
  ]
}
*/
struct PureRomManifest {
    std::string_view machine_name;
    int implementation_version{1};
    std::string_view helper_components;
    std::string_view forbidden_components;
};

/*
{
  "責務": {
    "PureRomChoice": "参照実装が選んだ手とその技法の値を表す"
  },
  "フィールド": {
    "move": "選んだ合法手",
    "value": "技法の値（大きいほど良い）"
  }
}
*/
struct PureRomChoice {
    shogi::Move move;
    double value{0.0};
};

/*
{
  "責務": {
    "pure_rom_manifest": "参照実装の manifest を返す"
  },
  "処理": [
    "識別子ごとの固定の manifest を返す"
  ],
  "引数": {
    "id": "識別子"
  },
  "戻り値": {
    "manifest": "静的な manifest"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "未知の識別子"
  }
}
*/
[[nodiscard]] const PureRomManifest& pure_rom_manifest(PureRomId id);

/*
{
  "責務": {
    "pure_rom_value": "合法手1手について、指定した技法だけの値を計算する"
  },
  "処理": [
    "指した後の局面を Core で作り、技法1つの値を返す"
  ],
  "引数": {
    "id": "技法",
    "position": "指す前の局面",
    "move": "合法手"
  },
  "戻り値": {
    "value": "技法の値（大きいほど良い）"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "未知の識別子"
  },
  "補足": [
    "contact_avoidance は -指した後の接触数",
    "disengagement_gain は 指す前 - 指した後（指す前が共通なので選ぶ手は contact_avoidance と同じ）",
    "escape_network は動かした駒の安全な次の移動数",
    "pursuit_cost は 1 - 動かした駒を攻撃する応手の割合",
    "slugfest_avoidance は -（自駒を取る応手数 + 相互脅威数）",
    "safe_hit は取り返されない捕獲の駒の価値（それ以外は0）"
  ]
}
*/
[[nodiscard]] double pure_rom_value(PureRomId id, const shogi::Position& position, shogi::Move move);

/*
{
  "責務": {
    "select_pure_rom_move": "指定した技法の値が最大の合法手を選ぶ"
  },
  "処理": [
    "合法手ごとに pure_rom_value を求め、最大を選ぶ（同点は並びの早い方）"
  ],
  "引数": {
    "id": "技法",
    "position": "局面"
  },
  "戻り値": {
    "choice": "選んだ手と値（合法手が無ければ nullopt）"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "未知の識別子"
  }
}
*/
[[nodiscard]] std::optional<PureRomChoice> select_pure_rom_move(PureRomId id, const shogi::Position& position);

/*
{
  "責務": {
    "pure_rom_selector_index": "pure_rom_selector_v1（Progress Floor の内で ROM スコア最大の添字）を単独で計算する"
  },
  "処理": [
    "基準評価の最大から epsilon_cp 以内の候補を残し、スコア最大を選ぶ（同点は index の小さい方）"
  ],
  "引数": {
    "base_cp": "候補ごとの基準評価",
    "rom_scores": "候補ごとの ROM スコア（base_cp と同数）",
    "epsilon_cp": "許容差（0以上）"
  },
  "戻り値": {
    "index": "選んだ添字（候補が空なら nullopt）"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "件数の不一致、epsilon_cp が負、スコアが非有限"
  }
}
*/
[[nodiscard]] std::optional<std::size_t> pure_rom_selector_index(std::span<const int> base_cp,
                                                                 std::span<const double> rom_scores, int epsilon_cp);

} // namespace kadoka::rom
