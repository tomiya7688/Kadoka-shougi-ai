#include "kadoka/stardust/stardust_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::stardust {

namespace {

/*
{
  "責務": "SearchBudget: 1回の根手探索で使うノード数と時間の上限を保持する",
  "フィールド": {
    "node_limit": "ノード数の上限",
    "nodes": "使ったノード数",
    "deadline": "時間上限の時刻（空なら時間制限なし）",
    "cancel": "中断要求の旗（null なら中断なし。#556）",
    "exhausted": "上限に達したか（中断を含む）",
    "cancelled": "中断要求で打ち切ったか（#556）"
  }
}
*/
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    const std::atomic<bool>* cancel = nullptr;
    bool exhausted = false;
    bool cancelled = false;
};

/*
{
  "責務": "StrategyEvaluator: 選んだ方策の評価関数（駒の価値の重み付け + 手番側の合法手数の重み付け）を提供する",
  "フィールド": { "params_": "使う方策" },
  "補足": ["駒の価値は alpha_beta::MaterialEvaluator の値を使う", "値は手番側の視点"]
}
*/
class StrategyEvaluator final : public alpha_beta::Evaluator {
  public:
    /*
    {
      "責務": "StrategyEvaluator: 方策を保持する",
      "引数": { "params": "使う方策" },
      "戻り値": { "evaluator": "作った評価関数" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    explicit StrategyEvaluator(StrategyParams params) : params_(params) {}

    /*
    {
      "責務": "evaluate: 局面を手番側の視点の整数スコアにする",
      "処理": [
        "1: 駒の価値を求め、material_percent / 100 を掛ける（整数の切り捨て）",
        "2: 手番側の合法手数に mobility_weight を掛けて加える"
      ],
      "引数": { "position": "評価する局面（変更しない）" },
      "戻り値": { "score": "手番側の視点のスコア" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override {
        const int material = alpha_beta::MaterialEvaluator{}.evaluate(position);
        const std::int64_t scaled =
            static_cast<std::int64_t>(material) * static_cast<std::int64_t>(params_.material_percent) / 100;
        const auto mobility = static_cast<std::int64_t>(shogi::generate_legal_moves(position).size());
        return static_cast<int>(scaled + mobility * static_cast<std::int64_t>(params_.mobility_weight));
    }

  private:
    StrategyParams params_;
};

/*
{
  "責務": "negamax: 固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）",
  "処理": [
    "1: 上限に達していれば打ち切る",
    "2: 中断要求が立っていれば、ノードを数えずに打ち切る（#556）",
    "3: ノードを数え、時間上限を毎ノード確かめる（時間 0 なら最初のノードで打ち切る）",
    "4: 合法手が無ければ詰み点を返す",
    "5: 深さ0なら評価関数の値を返す",
    "6: 子の値の最大を返す"
  ],
  "引数": { "position": "局面", "depth": "残りの深さ", "ply": "根からの手数", "evaluator": "評価関数", "budget": "探索の予算" },
  "戻り値": { "score": "手番側の視点の評価値。予算切れ（中断を含む）の時は budget.exhausted を見る" },
  "副作用": "budget.nodes・budget.exhausted・budget.cancelled を書き換える",
  "エラー": "なし"
}
*/
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.cancel && budget.cancel->load()) {
        budget.exhausted = true;
        budget.cancelled = true;
        return 0;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;
    if (budget.deadline && std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        return 0;
    }

    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }

    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        const shogi::Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, budget);
        if (budget.exhausted) {
            return 0;
        }
        if (score > best) {
            best = score;
        }
    }
    return best;
}

/*
{
  "責務": "make_info: 探索の結果を人間向けの1行の説明にする",
  "引数": {
    "choice": "選んだ方策と根拠（標本の id と方策）",
    "difficulty": "局面の難度の区分",
    "stop": "停止理由の名前（completed・budget_exhausted・cancel・fallback）"
  },
  "戻り値": { "info": "1行の説明" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string make_info(const StrategyChoice& choice, int difficulty, const std::string& stop) {
    const std::string specimen = choice.specimen ? choice.specimen->id : std::string("default");
    return std::string("stardust_specimen specimen=") + specimen +
           " material=" + std::to_string(choice.params.material_percent) +
           " mobility=" + std::to_string(choice.params.mobility_weight) + " difficulty=" + std::to_string(difficulty) +
           " stop=" + stop;
}

} // namespace

/*
{
  "責務": "StardustSpecimenEngine::StardustSpecimenEngine: 標本箱と探索の設定を保持する",
  "処理": ["1: 探索深さと既定のノード数の範囲を確かめる"],
  "引数": { "archive": "標本箱", "options": "探索の設定" },
  "戻り値": { "engine": "作った探索器" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "minimax_depth が1未満、または default_node_limit が1未満の時" }
}
*/
StardustSpecimenEngine::StardustSpecimenEngine(SpecimenArchive archive, StardustOptions options)
    : archive_(std::move(archive)), options_(std::move(options)) {
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
}

