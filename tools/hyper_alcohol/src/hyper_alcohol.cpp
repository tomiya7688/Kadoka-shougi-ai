#include "kadoka/hyper_alcohol/hyper_alcohol.hpp"

#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>

namespace kadoka::hyper_alcohol {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを検査する" },
  "処理": ["NaN または無限大なら invalid_argument を送出する"],
  "引数": { "value": "検査する値", "name": "エラーメッセージに出す項目名" },
  "戻り値": { "なし": "" },
  "エラー": { "std::invalid_argument": "value が NaN または無限大" }
}
*/
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限値である必要があります");
    }
}

/*
{
  "責務": { "require_non_negative": "値が有限かつ 0 以上であることを検査する" },
  "処理": ["有限性を検査する", "負なら invalid_argument を送出する"],
  "引数": { "value": "検査する値", "name": "エラーメッセージに出す項目名" },
  "戻り値": { "なし": "" },
  "エラー": { "std::invalid_argument": "value が NaN、無限大、または負" }
}
*/
void require_non_negative(double value, const char* name) {
    require_finite(value, name);
    if (value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上である必要があります");
    }
}

/*
{
  "責務": { "require_probability": "値が 0 以上 1 以下の有限な確率であることを検査する" },
  "処理": ["有限性を検査する", "0 未満または 1 を超える場合は invalid_argument を送出する"],
  "引数": { "value": "検査する値", "name": "エラーメッセージに出す項目名" },
  "戻り値": { "なし": "" },
  "エラー": { "std::invalid_argument": "value が NaN、無限大、または 0 から 1 の外" }
}
*/
void require_probability(double value, const char* name) {
    require_finite(value, name);
    if (value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上 1 以下である必要があります");
    }
}

} // namespace

std::string_view to_string(BranchFamily family) {
    switch (family) {
    case BranchFamily::ClassicOnigoroshi:
        return "ClassicOnigoroshi";
    case BranchFamily::NewOnigoroshi:
        return "NewOnigoroshi";
    case BranchFamily::IshidaTransition:
        return "IshidaTransition";
    case BranchFamily::ThirdFileRookTransition:
        return "ThirdFileRookTransition";
    case BranchFamily::Descendant:
        return "Descendant";
    case BranchFamily::Outside:
        return "Outside";
    }
    return "Unknown";
}

std::string_view to_string(Provenance provenance) {
    switch (provenance) {
    case Provenance::ClassicOnigoroshi:
        return "ClassicOnigoroshi";
    case Provenance::KnownClassicalDefense:
        return "KnownClassicalDefense";
    case Provenance::NewOnigoroshi:
        return "NewOnigoroshi";
    case Provenance::IshidaTransition:
        return "IshidaTransition";
    case Provenance::LongGameTransition:
        return "LongGameTransition";
    case Provenance::ModernEngineRefutation:
        return "ModernEngineRefutation";
    case Provenance::AiRepairedBranch:
        return "AiRepairedBranch";
    case Provenance::Recovery:
        return "Recovery";
    case Provenance::SecondAttack:
        return "SecondAttack";
    case Provenance::Descendant:
        return "Descendant";
    }
    return "Unknown";
}

std::string_view to_string(AlcoholState state) {
    switch (state) {
    case AlcoholState::SoberSetup:
        return "SoberSetup";
    case AlcoholState::FirstShot:
        return "FirstShot";
    case AlcoholState::High:
        return "High";
    case AlcoholState::Hyper:
        return "Hyper";
    case AlcoholState::TrapTriggered:
        return "TrapTriggered";
    case AlcoholState::Resisted:
        return "Resisted";
    case AlcoholState::Hangover:
        return "Hangover";
    case AlcoholState::SwitchDrink:
        return "SwitchDrink";
    case AlcoholState::SecondRound:
        return "SecondRound";
    case AlcoholState::Descendant:
        return "Descendant";
    case AlcoholState::Outside:
        return "Outside";
    }
    return "Unknown";
}

bool within_identity(BranchFamily family) {
    // Outside 以外は鬼殺し Family の内側として扱う
    return family != BranchFamily::Outside;
}

