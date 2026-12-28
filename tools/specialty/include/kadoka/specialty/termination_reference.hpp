#pragma once

/* {
  "責務": "ブザービーターの Pure / Reference 5件（#317）と競技個体 Registry への登録を提供する",
  "依存": ["termination_search（探索の事実）", "kadoka_shogi_best_manifest（ParticipantRegistry）"]
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/specialty/termination_search.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace kadoka::specialty {

/* {
  "責務": "TerminationReferenceId: 参照実装の識別子",
  "値": ["pure_termination_probability_v1", "pure_remaining_plies_min_v1", "pure_terminal_density_v1", "pure_endability_v1", "pure_buzzer_beater_v1"]
} */
enum class TerminationReferenceId : std::uint8_t {
    TerminationProbability,
    RemainingPliesMin,
    TerminalDensity,
    Endability,
    BuzzerBeater,
};

/* {
  "責務": "全参照実装の一覧"
} */
inline constexpr std::array<TerminationReferenceId, 5> kTerminationReferences{
    TerminationReferenceId::TerminationProbability, TerminationReferenceId::RemainingPliesMin,
    TerminationReferenceId::TerminalDensity, TerminationReferenceId::Endability, TerminationReferenceId::BuzzerBeater};

/* {
  "責務": "termination_reference_name: 機械名を返す",
  "引数": ["id: 識別子"],
  "戻り値": "pure_*_v1",
  "エラー": "未知の識別子は std::invalid_argument"
} */
[[nodiscard]] std::string_view termination_reference_name(TerminationReferenceId id);

/* {
  "責務": "termination_reference_value: 1局面の探索の事実から参照実装の値を求める。分析器・プリセット・勝敗評価を使わない",
  "引数": ["id: 識別子", "facts: 候補手の後の探索結果", "horizon_ply: 打切り手数 H（1以上）"],
  "戻り値": "値（大きいほど終局に近い）",
  "エラー": "horizon_ply が0、節点数が0なら std::invalid_argument"
} */
[[nodiscard]] double termination_reference_value(TerminationReferenceId id, const TerminationSearchResult& facts,
                                                 std::uint32_t horizon_ply);

/* {
  "責務": "select_termination_reference: 参照実装の値が最大の候補を選ぶ（同点は添字が小さい方）",
  "引数": ["id: 識別子", "facts: 候補ごとの探索結果", "horizon_ply: 打切り手数"],
  "戻り値": "選んだ添字",
  "エラー": "候補が空、値が計算できない時は std::invalid_argument"
} */
[[nodiscard]] std::size_t select_termination_reference(TerminationReferenceId id,
                                                       std::span<const TerminationSearchResult> facts,
                                                       std::uint32_t horizon_ply);

/* {
  "責務": "register_termination_references: 5件を競技個体 Registry へ登録する",
  "引数": ["registry: 登録先", "config: 終局性の設定", "search: 探索予算"],
  "戻り値": "登録した件数",
  "エラー": "不正な個体・重複 ID は std::invalid_argument"
} */
std::size_t register_termination_references(kadoka::best::ParticipantRegistry& registry,
                                            const TerminationConfig& config, const TerminationSearchConfig& search);

} /* namespace kadoka::specialty */
