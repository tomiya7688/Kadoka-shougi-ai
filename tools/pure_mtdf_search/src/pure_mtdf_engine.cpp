#include "kadoka/mtdf/pure_mtdf_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace kadoka::mtdf {

namespace {

// {
//   責務: [make_info: 探索の結果を人間向けの1行の説明にする],
//   引数: [options: 探索の既定の設定] [result: MTD(f)探索の結果],
//   戻り値: [info: 1行の説明],
//   処理: [1: 深さ・零窓探索の回数・停止理由を連結する] [2: 停止理由は途中終了・完了・合法fallbackのいずれか]
// }
std::string make_info(const MtdfResult& result) {
    std::string stop = "completed";
    if (result.depth_reached == 0) {
        stop = "fallback";
    } else if (result.stopped) {
        stop = "budget_exhausted";
    }
    return std::string("pure_mtdf_search depth=") + std::to_string(result.depth_reached) +
           " zero_window_searches=" + std::to_string(result.zero_window_searches) +
           " tt_entries=" + std::to_string(result.tt_entries) + " stop=" + stop;
}

} // namespace

// {
//   責務: [PureMtdfSearchEngine: 探索の既定の設定を保持して探索器を作る],
//   引数: [options: 探索の既定の設定],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [max_depth が0以下、default_node_limit が0、置換表を使う時に tt_max_entries が0ならinvalid_argument]
// }
PureMtdfSearchEngine::PureMtdfSearchEngine(PureMtdfOptions options) : options_(options) {
    if (options_.max_depth <= 0) {
        throw std::invalid_argument("max_depth must be 1 or more");
    }
    if (options_.default_node_limit == 0) {
        throw std::invalid_argument("default_node_limit must be 1 or more");
    }
    if (options_.use_transposition_table && options_.tt_max_entries == 0) {
        throw std::invalid_argument("tt_max_entries must be 1 or more when the table is used");
    }
}

// {
//   責務: [name: Engineの表示名（Registry ID）を返す],
//   戻り値: [name: "pure_mtdf_search"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string PureMtdfSearchEngine::name() const {
    return kPureMtdfSearchId;
}

// {
//   責務: [search: 局面の根手をMTD(f)探索で選ぶ],
//   処理: [1: 合法手が無ければ詰み点を返す] [2: 制限を決め、MtdfSearch で探索する] [3: 結果を SearchResult に写す],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限],
//   戻り値: [result: 合法手・評価値・ノード数・深さ・説明],
//   副作用: [なし（局面は変更しない）],
//   エラー: [なし（不正な制限は既定値に置き換える）]
// }
shogi::SearchResult PureMtdfSearchEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    return run(position, limits, {});
}

// {
//   責務: [history_aware: 履歴つき探索で千日手を使うことを示す],
//   引数: [なし],
//   戻り値: [aware: 常に true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool PureMtdfSearchEngine::history_aware() const {
    return true;
}

// {
//   責務: [search: 対局の局面列から千日手を判定して根手を選ぶ],
//   処理: [1: 局面列が空でないことを確かめる] [2: run に局面列を渡す（末尾の一致は MtdfSearch が検証する）],
//   引数: [request: 局面・制限・局面列],
//   戻り値: [result: Engine の形式の結果],
//   副作用: [なし],
//   エラー: [局面列が空、または末尾が局面と違う時は std::invalid_argument]
// }
shogi::SearchResult PureMtdfSearchEngine::search(const shogi::SearchRequest& request) {
    if (request.history.positions.empty()) {
        throw std::invalid_argument("search request history must not be empty");
    }
    return run(request.position, request.limits, request.history.positions);
}

// {
//   責務: [run: 制限と局面列から探索の設定を作って探索する],
//   処理: [1: 不正な制限を既定値にする] [2: MtdfSearch で探索する] [3: 結果を SearchResult に写す],
//   引数: [position: 局面] [limits: 制限] [history: 対局の局面列],
//   戻り値: [result: Engine の形式の結果],
//   副作用: [なし],
//   エラー: [局面列の末尾が局面と違う時は std::invalid_argument]
// }
shogi::SearchResult PureMtdfSearchEngine::run(const shogi::Position& position, const shogi::SearchLimits& limits,
                                              std::span<const shogi::Position> history) const {
    // 深さは0か int の上限を超える時、ノード数は0の時に既定値へ置き換える。時間は0以下の時に制限なしにする
    MtdfOptions search_options;
    const unsigned max_int_depth = static_cast<unsigned>(std::numeric_limits<int>::max());
    const bool depth_in_range = limits.depth_limit && *limits.depth_limit > 0 && *limits.depth_limit <= max_int_depth;
    search_options.max_depth = depth_in_range ? static_cast<int>(*limits.depth_limit) : options_.max_depth;
    search_options.node_limit =
        (limits.node_limit && *limits.node_limit > 0) ? *limits.node_limit : options_.default_node_limit;
    if (limits.time_limit && limits.time_limit->count() > 0) {
        search_options.time_limit = limits.time_limit;
    }
    search_options.use_transposition_table = options_.use_transposition_table;
    search_options.tt_max_entries = options_.tt_max_entries;
    search_options.use_previous_guess = options_.use_previous_guess;
    search_options.driver = options_.driver;
    search_options.cancel = options_.cancel;
    search_options.history = history;

    const alpha_beta::MaterialEvaluator evaluator;
    const MtdfSearch search_engine(evaluator);
    const MtdfResult result = search_engine.search(position, search_options);

    shogi::SearchResult out;
    out.nodes = result.nodes;
    out.depth = static_cast<unsigned>(result.depth_reached);
    out.score_cp = result.score;
    if (result.best_move) {
        out.best_move = *result.best_move;
    }
    out.info = make_info(result);
    return out;
}

// {
//   責務: [make_pure_mtdf_participant: Registryに登録する pure_mtdf_search の競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 既定設定の各hashを compute_config_hash で作る] [3: 個体のIDを計算する],
//   引数: [なし],
//   戻り値: [participant: 設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_pure_mtdf_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kPureMtdfSearchId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kPureMtdfSearchId;
    participant.model_version = "v0";
    const PureMtdfOptions defaults;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"max_depth", std::to_string(defaults.max_depth)},
        {"default_node_limit", std::to_string(defaults.default_node_limit)},
        {"use_transposition_table", defaults.use_transposition_table ? "1" : "0"},
        {"tt_max_entries", std::to_string(defaults.tt_max_entries)},
        {"use_previous_guess", defaults.use_previous_guess ? "1" : "0"},
        {"evaluator", "material"},
        {"learning", "none"},
        {"history", "repetition"},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::mtdf