/*
{
  "責務": "StardustSpecimenEngine::name: Engineの表示名（Registry ID）を返す",
  "戻り値": { "name": "stardust_specimen" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string StardustSpecimenEngine::name() const {
    return kStardustSpecimenId;
}

/*
{
  "責務": "StardustSpecimenEngine::choose: 局面の難度と相手に応じて、使う方策を選ぶ",
  "処理": ["1: 合法手数から難度の区分を求める", "2: 標本箱から難度と相手に応じて標本を選ぶ", "3: 標本が無ければ既定の方策を使う"],
  "引数": { "position": "選ぶ対象の局面" },
  "戻り値": { "choice": "選んだ方策と根拠" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
StrategyChoice StardustSpecimenEngine::choose(const shogi::Position& position) const {
    StrategyChoice choice;
    const auto legal_count = static_cast<int>(shogi::generate_legal_moves(position).size());
    choice.difficulty = difficulty_bin(legal_count);
    choice.specimen = archive_.select(choice.difficulty, options_.opponent);
    if (choice.specimen) {
        choice.params = choice.specimen->params;
    } else {
        choice.params = default_strategy_params();
    }
    return choice;
}

/*
{
  "責務": "StardustSpecimenEngine::search: 局面の根手を、選んだ方策の評価で選ぶ",
  "処理": [
    "1: 合法手を生成し、無ければ詰み相当の結果を返す",
    "2: 不正な制限（depth_limit・node_limit が 0）は既定値（minimax_depth・default_node_limit）に置き換える",
    "3: 方策を choose で選ぶ",
    "4: 根手を固定深さのminimaxで順に評価する（予算切れ・中断ならその根手を捨てて止める）",
    "5: 評価が終わった根手の最良を返す。1つも終わらなければ合法手の先頭を返す（合法fallback）。停止理由は cancel・budget_exhausted・completed・fallback（#556）"
  ],
  "引数": { "position": "探索する局面（変更しない）", "limits": "探索の制限" },
  "戻り値": { "result": "合法手・評価値（手番側の視点）・ノード数・深さ・方策の説明" },
  "副作用": "なし（局面は変更しない）",
  "エラー": "なし（不正な制限は既定値に置き換える）"
}
*/
shogi::SearchResult StardustSpecimenEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "stardust_specimen no_legal_moves";
        return out;
    }

    const StrategyChoice choice = choose(position);
    const StrategyEvaluator evaluator(choice.params);
    // 不正な制限（0）は既定値に置き換える（search の契約）
    const bool has_depth = limits.depth_limit && *limits.depth_limit > 0;
    const bool has_node = limits.node_limit && *limits.node_limit > 0;
    const int depth = has_depth ? static_cast<int>(*limits.depth_limit) : options_.minimax_depth;

    SearchBudget budget;
    budget.node_limit = has_node ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    budget.cancel = &cancel_;
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }

    std::optional<std::size_t> best_index;
    int best_score = 0;
    for (std::size_t index = 0; index < root_moves.size(); ++index) {
        const shogi::Position child = position.after_move(root_moves[index]);
        const int value = -negamax(child, depth - 1, 1, evaluator, budget);
        if (budget.exhausted) {
            break;
        }
        // 同点は先に評価した根手を残す（生成順で決まり、結果は決定的）
        if (!best_index || value > best_score) {
            best_index = index;
            best_score = value;
        }
    }

    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    // 停止理由: 中断が最優先、次に予算切れ。評価が1つも終わらなければ fallback（#556）
    std::string stop = "completed";
    if (budget.cancelled) {
        stop = "cancel";
    } else if (budget.exhausted) {
        stop = "budget_exhausted";
    }
    if (best_index) {
        out.best_move = root_moves[*best_index];
        out.score_cp = best_score;
        out.info = make_info(choice, choice.difficulty, stop);
    } else {
        // 評価が1つも終わらなかった時は、合法手の先頭を返す（合法fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info = make_info(choice, choice.difficulty, budget.cancelled ? "cancel" : "fallback");
    }
    return out;
}

/*
{
  "責務": "StardustSpecimenEngine::request_cancel: 実行中または次の探索へ中断を要求する",
  "処理": ["1: 中断の旗を立てる（探索の各ノードで確かめられる）"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "cancel_ が true になる",
  "エラー": "なし"
}
*/
void StardustSpecimenEngine::request_cancel() noexcept {
    cancel_.store(true);
}

/*
{
  "責務": "StardustSpecimenEngine::clear_cancel: 中断要求を取り消す",
  "処理": ["1: 中断の旗を下ろす"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "cancel_ が false になる",
  "エラー": "なし"
}
*/
void StardustSpecimenEngine::clear_cancel() noexcept {
    cancel_.store(false);
}

/*
{
  "責務": "make_stardust_participant: 標本箱の内容を含む、Registry 用の競技個体を作る",
  "処理": [
    "1: family・層・種別・モデル参照を設定する",
    "2: 標本箱の内容を digest にし、探索設定の hash に含める",
    "3: 個体のIDを計算する"
  ],
  "引数": { "archive": "個体に含める標本箱", "options": "探索の設定" },
  "戻り値": { "participant": "設定hashとIDを設定した個体" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
kadoka::best::Participant make_stardust_participant(const SpecimenArchive& archive, const StardustOptions& options) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kStardustSpecimenId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kStardustSpecimenId;
    participant.model_version = "v1";
    const std::string archive_digest = kadoka::best::compute_config_hash({{"archive", archive.digest_source()}});
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"minimax_depth", std::to_string(options.minimax_depth)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"archive_digest", archive_digest},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::stardust
