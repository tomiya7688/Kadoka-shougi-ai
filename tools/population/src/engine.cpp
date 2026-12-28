#include "kadoka/population/engine.hpp"

#include "kadoka/population/population_search.hpp"
#include "kadoka/population/pvs_search.hpp"
#include "kadoka/population/telemetry.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::population {

namespace {

/* {
  "責務": "search_kind_name: 探索方法の識別名を返す（identity 用）",
  "処理": ["1: 種類から固定の名前を選ぶ"],
  "引数": {"kind": "探索方法"},
  "戻り値": "名前",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view search_kind_name(SearchKind kind) {
    switch (kind) {
    case SearchKind::PureCountGreedy:
        return "greedy";
    case SearchKind::AlphaBeta:
        return "alphabeta";
    case SearchKind::Pvs:
        return "pvs";
    }
    return "unknown";
}

/* {
  "責務": "validate_config: 設定の値の範囲を確かめる",
  "処理": ["1: 基準の深さが1〜8か確かめる", "2: ノード上限が1以上か確かめる", "3: 時間の基準が指定されていれば1以上か確かめる"],
  "引数": {"config": "検証する設定"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外なら std::invalid_argument"
} */
void validate_config(const SakeyoiConfig& config) {
    if (config.base_depth < 1 || config.base_depth > 8)
        throw std::invalid_argument("base_depth must be between 1 and 8");
    if (config.node_limit < 1)
        throw std::invalid_argument("node_limit must be 1 or more");
    if (config.time_budget_ms && *config.time_budget_ms < 1)
        throw std::invalid_argument("time_budget_ms must be 1 or more");
}

/* {
  "責務": "phase_depth_delta: 段階ごとの深さの増減を返す",
  "処理": ["1: 序盤は -1、中盤は 0、終盤は +1 を返す"],
  "引数": {"phase": "段階"},
  "戻り値": "深さの増減",
  "副作用": "なし",
  "エラー": "なし"
} */
int phase_depth_delta(Phase phase) {
    switch (phase) {
    case Phase::Opening:
        return -1;
    case Phase::Middlegame:
        return 0;
    case Phase::Endgame:
        return 1;
    }
    return 0;
}

/* {
  "責務": "phase_time_percent: 段階ごとの時間の割合（％）を返す",
  "処理": ["1: 序盤は 50、中盤は 100、終盤は 150 を返す"],
  "引数": {"phase": "段階"},
  "戻り値": "時間の割合（％）",
  "副作用": "なし",
  "エラー": "なし"
} */
int phase_time_percent(Phase phase) {
    switch (phase) {
    case Phase::Opening:
        return 50;
    case Phase::Middlegame:
        return 100;
    case Phase::Endgame:
        return 150;
    }
    return 100;
}

} // namespace

/* {
  "責務": "config_identity: 設定から、チェックポイントと League 参加者を結ぶ identity 文字列を作る",
  "処理": ["1: 公式AIの識別子を先頭に置く", "2: 探索・評価・重み・リスク・時間・ノード上限を固定順で連結する", "3: 実際には使わない評価器・玉安全の項は none と書く（純粋な個体数の greedy、学習型の探索では玉安全を使わない）", "4: 学習型で評価器を使う時だけ重みの digest を入れる"],
  "引数": {"config": "設定", "model_digest": "学習型のモデルの digest（使わない場合は空）"},
  "戻り値": "同じ設定なら同じ identity",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string config_identity(const SakeyoiConfig& config, std::string_view model_digest) {
    // greedy は評価器を使わず、学習型の探索は玉安全の項を使わない。identity は実際の指し方に合わせる
    const bool greedy = config.search == SearchKind::PureCountGreedy;
    const bool learned = !greedy && config.evaluator == EvaluatorKind::Learned;
    const bool king_safety = !greedy && !learned && config.king_safety_percent > 0;
    std::string id = std::string(kSakeyoiAmebaId);
    id += "/search=" + std::string(search_kind_name(config.search));
    id += "/evaluator=" + std::string(greedy ? "none" : (learned ? "learned" : "population"));
    id += "/depth=" + std::to_string(config.base_depth);
    id += "/phase_depth=" + std::string(config.phase_depth ? "on" : "off");
    id += "/time_ms=" + (config.time_budget_ms ? std::to_string(*config.time_budget_ms) : std::string("none"));
    id += "/per_piece=" + std::to_string(config.weights.per_piece);
    id += "/correction=" + std::to_string(config.weights.piece_value_correction_percent);
    id += "/risk=" + std::string(config.risk == RiskMode::Adaptive ? "adaptive" : "fixed");
    id += "/nodes=" + std::to_string(config.node_limit);
    id += "/king_safety=" + (greedy || learned ? std::string("none") : std::to_string(config.king_safety_percent));
    id += "/model=" + (learned && !model_digest.empty() ? std::string(model_digest) : std::string("none"));
    return id;
}

/* {
  "責務": "phase_of: 局面の段階を決める",
  "処理": ["1: 手数が kOpeningMaxPly 以下なら序盤", "2: 盤上の玉以外の駒が kEndgameMaxBoardPieces 以下なら終盤", "3: それ以外は中盤"],
  "引数": {"position": "局面（変更しない）"},
  "戻り値": "段階",
  "副作用": "なし",
  "エラー": "なし"
} */
Phase phase_of(const shogi::Position& position) {
    if (position.ply() <= static_cast<std::uint32_t>(kOpeningMaxPly))
        return Phase::Opening;
    int pieces = 0;
    for (const auto& piece : position.board()) {
        if (!piece.empty() && piece.type != shogi::PieceType::King)
            ++pieces;
    }
    return pieces <= kEndgameMaxBoardPieces ? Phase::Endgame : Phase::Middlegame;
}

