#include "kadoka/garden/garden_engine.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <vector>

namespace kadoka::shogi::garden {

namespace {

/* 千日手の判定に必要な最小の履歴数（同一局面 4 回には 13 局面が要る） */
constexpr std::size_t kMinHistoryForRepetition = 13;

/* 汎用 fallback（駒得）の重み。#349 の既定値 */
constexpr double kGeneralMaterialWeight = 0.1;

/* 仕掛け候補の評価の既定値（#349） */
constexpr double kGateBaseWin = 0.5;
constexpr double kGateWinPerPoint = 0.05;

/* 手待ちのボーナスと、仕掛けの時機に手待ちを減点する量（#349 の既定値） */
constexpr double kWaitBonusWeight = 0.1;
constexpr double kWaitPenaltyAtAttackTiming = 0.1;

/* 評価値を cp へ写す倍率（報告用） */
constexpr double kScoreToCp = 100.0;

/*
{
  "責務": { "has_feature": "機能が有効かを判定する" },
  "引数": { "features": "機能のビット", "feature": "調べる機能" },
  "戻り値": "有効なら true"
}
*/
bool has_feature(std::uint32_t features, std::uint32_t feature) {
    return (features & feature) != 0;
}

/*
{
  "責務": { "general_value": "汎用の fallback の値（駒得）を返す" },
  "引数": { "position": "指す前の局面", "move": "合法手" },
  "戻り値": "取る駒の価値を重み付けした値"
}
*/
double general_value(const Position& position, const Move& move) {
    return kGeneralMaterialWeight * static_cast<double>(material_gain(position, move));
}

/*
{
  "責務": { "gives_check_after": "指した後に相手へ王手が掛かるかを判定する" },
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": "王手なら true"
}
*/
bool gives_check_after(const Position& position, const Move& move, Color me) {
    const Color opponent = me == Color::Black ? Color::White : Color::Black;
    return is_in_check(position.after_move(move), opponent);
}

/*
{
  "責務": { "same_move": "2 つの合法手が同じかを判定する（Move に等値比較が無いため全フィールドを比べる）" },
  "引数": { "lhs": "比較する一方の手", "rhs": "比較するもう一方の手" },
  "戻り値": "同じなら true"
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "garden_value": "領域の評価（仕掛け・桂馬・角打ち・手待ち）を 1 手先で作る" },
  "処理": ["有効な機能ごとに値を足す。定跡の深さは仕掛けの research_depth に入れる"],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側", "features": "機能", "wait": "最善の手待ち", "attack_timing": "仕掛けの時機か", "book": "定跡の枝（無ければ nullptr）" },
  "戻り値": "領域の評価"
}
*/
double garden_value(const Position& position, const Move& move, Color me, std::uint32_t features,
                    const std::optional<WaitEdge>& wait, bool attack_timing, const BookEntry* book) {
    double value = 0.0;
    if (has_feature(features, kFeatureAttackGate) && is_attack_gate(position, move, me)) {
        const bool check = gives_check_after(position, move, me);
        const std::int32_t gain = material_gain(position, move);
        const TerritoryFeatures territory = territory_features(position, me);
        GateInputs inputs;
        inputs.pwin_after_defense = std::clamp(kGateBaseWin + kGateWinPerPoint * static_cast<double>(gain), 0.0, 1.0);
        inputs.initiative = check ? 1.0 : 0.0;
        inputs.research_depth = has_feature(features, kFeatureTheoryBook) ? research_frontier(book) : 0.0;
        inputs.tactical_forcingness = (check || gain > 0) ? 1.0 : 0.0;
        inputs.descendant_familiarity = static_cast<double>(territory.formation_silvers) / 2.0;
        value += gate_value(inputs);
    }
    if (has_feature(features, kFeatureKnightLaunch)) {
        value += knight_launch_score(position, move, me);
    }
    if (has_feature(features, kFeatureBishopDrop)) {
        value += bishop_drop_score(position, move, me);
    }
    if (has_feature(features, kFeatureWaitingGraph) && wait && !attack_timing && same_move(wait->move, move)) {
        value += kWaitBonusWeight * (1.0 / wait->cost);
    }
    if (has_feature(features, kFeatureTempo) && attack_timing && wait_kind(position, move, me) != WaitKind::None) {
        value -= kWaitPenaltyAtAttackTiming;
    }
    return value;
}

/*
{
  "責務": { "candidate_repeats": "指した後の局面が Core の千日手判定に当たるかを調べる" },
  "処理": ["履歴が足りなければ当たらないとする。足りれば履歴の末尾に指した後の局面を足して判定する"],
  "引数": { "position": "指す前の局面", "history": "局面履歴（末尾は position）", "move": "合法手" },
  "戻り値": "千日手なら true"
}
*/
bool candidate_repeats(const Position& position, std::span<const Position> history, const Move& move) {
    if (history.size() + 1 < kMinHistoryForRepetition) {
        return false;
    }
    std::vector<Position> chain(history.begin(), history.end());
    chain.push_back(position.after_move(move));
    return adjudicate_repetition(chain).status != RepetitionStatus::None;
}

} /* namespace */

/*
{
  "責務": { "pure_variant_id": "Pure/Reference の個体 ID を返す" },
  "引数": { "variant": "個体の種類" },
  "戻り値": { "id": "Registry の ID" }
}
*/
std::string_view pure_variant_id(PureVariant variant) {
    switch (variant) {
    case PureVariant::KakugawariKoshikakeginBookV1:
        return "pure_kakugawari_koshikakegin_book_v1";
    case PureVariant::TempoGeometryV1:
        return "pure_tempo_geometry_v1";
    case PureVariant::WaitingMoveGraphV1:
        return "pure_waiting_move_graph_v1";
    case PureVariant::BishopDropGeometryV1:
        return "pure_bishop_drop_geometry_v1";
    case PureVariant::KoshikakeginAttackGateV1:
        return "pure_koshikakegin_attack_gate_v1";
    case PureVariant::ResearchFrontierV1:
        return "pure_research_frontier_v1";
    }
    return "unknown";
}

/*
{
  "責務": { "pure_variant_config": "Pure/Reference の個体の設定（1 機能だけを有効にする）を返す" },
  "引数": { "variant": "個体の種類" },
  "戻り値": { "config": "機能の設定" }
}
*/
GardenEngineConfig pure_variant_config(PureVariant variant) {
    GardenEngineConfig config;
    switch (variant) {
    case PureVariant::KakugawariKoshikakeginBookV1:
        config.features = kFeatureTerritory | kFeatureTheoryBook;
        break;
    case PureVariant::TempoGeometryV1:
        config.features = kFeatureTempo;
        break;
    case PureVariant::WaitingMoveGraphV1:
        config.features = kFeatureWaitingGraph;
        break;
    case PureVariant::BishopDropGeometryV1:
        config.features = kFeatureBishopDrop;
        break;
    case PureVariant::KoshikakeginAttackGateV1:
        config.features = kFeatureAttackGate;
        break;
    case PureVariant::ResearchFrontierV1:
        config.features = kFeatureTheoryBook;
        break;
    }
    return config;
}

/*
{
  "責務": { "GardenRollandEngine": "設定と定跡を受けて Engine を作る" },
  "引数": {
    "config": "機能と閾値",
    "book": "定跡。nullptr なら定跡が無いものとして扱う"
  }
}
*/
GardenRollandEngine::GardenRollandEngine(GardenEngineConfig config, std::shared_ptr<const TheoryBook> book)
    : config_(config), book_(std::move(book)) {}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "garden_rolland" }
}
*/
std::string GardenRollandEngine::name() const {
    return std::string(kGardenRegistryId);
}

