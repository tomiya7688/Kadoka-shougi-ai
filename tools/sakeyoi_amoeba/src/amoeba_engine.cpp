#include "kadoka/amoeba/amoeba_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::amoeba {

namespace {

/*
{
  "責務": { "is_capture_move": "指し手が手番の相手の駒のある升への移動かを判定する" },
  "引数": {
    "position": "指し手の前の局面",
    "move": "判定する指し手"
  },
  "戻り値": { "capture": "捕獲なら true" },
  "副作用": { "なし": "読み取りのみ" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool is_capture_move(const shogi::Position& position, const shogi::Move& move) {
    const shogi::Piece& target = position.at(move.to);
    return !target.empty() && target.color != position.side_to_move();
}

/*
{
  "責務": { "loses_by_perpetual": "指し手の後の履歴で、指した側が連続王手の千日手の負けになるかを Core で調べる" },
  "処理": [
    "履歴に指し手の後の局面を足した列を作る",
    "adjudicate_repetition で末尾の局面を判定する",
    "指した側の色に対応する連続王手負けなら true"
  ],
  "引数": {
    "position": "指す前の局面",
    "move": "調べる指し手",
    "history": "指す前までの履歴（末尾は position）"
  },
  "戻り値": { "loses": "指した側が連続王手の千日手で負けなら true" },
  "副作用": { "なし": "履歴は複製して使う" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool loses_by_perpetual(const shogi::Position& position, const shogi::Move& move,
                        std::span<const shogi::Position> history) {
    std::vector<shogi::Position> extended(history.begin(), history.end());
    extended.push_back(position.after_move(move));
    const shogi::RepetitionResult result = shogi::adjudicate_repetition(extended);
    if (position.side_to_move() == shogi::Color::Black) {
        return result.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck;
    }
    return result.status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck;
}

/*
{
  "責務": { "makes_repetition_draw": "指し手の後の履歴で、Core が千日手の引分けと判定するかを調べる" },
  "処理": [
    "履歴に指し手の後の局面を足した列を作る",
    "adjudicate_repetition で末尾の局面を判定し、Draw なら true"
  ],
  "引数": {
    "position": "指す前の局面",
    "move": "調べる指し手",
    "history": "指す前までの履歴（末尾は position）"
  },
  "戻り値": { "draw": "千日手の引分けなら true（連続王手の負けは含めない）" },
  "副作用": { "なし": "履歴は複製して使う" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool makes_repetition_draw(const shogi::Position& position, const shogi::Move& move,
                           std::span<const shogi::Position> history) {
    std::vector<shogi::Position> extended(history.begin(), history.end());
    extended.push_back(position.after_move(move));
    return shogi::adjudicate_repetition(extended).status == shogi::RepetitionStatus::Draw;
}

/*
{
  "責務": { "validate_options": "設定の範囲を検査する" },
  "処理": [
    "max_depth と default_node_limit が1未満なら例外",
    "capture_extension_plies が負なら例外",
    "重みを PopulationEvaluator で検査する"
  ],
  "引数": { "options": "検査する設定" },
  "戻り値": { "なし": "問題が無ければ何もしない" },
  "副作用": { "なし": "例外のみを投げる" },
  "エラー": { "std::invalid_argument": "範囲外の設定" }
}
*/
void validate_options(const AmoebaOptions& options) {
    if (options.max_depth < 1) {
        throw std::invalid_argument("max_depth must be at least 1");
    }
    if (options.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (options.capture_extension_plies < 0) {
        throw std::invalid_argument("capture_extension_plies must not be negative");
    }
    // 重みの検査は評価関数の構築に任せる
    const PopulationEvaluator check(options.weights);
    (void)check;
}

} // namespace

/*
{
  "責務": { "failure_kind_name": "失敗類型を保存形式の固定名へ変換する" },
  "引数": { "kind": "変換する失敗類型" },
  "戻り値": { "name": "snake_case の固定名" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "既知の値のみを扱う" }
}
*/
std::string_view failure_kind_name(FailureKind kind) noexcept {
    switch (kind) {
    case FailureKind::DrunkCapture:
        return "drunk_capture";
    case FailureKind::PopulationCollapse:
        return "population_collapse";
    case FailureKind::BadTrade:
        return "bad_trade";
    case FailureKind::KingNeglect:
        return "king_neglect";
    case FailureKind::Hoarding:
        return "hoarding";
    case FailureKind::FalseGrowth:
        return "false_growth";
    case FailureKind::ValueBlindness:
        return "value_blindness";
    case FailureKind::GrowthStagnation:
        return "growth_stagnation";
    }
    return "unknown";
}

/*
{
  "責務": { "pure_population_options": "個体数だけで根手を選ぶPure版の設定を返す" },
  "処理": ["深さ1、駒価値の補正0、捕獲延長0の設定を作る"],
  "戻り値": { "options": "Pure版の設定" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
AmoebaOptions pure_population_options() {
    AmoebaOptions options;
    options.name = "pure_piece_population_maximizer_v1";
    options.max_depth = 1;
    options.weights.material_percent = 0;
    options.capture_extension_plies = 0;
    return options;
}

/*
{
  "責務": { "pure_capture_growth_options": "捕獲の延長を持つ参照版（pure_capture_growth_search_v1）の設定を返す" },
  "処理": ["深さ2、駒価値の補正0、捕獲延長1の設定を作る（#317 の参照候補、数値は暫定 #325）"],
  "戻り値": { "options": "参照版の設定" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
AmoebaOptions pure_capture_growth_options() {
    AmoebaOptions options;
    options.name = "pure_capture_growth_search_v1";
    options.max_depth = 2; // 暫定値 #325
    options.weights.material_percent = 0;
    options.capture_extension_plies = 1; // 暫定値 #325
    return options;
}

/*
{
  "責務": { "ab_comparison_variants": "A/B比較の方式のうち、既存の設定だけで作れる3方式を返す" },
  "処理": [
    "深さ1・捕獲延長0・駒価値0の個体数だけの貪欲方式を作る（pure_count_greedy）",
    "深さ2・捕獲延長0・駒価値0の1手先の応手を見る方式を作る（count_shallow_reply）",
    "既定の深さ（3）・捕獲延長1・駒価値0のαβ方式を作る（population_alpha_beta）"
  ],
  "戻り値": { "variants": "方式の固定名と設定の一覧（上の順）" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" },
  "補足": ["深さ・捕獲延長は #325 の既存の値（公式版・Pure版・参照版）の桁に合わせた。Issue #325 は数値を指定していない"]
}
*/
std::vector<AbComparisonVariant> ab_comparison_variants() {
    AmoebaOptions count_greedy;
    count_greedy.name = "ab_pure_count_greedy_v1";
    count_greedy.max_depth = 1;
    count_greedy.weights.material_percent = 0;
    count_greedy.capture_extension_plies = 0;

    AmoebaOptions shallow_reply;
    shallow_reply.name = "ab_count_shallow_reply_v1";
    shallow_reply.max_depth = 2;
    shallow_reply.weights.material_percent = 0;
    shallow_reply.capture_extension_plies = 0;

    AmoebaOptions alpha_beta;
    alpha_beta.name = "ab_population_alpha_beta_v1";
    alpha_beta.weights.material_percent = 0;

    return {
        AbComparisonVariant{"pure_count_greedy", count_greedy},
        AbComparisonVariant{"count_shallow_reply", shallow_reply},
        AbComparisonVariant{"population_alpha_beta", alpha_beta},
    };
}

/*
{
  "責務": { "SakeyoiAmoebaEngine": "設定を検査して探索器を作る" },
  "引数": { "options": "探索の設定" },
  "戻り値": { "engine": "作った探索器" },
  "エラー": { "std::invalid_argument": "範囲外の設定" }
}
*/
SakeyoiAmoebaEngine::SakeyoiAmoebaEngine(AmoebaOptions options) : options_(std::move(options)) {
    validate_options(options_);
}

/*
{
  "責務": { "name": "Engine の表示名を返す" },
  "戻り値": { "name": "設定の name" },
  "副作用": { "なし": "読み取りのみ" },
  "エラー": { "なし": "例外を投げない" }
}
*/
std::string SakeyoiAmoebaEngine::name() const {
    return options_.name;
}

/*
{
  "責務": { "history_aware": "履歴つき search を使うかを返す" },
  "戻り値": { "aware": "千日手の判定に履歴を使うため true" },
  "副作用": { "なし": "読み取りのみ" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool SakeyoiAmoebaEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴なしで根手を選ぶ（千日手の回避は行わない）" },
  "処理": ["run に履歴なしで委譲する"],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "時間・ノード・深さの制限"
  },
  "戻り値": { "result": "合法手・評価値（手番側の視点）・ノード数・深さ・説明" },
  "副作用": { "telemetry_": "直前の観測値を書き換える" },
  "エラー": { "なし": "不正な制限は既定値へ置き換える" }
}
*/
shogi::SearchResult SakeyoiAmoebaEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    return run(position, limits, false, {});
}

