#include "kadoka/representation_transfer/concept_learning.hpp"

namespace kadoka::representation_transfer {
namespace {

/*
{
  "責務": { "DefaultRule": "初期の対応表の1行。主となる概念と従となる概念を持つ" }
}
*/
struct DefaultRule {
    const char* game;
    const char* action;
    Concept primary;
    Concept secondary;
};

} // namespace

/*
{
  "責務": { "make_default_concept_mapping": "5ゲームの行動分類を主0.7・従0.3の重みで登録する" },
  "戻り値": { "table": "初期の対応表" }
}
*/
ConceptMappingTable make_default_concept_mapping() {
    using C = Concept;
    static constexpr DefaultRule rules[] = {
        {"shogi", "drop", C::MobilityFutureOptions, C::ResourcePreservation},       // 仮の値 #258
        {"shogi", "promote", C::LongTermStability, C::IrreversibleDamage},          // 仮の値 #258
        {"shogi", "check", C::TacticalForcing, C::TempoInitiative},                 // 仮の値 #258
        {"othello", "take_corner", C::LongTermStability, C::MobilityFutureOptions}, // 仮の値 #258
        {"othello", "x_square", C::Risk, C::IrreversibleDamage},                    // 仮の値 #258
        {"othello", "force_pass", C::TempoInitiative, C::TacticalForcing},          // 仮の値 #258
        {"mahjong", "riichi", C::TacticalForcing, C::Risk},                         // 仮の値 #258
        {"mahjong", "fold", C::LongTermStability, C::ResourcePreservation},         // 仮の値 #258
        {"mahjong", "discard_unseen_tile", C::Uncertainty, C::Risk},                // 仮の値 #258
        {"chess", "castle", C::LongTermStability, C::MobilityFutureOptions},        // 仮の値 #258
        {"chess", "pawn_push", C::IrreversibleDamage, C::TempoInitiative},          // 仮の値 #258
        {"chess", "check", C::TacticalForcing, C::TempoInitiative},                 // 仮の値 #258
        {"tetris", "hold", C::ResourcePreservation, C::MobilityFutureOptions},      // 仮の値 #258
        {"tetris", "create_hole", C::IrreversibleDamage, C::Risk},                  // 仮の値 #258
        {"tetris", "wait_for_piece", C::Uncertainty, C::Risk},                      // 仮の値 #258
    };
    ConceptMappingTable table;
    for (const auto& rule : rules) {
        ConceptWeights weights{};
        weights[static_cast<std::size_t>(rule.primary)] = 0.7;   // 仮の値 #258
        weights[static_cast<std::size_t>(rule.secondary)] = 0.3; // 仮の値 #258
        table.add(rule.game, rule.action, weights);
    }
    return table;
}

} // namespace kadoka::representation_transfer