/*
{
  "責務": { "search": "履歴の無い局面を探索する" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "時間・ノードの上限。1 手先の評価なので使わなくても合法手を返す"
  },
  "戻り値": { "result": "best_move は合法手。info は停止理由と領域の状態" },
  "副作用": { "状態": "なし" }
}
*/
SearchResult GardenRollandEngine::search(const Position& position, const SearchLimits& limits) {
    static_cast<void>(limits);
    return search_core(position, {});
}

/*
{
  "責務": { "history_aware": "千日手の判定に履歴を使うため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool GardenRollandEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する。千日手の判定に実対局の履歴を使う" },
  "引数": { "request": "局面・上限・履歴。履歴が空でなければ末尾は局面と一致すること" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴の末尾が局面と一致しない場合" }
}
*/
SearchResult GardenRollandEngine::search(const SearchRequest& request) {
    const std::span<const Position> history = request.history.positions;
    if (!history.empty() && history.back().to_sfen() != request.position.to_sfen()) {
        throw std::invalid_argument("garden history must end at the searched position");
    }
    return search_core(request.position, history);
}

/*
{
  "責務": { "request_cancel": "中断を要求する。次の探索は fallback の合法手を返す" },
  "副作用": { "cancel_": "true になる" }
}
*/
void GardenRollandEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void GardenRollandEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "立っていれば true" }
}
*/
bool GardenRollandEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "config": "設定を返す" },
  "戻り値": { "config": "機能と閾値" }
}
*/
const GardenEngineConfig& GardenRollandEngine::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "search_core": "探索の本体。両方の search から呼ばれる" },
  "処理": [
    "終端なら指さずに終える。合法手が無ければ同様",
    "定跡が確からしければ既知の最善手を返す",
    "各合法手の値を機能の有無で作り、領域の信頼度で混ぜる",
    "千日手になる手を避け、同点は USI の文字列の小さい方を選ぶ"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "局面履歴。空なら千日手の判定を省く。末尾は position"
  },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult GardenRollandEngine::search_core(const Position& position, std::span<const Position> history) {
    SearchResult result;
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "garden_rolland stop=terminal";
        return result;
    }
    const std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty()) {
        result.info = "garden_rolland stop=no_legal_moves";
        return result;
    }
    const std::uint32_t features = config_.features;
    const Color me = position.side_to_move();

    /* 定跡の枝が確からしければ、既知の最善手を指す（新手に変えない） */
    const BookEntry* book_entry = nullptr;
    if (has_feature(features, kFeatureTheoryBook) && book_) {
        book_entry = book_->find(position.to_sfen());
    }
    if (book_entry != nullptr && book_entry->branch_confidence >= config_.book_min_confidence) {
        if (const std::optional<Move> known = move_from_usi(position, book_entry->best_usi)) {
            result.best_move = *known;
            result.nodes = 0;
            result.depth = 0;
            result.info = "garden_rolland stop=book book=hit";
            return result;
        }
    }

    /* 領域の信頼度。領域の機能が無ければ 1（fallback へ移らない） */
    const double confidence =
        has_feature(features, kFeatureTerritory) ? territory_confidence(territory_features(position, me)) : 1.0;
    const bool cancelled = cancel_requested();
    const bool exit_territory = has_feature(features, kFeatureTerritory) && confidence < config_.territory_threshold;
    const bool use_garden = !cancelled && !exit_territory;

    /* 手待ちと仕掛けの時機は局面ごとに 1 回だけ作る */
    const std::vector<WaitEdge> waits = waiting_move_graph(position, legal, me);
    const std::optional<WaitEdge> wait = best_wait(waits);
    const bool attack_timing = tempo_state(position, legal, me).desired_attack_timing;

    struct Candidate {
        Move move;
        std::string usi;
        double score;
        bool repeated;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(legal.size());
    for (const Move& move : legal) {
        double score = general_value(position, move);
        if (use_garden) {
            const double garden = garden_value(position, move, me, features, wait, attack_timing, book_entry);
            score = confidence * garden + (1.0 - confidence) * score;
        }
        candidates.push_back(Candidate{move, move_to_usi(move), score, candidate_repeats(position, history, move)});
    }

    /* 千日手でない手を優先し、同点は USI の文字列の小さい方を選ぶ */
    std::optional<std::size_t> best;
    bool any_clean = false;
    for (const Candidate& candidate : candidates) {
        any_clean = any_clean || !candidate.repeated;
    }
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const Candidate& candidate = candidates[i];
        if (any_clean && candidate.repeated) {
            continue;
        }
        if (!best || candidate.score > candidates[*best].score ||
            (candidate.score == candidates[*best].score && candidate.usi < candidates[*best].usi)) {
            best = i;
        }
    }

    const Candidate& chosen = candidates[best.value_or(0)];
    result.best_move = chosen.move;
    result.score_cp = static_cast<std::int32_t>(std::lround(chosen.score * kScoreToCp));
    result.nodes = legal.size();
    result.depth = 1;
    std::string stop = "complete";
    if (cancelled) {
        stop = "cancelled";
    } else if (exit_territory) {
        stop = "territory_exit";
    }
    result.info = "garden_rolland stop=" + stop + " book=" + (book_entry != nullptr ? "miss" : "none") +
                  " territory=" + std::to_string(confidence);
    return result;
}

} /* namespace kadoka::shogi::garden */