/*
{
  "責務": { "search": "履歴つきの要求で根手を選び、連続王手の千日手で負ける手を避ける" },
  "処理": [
    "履歴が空なら例外",
    "履歴の末尾と探索局面が一致しなければ例外",
    "run に履歴つきで委譲する"
  ],
  "引数": { "request": "局面・制限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "副作用": { "telemetry_": "観測値を書き換える" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
shogi::SearchResult SakeyoiAmoebaEngine::search(const shogi::SearchRequest& request) {
    if (request.history.positions.empty()) {
        throw std::invalid_argument("search request history must not be empty");
    }
    if (!shogi::detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return run(request.position, request.limits, true, request.history.positions);
}

/*
{
  "責務": { "last_telemetry": "直前の根手選択の観測値を返す" },
  "戻り値": { "telemetry": "直前の観測値（まだ選択していなければ既定値）" },
  "副作用": { "なし": "読み取りのみ" },
  "エラー": { "なし": "例外を投げない" }
}
*/
const AmoebaTelemetry& SakeyoiAmoebaEngine::last_telemetry() const noexcept {
    return telemetry_;
}

/*
{
  "責務": { "run": "根手を選ぶ共通処理" },
  "処理": [
    "合法手を生成し、無ければ負けの評価を返す",
    "捕獲手の分析を行い、観測値に記録する",
    "αβ探索を反復深化で行い、捕獲する根手には探索延長を与える",
    "履歴がある時は連続王手の千日手で負ける根手を他の合法手へ置き換える",
    "観測値を telemetry_ に保存する"
  ],
  "引数": {
    "position": "探索する局面",
    "limits": "探索の制限",
    "use_history": "履歴を使うか",
    "history": "履歴（use_history が true の時だけ使う）"
  },
  "戻り値": { "result": "探索結果。合法手が無ければ best_move は空" },
  "副作用": { "telemetry_": "観測値を書き換える" },
  "エラー": { "なし": "例外を投げない" }
}
*/
shogi::SearchResult SakeyoiAmoebaEngine::run(const shogi::Position& position, const shogi::SearchLimits& limits,
                                             bool use_history, std::span<const shogi::Position> history) {
    shogi::SearchResult out;
    const shogi::Color mover = position.side_to_move();
    telemetry_ = AmoebaTelemetry{};
    telemetry_.before = count_population(position, mover);

    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = options_.name + " no_legal_moves";
        return out;
    }

    const auto captures = analyze_captures(position);
    telemetry_.captures = static_cast<int>(captures.size());
    for (const CaptureInfo& capture : captures) {
        if (capture.recapturable) {
            ++telemetry_.recapturable;
        }
    }

    const int depth = limits.depth_limit ? std::max(1, static_cast<int>(*limits.depth_limit)) : options_.max_depth;
    alpha_beta::SearchOptions search_options;
    search_options.max_depth = depth;
    search_options.node_limit = limits.node_limit
                                    ? static_cast<std::int64_t>(std::max<std::uint64_t>(1, *limits.node_limit))
                                    : options_.default_node_limit;
    if (limits.time_limit) {
        search_options.time_limit_ms = std::max<std::int64_t>(1, limits.time_limit->count());
    }
    const int extension = options_.capture_extension_plies;
    search_options.root_extension = [&position, extension](const shogi::Move& move) {
        return is_capture_move(position, move) ? extension : 0;
    };

    const PopulationEvaluator evaluator(options_.weights);
    const alpha_beta::AlphaBetaSearch searcher(evaluator);
    const alpha_beta::SearchResult searched = searcher.search(position, search_options);

    shogi::Move chosen = searched.best_move ? *searched.best_move : root_moves.front();
    int score = searched.score;
    if (use_history && options_.score_repetition_draw) {
        for (const shogi::Move& move : root_moves) {
            if (makes_repetition_draw(position, move, history)) {
                ++telemetry_.repetition_draw_moves;
            }
        }
        if (telemetry_.repetition_draw_moves > 0) {
            // 千日手の引分けは0点とし、負けになる根手を除いた各根手を1手先の評価で比べる（暫定 #325）
            int best_value = std::numeric_limits<int>::min();
            bool found = false;
            for (const shogi::Move& move : root_moves) {
                if (loses_by_perpetual(position, move, history)) {
                    continue;
                }
                const int value =
                    makes_repetition_draw(position, move, history) ? 0 : -evaluator.evaluate(position.after_move(move));
                if (!found || value > best_value) {
                    best_value = value;
                    chosen = move;
                    found = true;
                }
            }
            if (found) {
                score = best_value;
            }
        }
    }
    if (use_history && options_.avoid_perpetual_loss && loses_by_perpetual(position, chosen, history)) {
        // 自軍が連続王手の千日手で負ける根手は、他に合法な手があれば置き換える
        for (const shogi::Move& move : root_moves) {
            if (!loses_by_perpetual(position, move, history)) {
                chosen = move;
                telemetry_.repetition_override = true;
                score = -evaluator.evaluate(position.after_move(move));
                break;
            }
        }
    }

    telemetry_.after = count_population(position.after_move(chosen), mover);
    telemetry_.depth_reached = searched.depth_reached;
    telemetry_.nodes = static_cast<std::uint64_t>(searched.nodes);

    out.best_move = chosen;
    out.score_cp = score;
    out.nodes = telemetry_.nodes;
    out.depth = static_cast<unsigned>(std::max(0, searched.depth_reached));
    const std::string stop = searched.depth_reached < depth ? "budget" : "depth_limit";
    out.info = options_.name + " own=" + std::to_string(telemetry_.before.own_total) +
               " enemy=" + std::to_string(telemetry_.before.enemy_total) +
               " own_after=" + std::to_string(telemetry_.after.own_total) +
               " captures=" + std::to_string(telemetry_.captures) +
               " recapturable=" + std::to_string(telemetry_.recapturable) +
               " depth=" + std::to_string(searched.depth_reached) + " stop=" + stop +
               " repetition_override=" + (telemetry_.repetition_override ? "1" : "0") +
               " repetition_draw_moves=" + std::to_string(telemetry_.repetition_draw_moves);
    return out;
}