double alcohol_concentration(const ConcentrationFeatures& features) {
    require_non_negative(features.tactical_commitment, "tactical_commitment");
    require_non_negative(features.irreversible_attack_moves, "irreversible_attack_moves");
    require_non_negative(features.sacrifice_amount, "sacrifice_amount");
    require_non_negative(features.king_exposure, "king_exposure");
    require_non_negative(features.knight_overextension, "knight_overextension");
    // 式の係数は全て 1
    return features.tactical_commitment + features.irreversible_attack_moves + features.sacrifice_amount +
           features.king_exposure + features.knight_overextension;
}

double advanced_knight_value(const AdvancedKnightFeatures& features) {
    require_finite(features.fork_pressure, "fork_pressure");
    require_finite(features.square_control, "square_control");
    require_finite(features.tempo_gain, "tempo_gain");
    require_finite(features.attack_synergy, "attack_synergy");
    require_non_negative(features.capture_risk, "capture_risk");
    require_non_negative(features.retreat_impossibility, "retreat_impossibility");
    require_probability(features.stranded_probability, "stranded_probability");
    // 正の項の和から罰の項の和を引く
    const double gain =
        features.fork_pressure + features.square_control + features.tempo_gain + features.attack_synergy;
    const double penalty = features.capture_risk + features.retreat_impossibility + features.stranded_probability;
    return gain - penalty;
}

double onigoroshi_value(const OnigoroshiValueInput& input) {
    require_finite(input.best_response_value, "best_response_value");
    require_non_negative(input.exploit_upside, "exploit_upside");
    require_non_negative(input.transition_value, "transition_value");
    require_non_negative(input.refutation_risk, "refutation_risk");
    return input.best_response_value + input.exploit_upside + input.transition_value - input.refutation_risk;
}

double recovery_value(const RecoveryInput& input) {
    require_finite(input.survival, "survival");
    require_finite(input.transition_quality, "transition_quality");
    require_finite(input.compensation, "compensation");
    require_finite(input.future_attack, "future_attack");
    require_non_negative(input.permanent_structure_loss, "permanent_structure_loss");
    return input.survival + input.transition_quality + input.compensation + input.future_attack -
           input.permanent_structure_loss;
}

double surprise_dependency(double win_rate_hidden, double win_rate_open) {
    require_probability(win_rate_hidden, "win_rate_hidden");
    require_probability(win_rate_open, "win_rate_open");
    return win_rate_hidden - win_rate_open;
}

double onigoroshi_affinity(const OnigoroshiAffinityInput& input) {
    if (input.total_files < 1) {
        throw std::invalid_argument("total_files は 1 以上である必要があります");
    }
    if (input.passable_files < 0 || input.passable_files > input.total_files) {
        throw std::invalid_argument("passable_files は 0 以上 total_files 以下である必要があります");
    }
    // 仮の既定式（#348）: 候補手が通る筋の割合
    return static_cast<double>(input.passable_files) / static_cast<double>(input.total_files);
}

AlcoholState alcohol_state_for_concentration(double concentration, const AlcoholThresholds& thresholds) {
    require_non_negative(concentration, "concentration");
    require_non_negative(thresholds.first_shot, "first_shot");
    require_non_negative(thresholds.high, "high");
    require_non_negative(thresholds.hyper, "hyper");
    if (!(thresholds.first_shot <= thresholds.high && thresholds.high <= thresholds.hyper)) {
        throw std::invalid_argument("閾値は first_shot <= high <= hyper の順である必要があります");
    }
    if (concentration >= thresholds.hyper) {
        return AlcoholState::Hyper;
    }
    if (concentration >= thresholds.high) {
        return AlcoholState::High;
    }
    if (concentration >= thresholds.first_shot) {
        return AlcoholState::FirstShot;
    }
    return AlcoholState::SoberSetup;
}

void RefutationMap::add_branch(std::string branch_id, BranchFamily family, Provenance provenance) {
    if (branch_id.empty()) {
        throw std::invalid_argument("branch_id は空にできません");
    }
    if (branches_.contains(branch_id)) {
        throw std::invalid_argument("branch_id が登録済みです: " + branch_id);
    }
    BranchRecord record;
    record.family = family;
    record.provenance = provenance;
    order_.push_back(branch_id);
    branches_.emplace(std::move(branch_id), std::move(record));
}