/* {
  "責務": "adaptive_correction_percent: 手番側の個体数の先行の度合いから、駒価値補正の割合を決める（適応リスク）",
  "処理": ["1: 先行が kAheadMarginPieces 以上なら kAdaptiveCorrectionAhead（個体数を守る）", "2: 遅れが kAheadMarginPieces 以上なら kAdaptiveCorrectionBehind（駒価値も見る）", "3: それ以外は kAdaptiveCorrectionNeutral"],
  "引数": {"lead": "手番側の個体数 − 相手の個体数"},
  "戻り値": "補正の割合（％）",
  "副作用": "なし",
  "エラー": "なし"
} */
int adaptive_correction_percent(int lead) {
    if (lead >= kAheadMarginPieces)
        return kAdaptiveCorrectionAhead;
    if (lead <= -kAheadMarginPieces)
        return kAdaptiveCorrectionBehind;
    return kAdaptiveCorrectionNeutral;
}

/* {
  "責務": "SakeyoiEngine::SakeyoiEngine: 設定を検証して公式AIを作る",
  "処理": ["1: 基準の深さ・ノード上限・時間を検証する", "2: 学習型なのにモデルが無ければ拒否する", "3: 学習型の評価関数を一度だけ作って保持する（手ごとの複製を無くす）"],
  "引数": {"config": "設定", "model": "学習型の予測モデル"},
  "戻り値": "作った公式AI",
  "副作用": "なし",
  "エラー": "設定が不正、または学習型でモデルが無ければ std::invalid_argument"
} */
SakeyoiEngine::SakeyoiEngine(SakeyoiConfig config, std::optional<ForecastModel> model)
    : config_(config), model_(std::move(model)) {
    validate_config(config_);
    if (config_.evaluator == EvaluatorKind::Learned && !model_)
        throw std::invalid_argument("a learned evaluator needs a forecast model");
    if (config_.evaluator == EvaluatorKind::Learned && config_.search != SearchKind::PureCountGreedy)
        learned_.emplace(*model_);
}