/*
{
  "責務": { "make_sakeyoi_amoeba_participant": "Registry に登録する 酒酔いアメーバ の競技個体を作る" },
  "処理": [
    "family・モデル参照・層・種別を設定する",
    "探索・評価・時間管理の設定をそれぞれ hash にする",
    "個体の ID を計算する"
  ],
  "引数": { "options": "個体の設定。既定は公式版" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
kadoka::best::Participant make_sakeyoi_amoeba_participant(const AmoebaOptions& options) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = options.name;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = options.name;
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"name", options.name},
        {"max_depth", std::to_string(options.max_depth)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"capture_extension_plies", std::to_string(options.capture_extension_plies)},
        {"avoid_perpetual_loss", options.avoid_perpetual_loss ? "1" : "0"},
        {"score_repetition_draw", options.score_repetition_draw ? "1" : "0"},
        {"population", std::to_string(options.weights.population)},
        {"material_percent", std::to_string(options.weights.material_percent)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "make_sakeyoi_amoeba_manifest": "公式「酒酔いアメーバ」の kadoka.best_manifest.v1 を作る（raw 層、モデル参照と設定 hash を含む）" },
  "処理": [
    "layer を raw、model を name と version v1 にする",
    "探索・評価の設定を config に入れ、refresh_config_hash で hash を計算する",
    "validate_manifest で検査できる形にして返す"
  ],
  "引数": { "options": "公式版の設定。既定は公式版" },
  "戻り値": { "manifest": "設定 hash を含む manifest" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない（検証は呼び出し側の validate_manifest で行う）" },
  "補足": ["package_version は 1.0.0 の暫定値 #325"]
}
*/
kadoka::best::KadokaBestManifest make_sakeyoi_amoeba_manifest(const AmoebaOptions& options) {
    kadoka::best::KadokaBestManifest manifest;
    manifest.layer = kadoka::best::LayerType::raw;
    manifest.package_version = "1.0.0"; // 暫定値 #325
    manifest.model = kadoka::best::ArtifactReference{options.name, "v1"};
    manifest.config = {
        {"name", options.name},
        {"max_depth", std::to_string(options.max_depth)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"capture_extension_plies", std::to_string(options.capture_extension_plies)},
        {"avoid_perpetual_loss", options.avoid_perpetual_loss ? "1" : "0"},
        {"score_repetition_draw", options.score_repetition_draw ? "1" : "0"},
        {"population", std::to_string(options.weights.population)},
        {"material_percent", std::to_string(options.weights.material_percent)},
    };
    kadoka::best::refresh_config_hash(manifest);
    return manifest;
}

} // namespace kadoka::amoeba