void RefutationMap::add_refutation(const std::string& branch_id, const std::string& defense_move) {
    const auto found = branches_.find(branch_id);
    if (found == branches_.end()) {
        throw std::invalid_argument("未登録の branch_id です: " + branch_id);
    }
    if (defense_move.empty()) {
        throw std::invalid_argument("defense_move は空にできません");
    }
    auto& defenses = found->second.known_best_defenses;
    // 同じ最善応手は重複して記録しない
    for (const auto& move : defenses) {
        if (move == defense_move) {
            return;
        }
    }
    defenses.push_back(defense_move);
}

bool RefutationMap::is_refuted(const std::string& branch_id) const {
    const auto found = branches_.find(branch_id);
    if (found == branches_.end()) {
        throw std::invalid_argument("未登録の branch_id です: " + branch_id);
    }
    return !found->second.known_best_defenses.empty();
}

std::vector<std::string> RefutationMap::known_best_defenses(const std::string& branch_id) const {
    const auto found = branches_.find(branch_id);
    if (found == branches_.end()) {
        throw std::invalid_argument("未登録の branch_id です: " + branch_id);
    }
    return found->second.known_best_defenses;
}

std::vector<std::string> RefutationMap::selfplay_targets(std::span<const std::string> candidates) const {
    std::vector<std::string> targets;
    targets.reserve(candidates.size());
    for (const auto& branch_id : candidates) {
        const auto found = branches_.find(branch_id);
        if (found == branches_.end()) {
            throw std::invalid_argument("未登録の branch_id です: " + branch_id);
        }
        // 死んだ枝（既知の反駁あり）は自己対局しない
        if (!found->second.known_best_defenses.empty()) {
            continue;
        }
        // 鬼殺し Family の外の枝は制約違反のため除く
        if (!within_identity(found->second.family)) {
            continue;
        }
        targets.push_back(branch_id);
    }
    return targets;
}

std::size_t RefutationMap::size() const {
    return order_.size();
}

/*
{
  "責務": { "to_string": "OnigoroshiFeature を英字名へ変換する" },
  "処理": ["enum の値を対応する英字名へ変換する"],
  "引数": { "feature": "変換する特徴の種類" },
  "戻り値": { "name": "英字名" }
}
*/
std::string_view to_string(OnigoroshiFeature feature) {
    switch (feature) {
    case OnigoroshiFeature::KnightAdvanceToCenter:
        return "KnightAdvanceToCenter";
    case OnigoroshiFeature::KnightTrajectory:
        return "KnightTrajectory";
    case OnigoroshiFeature::BishopLine:
        return "BishopLine";
    case OnigoroshiFeature::BishopExchangeState:
        return "BishopExchangeState";
    case OnigoroshiFeature::File7PawnPosition:
        return "File7PawnPosition";
    case OnigoroshiFeature::RookOnFile7:
        return "RookOnFile7";
    case OnigoroshiFeature::OpponentFile6And7Defense:
        return "OpponentFile6And7Defense";
    case OnigoroshiFeature::GoldSilverDefense:
        return "GoldSilverDefense";
    case OnigoroshiFeature::TacticalForkAvailability:
        return "TacticalForkAvailability";
    case OnigoroshiFeature::KingStillnessExposure:
        return "KingStillnessExposure";
    case OnigoroshiFeature::AttackTempo:
        return "AttackTempo";
    case OnigoroshiFeature::AdvancedKnightRetreatRoute:
        return "AdvancedKnightRetreatRoute";
    case OnigoroshiFeature::TransitionToIshidaOrRook:
        return "TransitionToIshidaOrRook";
    case OnigoroshiFeature::TrapFamiliarity:
        return "TrapFamiliarity";
    }
    return "Unknown";
}