/* {
  "責務": "SakeyoiEngine::choose_move: 局面の段階・リスクに応じた設定で、手番側の着手を1手選ぶ",
  "処理": ["1: 段階から深さと時間を決める", "2: 適応リスクなら補正の割合を決める", "3: 設定された探索で最善手を求める"],
  "引数": {"position": "局面（変更しない）"},
  "戻り値": "選んだ手（合法手が無ければ空）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::optional<shogi::Move> SakeyoiEngine::choose_move(const shogi::Position& position) const {
    const Phase phase = phase_of(position);
    int depth = config_.base_depth;
    if (config_.phase_depth)
        depth = std::max(1, depth + phase_depth_delta(phase));

    alpha_beta::SearchOptions options;
    options.max_depth = depth;
    options.node_limit = config_.node_limit;
    if (config_.time_budget_ms) {
        const std::int64_t scaled = *config_.time_budget_ms * phase_time_percent(phase) / 100;
        options.time_limit_ms = std::max<std::int64_t>(1, scaled);
    }

    PopulationWeights weights = config_.weights;
    if (config_.risk == RiskMode::Adaptive) {
        const shogi::Color own = position.side_to_move();
        const int lead =
            count_side_population(position, own).total - count_side_population(position, shogi::opposite(own)).total;
        weights.piece_value_correction_percent = adaptive_correction_percent(lead);
    }

    if (config_.search == SearchKind::PureCountGreedy)
        return PopulationSearch(weights).select_pure_count_greedy(position).move;

    if (config_.evaluator == EvaluatorKind::Learned) {
        const LearnedPopulationEvaluator& evaluator = *learned_;
        if (config_.search == SearchKind::Pvs)
            return pvs_search(evaluator, position, options).best_move;
        return alpha_beta::AlphaBetaSearch(evaluator).search(position, options).best_move;
    }
    if (config_.king_safety_percent > 0) {
        const KingAwarePopulationEvaluator evaluator(weights, config_.king_safety_percent);
        if (config_.search == SearchKind::Pvs)
            return pvs_search(evaluator, position, options).best_move;
        return alpha_beta::AlphaBetaSearch(evaluator).search(position, options).best_move;
    }
    const PopulationEvaluator evaluator(weights);
    if (config_.search == SearchKind::Pvs)
        return pvs_search(evaluator, position, options).best_move;
    return alpha_beta::AlphaBetaSearch(evaluator).search(position, options).best_move;
}

/* {
  "責務": "SakeyoiEngine::identity: この公式AIの identity 文字列を返す",
  "処理": ["1: 設定と学習型のモデルの digest から config_identity を作る"],
  "引数": {},
  "戻り値": "identity",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string SakeyoiEngine::identity() const {
    return config_identity(config_, model_ ? std::string_view(model_->digest()) : std::string_view());
}

/* {
  "責務": "reference_variants: 参照変種（pure_piece_population_maximizer_v1、pure_capture_growth_search_v1）の一覧を返す",
  "処理": ["1: 1手読みの個体数 greedy を pure_piece_population_maximizer_v1 とする", "2: 深さ2の個体数探索を pure_capture_growth_search_v1 とする"],
  "引数": {},
  "戻り値": "参照変種の一覧（登録名の順）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<ReferenceVariant> reference_variants() {
    SakeyoiConfig greedy;
    greedy.search = SearchKind::PureCountGreedy;
    greedy.base_depth = 1;
    greedy.phase_depth = false;

    SakeyoiConfig growth;
    growth.search = SearchKind::AlphaBeta;
    growth.base_depth = 2;
    growth.phase_depth = false;

    return {
        ReferenceVariant{"pure_capture_growth_search_v1", growth},
        ReferenceVariant{"pure_piece_population_maximizer_v1", greedy},
    };
}

/* {
  "責務": "make_manifest: エンジンから manifest を作る",
  "処理": ["1: 識別子・名前・版を固定値で入れる", "2: identity を入れる", "3: League 登録は未登録と記録する（依存 #323）"],
  "引数": {"engine": "公式AI"},
  "戻り値": "manifest",
  "副作用": "なし",
  "エラー": "なし"
} */
SakeyoiManifest make_manifest(const SakeyoiEngine& engine) {
    SakeyoiManifest manifest;
    manifest.id = kSakeyoiAmebaId;
    manifest.name = kSakeyoiAmebaName;
    manifest.version = "v1";
    manifest.participant_identity = engine.identity();
    manifest.registration = "未登録（依存: #323 League 登録、#205 参加者登録。登録方式は未確定）";
    return manifest;
}

/* {
  "責務": "manifest_json: manifest を1行の JSON 風テキストにする",
  "処理": ["1: 項目を固定順に並べる", "2: 文字列の \" と \\ を逃がして出す"],
  "引数": {"manifest": "manifest"},
  "戻り値": "JSON テキスト",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string manifest_json(const SakeyoiManifest& manifest) {
    auto quote = [](const std::string& text) {
        std::string out = "\"";
        for (const char c : text) {
            if (c == '"' || c == '\\')
                out += '\\';
            out += c;
        }
        return out + "\"";
    };
    return "{\"id\": " + quote(manifest.id) + ", \"name\": " + quote(manifest.name) +
           ", \"version\": " + quote(manifest.version) +
           ", \"participant_identity\": " + quote(manifest.participant_identity) +
           ", \"registration\": " + quote(manifest.registration) + "}";
}

} // namespace kadoka::population