/*
{
  "責務": { "to_string": "AntiRefutationKind を英字名へ変換する" },
  "処理": ["enum の値を対応する英字名へ変換する"],
  "引数": { "kind": "変換する変形の種類" },
  "戻り値": { "name": "英字名" }
}
*/
std::string_view to_string(AntiRefutationKind kind) {
    switch (kind) {
    case AntiRefutationKind::OneMoveEarlierDeviation:
        return "OneMoveEarlierDeviation";
    case AntiRefutationKind::MoveOrderChange:
        return "MoveOrderChange";
    case AntiRefutationKind::DelayedKnightJump:
        return "DelayedKnightJump";
    case AntiRefutationKind::AngleExchangeTiming:
        return "AngleExchangeTiming";
    case AntiRefutationKind::RookRelocation:
        return "RookRelocation";
    case AntiRefutationKind::PawnSacrifice:
        return "PawnSacrifice";
    case AntiRefutationKind::TransposeToIshida:
        return "TransposeToIshida";
    case AntiRefutationKind::AbortAttackKeepCompensation:
        return "AbortAttackKeepCompensation";
    }
    return "Unknown";
}

/*
{
  "責務": { "to_string": "ExploiterKind を英字名へ変換する" },
  "処理": ["enum の値を対応する英字名へ変換する"],
  "引数": { "kind": "変換する exploiter の種類" },
  "戻り値": { "name": "英字名" }
}
*/
std::string_view to_string(ExploiterKind kind) {
    switch (kind) {
    case ExploiterKind::ClassicalRefutationBot:
        return "ClassicalRefutationBot";
    case ExploiterKind::MaterialPreservationBot:
        return "MaterialPreservationBot";
    case ExploiterKind::KingCounterattackBot:
        return "KingCounterattackBot";
    case ExploiterKind::AdvancedKnightHunter:
        return "AdvancedKnightHunter";
    case ExploiterKind::CalmDevelopmentBot:
        return "CalmDevelopmentBot";
    case ExploiterKind::BookPerfectDefender:
        return "BookPerfectDefender";
    case ExploiterKind::TacticalSolver:
        return "TacticalSolver";
    case ExploiterKind::StrongGeneralEngine:
        return "StrongGeneralEngine";
    case ExploiterKind::DiscoveredRefuter:
        return "DiscoveredRefuter";
    }
    return "Unknown";
}

/*
{
  "責務": { "to_string": "KnownDefenseKind を英字名へ変換する" },
  "処理": ["enum の値を対応する英字名へ変換する"],
  "引数": { "kind": "変換する受けの種類" },
  "戻り値": { "name": "英字名" }
}
*/
std::string_view to_string(KnownDefenseKind kind) {
    switch (kind) {
    case KnownDefenseKind::ClassicalDefense:
        return "ClassicalDefense";
    case KnownDefenseKind::GoldDefense:
        return "GoldDefense";
    case KnownDefenseKind::KnightJumpBlock:
        return "KnightJumpBlock";
    case KnownDefenseKind::BishopExchangeChoice:
        return "BishopExchangeChoice";
    case KnownDefenseKind::File7Counterattack:
        return "File7Counterattack";
    case KnownDefenseKind::KingLeftInCenterPunish:
        return "KingLeftInCenterPunish";
    case KnownDefenseKind::AdvancedKnightTrap:
        return "AdvancedKnightTrap";
    case KnownDefenseKind::SafeDevelopment:
        return "SafeDevelopment";
    }
    return "Unknown";
}

/*
{
  "責務": { "to_string": "RepairLoopStage を英字名へ変換する" },
  "処理": ["enum の値を対応する英字名へ変換する"],
  "引数": { "stage": "変換する修復ループの段階" },
  "戻り値": { "name": "英字名" }
}
*/
std::string_view to_string(RepairLoopStage stage) {
    switch (stage) {
    case RepairLoopStage::Onigoroshi:
        return "Onigoroshi";
    case RepairLoopStage::ExploiterRefutes:
        return "ExploiterRefutes";
    case RepairLoopStage::RefutationMapUpdate:
        return "RefutationMapUpdate";
    case RepairLoopStage::BranchMutation:
        return "BranchMutation";
    case RepairLoopStage::TransitionRecoveryRepair:
        return "TransitionRecoveryRepair";
    case RepairLoopStage::Rematch:
        return "Rematch";
    }
    return "Unknown";
}

/*
{
  "責務": { "next_repair_stage": "修復ループの次の段階を返す。Rematch の次は Onigoroshi に戻る循環である" },
  "処理": ["Onigoroshi から Rematch までの順に次の段階を選ぶ", "Rematch の次は Onigoroshi とする"],
  "引数": { "stage": "現在の段階" },
  "戻り値": { "next": "次の段階" },
  "補足": ["循環の定義は Issue #348 の Repair Loop の矢印に従う。段階の実行条件は持たない"]
}
*/
RepairLoopStage next_repair_stage(RepairLoopStage stage) {
    switch (stage) {
    case RepairLoopStage::Onigoroshi:
        return RepairLoopStage::ExploiterRefutes;
    case RepairLoopStage::ExploiterRefutes:
        return RepairLoopStage::RefutationMapUpdate;
    case RepairLoopStage::RefutationMapUpdate:
        return RepairLoopStage::BranchMutation;
    case RepairLoopStage::BranchMutation:
        return RepairLoopStage::TransitionRecoveryRepair;
    case RepairLoopStage::TransitionRecoveryRepair:
        return RepairLoopStage::Rematch;
    case RepairLoopStage::Rematch:
        return RepairLoopStage::Onigoroshi;
    }
    return RepairLoopStage::Onigoroshi;
}

namespace {

/*
{
  "責務": { "kPureReferenceKinds": "参照の種類を Issue #348 の一覧の順に並べた静的な表" },
  "補足": ["識別名の検索と全件取得の両方に使う。順序は変更しない"]
}
*/
constexpr std::array<PureReferenceKind, 5> kPureReferenceKinds = {
    PureReferenceKind::ClassicOnigoroshi,     PureReferenceKind::NewOnigoroshi,
    PureReferenceKind::AdvancedKnightAttack,  PureReferenceKind::RefutationMapPure,
    PureReferenceKind::TrapSoundnessTradeoff,
};

} // namespace

/*
{
  "責務": { "to_string": "PureReferenceKind を Issue #348 の参照の識別名へ変換する" },
  "処理": ["種類ごとに識別名を返す"],
  "引数": { "kind": "変換する参照の種類" },
  "戻り値": { "name": "識別名（例: pure_classical_onigoroshi_v1）" }
}
*/
std::string_view to_string(PureReferenceKind kind) {
    switch (kind) {
    case PureReferenceKind::ClassicOnigoroshi:
        return "pure_classical_onigoroshi_v1";
    case PureReferenceKind::NewOnigoroshi:
        return "pure_new_onigoroshi_v1";
    case PureReferenceKind::AdvancedKnightAttack:
        return "pure_advanced_knight_attack_v1";
    case PureReferenceKind::RefutationMapPure:
        return "pure_refutation_map_v1";
    case PureReferenceKind::TrapSoundnessTradeoff:
        return "pure_trap_soundness_tradeoff_v1";
    }
    return "";
}

/*
{
  "責務": { "pure_reference_from_name": "参照の識別名から種類を引く。未知の名前は空を返す" },
  "処理": ["全種類の識別名と比べ、完全一致したものを返す", "一致しなければ std::nullopt を返す"],
  "引数": { "name": "識別名（例: pure_new_onigoroshi_v1）" },
  "戻り値": { "kind": "一致した種類。未知の名前なら std::nullopt" }
}
*/
std::optional<PureReferenceKind> pure_reference_from_name(std::string_view name) {
    for (PureReferenceKind kind : kPureReferenceKinds) {
        if (to_string(kind) == name) {
            return kind;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "all_pure_reference_kinds": "参照の種類を Issue #348 に書かれた順で返す" },
  "戻り値": { "kinds": "全種類の列。内容は変更されない静的な配列への参照" }
}
*/
std::span<const PureReferenceKind> all_pure_reference_kinds() {
    return std::span<const PureReferenceKind>(kPureReferenceKinds);
}

} // namespace kadoka::hyper_alcohol
