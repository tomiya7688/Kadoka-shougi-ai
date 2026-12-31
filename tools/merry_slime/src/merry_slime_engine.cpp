#include "kadoka/merry_slime/merry_slime_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::merry_slime {

namespace {

/*
{
  "責務": { "terminal_child_score": "子局面の終局判定を、子の手番側の視点の評価値（cp）にする" },
  "処理": [
    "勝者が子の手番側なら詰み点を返す",
    "敗者が子の手番側なら負けの詰み点を返す",
    "どちらも無い（引分）なら 0 を返す"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "side": "子局面の手番"
  },
  "戻り値": { "score": "子の手番側の視点の評価値（cp）" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
int terminal_child_score(const shogi::TerminalPositionResult& terminal, shogi::Color side) {
    if (terminal.winner) {
        return *terminal.winner == side ? alpha_beta::kMateScore : -alpha_beta::kMateScore;
    }
    if (terminal.loser) {
        return *terminal.loser == side ? -alpha_beta::kMateScore : alpha_beta::kMateScore;
    }
    return 0;
}

/*
{
  "責務": { "to_node_budget": "uint64 のノード上限を、探索器が受け取る int64 の範囲へ丸める" },
  "処理": ["int64 の最大値を超える値は最大値にする"],
  "引数": { "limit": "利用者が指定したノード上限" },
  "戻り値": { "budget": "int64 で表せるノード上限" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
std::int64_t to_node_budget(std::uint64_t limit) {
    constexpr auto kMax = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    return static_cast<std::int64_t>(std::min(limit, kMax));
}

} // namespace

/*
{
  "責務": { "EvaluatorComponent": "評価関数と統合パラメータを受け取り成分を作る" },
  "引数": {
    "name": "成分の表示名",
    "evaluator": "包む評価関数（空不可）",
    "scale_cp": "尺度（正の有限値）",
    "weight": "重み（0以上の有限値）",
    "confidence": "信頼度（0以上1以下）"
  },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "evaluatorが空、または尺度・重み・信頼度が範囲外" }
}
*/
EvaluatorComponent::EvaluatorComponent(std::string name, std::shared_ptr<const alpha_beta::Evaluator> evaluator,
                                       double scale_cp, double weight, double confidence)
    : name_(std::move(name)), evaluator_(std::move(evaluator)), scale_cp_(scale_cp), weight_(weight),
      confidence_(confidence) {
    if (!evaluator_) {
        throw std::invalid_argument("evaluator must not be null");
    }
    if (!std::isfinite(scale_cp_) || scale_cp_ <= 0.0) {
        throw std::invalid_argument("scale_cp must be a positive finite value");
    }
    if (!std::isfinite(weight_) || weight_ < 0.0) {
        throw std::invalid_argument("weight must be a finite value of 0 or more");
    }
    if (!std::isfinite(confidence_) || confidence_ < 0.0 || confidence_ > 1.0) {
        throw std::invalid_argument("confidence must be in [0, 1]");
    }
}

/*
{
  "責務": { "name": "成分の表示名を返す" },
  "戻り値": { "name": "成分の名前" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
std::string EvaluatorComponent::name() const {
    return name_;
}

/*
{
  "責務": { "score": "包んだ評価関数の値を、設定した尺度・重み・信頼度つきで返す" },
  "引数": { "position": "評価する局面（変更しない）" },
  "戻り値": { "score": "評価値（cp）と統合パラメータ" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
ComponentScore EvaluatorComponent::score(const shogi::Position& position) const {
    ComponentScore result;
    result.value_cp = static_cast<double>(evaluator_->evaluate(position));
    result.scale_cp = scale_cp_;
    result.weight = weight_;
    result.confidence = confidence_;
    return result;
}

/*
{
  "責務": { "select_root_candidate": "根の候補から最終の1手を選ぶ。randomizer=0なら決定論的に先頭の最善手を選ぶ" },
  "処理": [
    "候補が空なら例外を投げる",
    "最善の評価値を求める（同点は先頭）",
    "margin_cp が 0 なら最善の先頭を返す",
    "最善から margin_cp 以内の候補（同等集合）を候補の順に集める",
    "同等集合が1つならその手を返す",
    "同等集合から種で作った乱数で1つ選ぶ"
  ],
  "引数": {
    "candidates": "根の候補（合法手の順）",
    "config": "randomizer設定"
  },
  "戻り値": { "index": "選んだ候補の添字" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "候補が空、または margin_cp が負" },
  "補足": ["乱数は剰余で添字を選ぶ。処理系の分布実装に依存しない"]
}
*/
std::size_t select_root_candidate(std::span<const RootCandidate> candidates, const RandomizerConfig& config) {
    if (candidates.empty()) {
        throw std::invalid_argument("candidates must not be empty");
    }
    if (config.margin_cp < 0) {
        throw std::invalid_argument("margin_cp must be 0 or more");
    }

    // 最善の候補（同点は先頭）
    std::size_t best = 0;
    for (std::size_t index = 1; index < candidates.size(); ++index) {
        if (candidates[index].score_cp > candidates[best].score_cp) {
            best = index;
        }
    }
    // randomizer=0 は決定論的に最善の先頭を返す
    if (config.margin_cp == 0) {
        return best;
    }

    // 最善から margin_cp 以内を同等集合とする（64bit で比べて溢れを防ぐ）
    const std::int64_t threshold = static_cast<std::int64_t>(candidates[best].score_cp) - config.margin_cp;
    std::vector<std::size_t> equal;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        if (static_cast<std::int64_t>(candidates[index].score_cp) >= threshold) {
            equal.push_back(index);
        }
    }
    // 明確な評価差があれば randomizer は働かない
    if (equal.size() == 1) {
        return best;
    }
    // 同じ種なら同じ添字を返す
    std::mt19937_64 rng(config.seed);
    return equal[static_cast<std::size_t>(rng() % equal.size())];
}

/*
{
  "責務": { "MerrySlimeEvaluator": "評価成分と換算倍率を受け取り評価関数を作る" },
  "引数": {
    "components": "評価成分（空不可、要素に null を含まない）",
    "output_scale_cp": "換算倍率（正の有限値）"
  },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "成分が空・null を含む、または換算倍率が正の有限値でない" }
}
*/
MerrySlimeEvaluator::MerrySlimeEvaluator(std::vector<std::shared_ptr<const ScoreComponent>> components,
                                         double output_scale_cp)
    : components_(std::move(components)), output_scale_cp_(output_scale_cp) {
    if (components_.empty()) {
        throw std::invalid_argument("components must not be empty");
    }
    for (const auto& component : components_) {
        if (!component) {
            throw std::invalid_argument("components must not contain null");
        }
    }
    if (!std::isfinite(output_scale_cp_) || output_scale_cp_ <= 0.0) {
        throw std::invalid_argument("output_scale_cp must be a positive finite value");
    }
}

/*
{
  "責務": { "evaluate": "局面を各成分で評価して統合し、手番側の視点の cp を返す" },
  "引数": { "position": "評価する局面（変更しない）" },
  "戻り値": { "score": "手番側の視点の統合評価値（cp）。全成分が欠損なら 0" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "成分の尺度・重み・信頼度・評価値が不正" }
}
*/
int MerrySlimeEvaluator::evaluate(const shogi::Position& position) const {
    // 各成分の評価を、統合器へ渡す形にする
    std::vector<score_fusion::FusionInput> inputs;
    inputs.reserve(components_.size());
    for (const auto& component : components_) {
        const ComponentScore score = component->score(position);
        inputs.push_back(score_fusion::FusionInput{score.value_cp, score.scale_cp, score.weight, score.confidence});
    }

    // 使える成分が無ければ中立の 0 を返す
    const auto fused = fusion_.fuse(inputs);
    if (!fused) {
        return 0;
    }

    // cp へ戻し、詰みの範囲を超えないように丸める
    const double limit = static_cast<double>(alpha_beta::kMateScore - 1);
    const double scaled = std::clamp(*fused * output_scale_cp_, -limit, limit);
    return static_cast<int>(std::llround(scaled));
}

/*
{
  "責務": { "MerrySlimeEngine": "評価成分と設定を受け取り Engine を作る" },
  "引数": {
    "components": "評価成分（空不可）",
    "config": "探索・randomizer・決定論モードの設定"
  },
  "副作用": { "なし": "" },
  "エラー": {
    "std::invalid_argument": "成分が不正、default_depth が 0、換算倍率が不正、randomizer.margin_cp が負、または Strict かつ margin_cp が 0 以外"
  }
}
*/
MerrySlimeEngine::MerrySlimeEngine(std::vector<std::shared_ptr<const ScoreComponent>> components,
                                   MerrySlimeConfig config)
    : config_(config), evaluator_(std::move(components), config.output_scale_cp) {
    if (config_.default_depth == 0) {
        throw std::invalid_argument("default_depth must be 1 or more");
    }
    if (config_.randomizer.margin_cp < 0) {
        throw std::invalid_argument("randomizer margin_cp must be 0 or more");
    }
    // Strict はrandomizerを許さない（乱数の使用は決定論の検証を壊すため）
    if (config_.determinism == DeterminismMode::Strict && config_.randomizer.margin_cp != 0) {
        throw std::invalid_argument("strict determinism requires randomizer margin_cp 0");
    }
}

/*
{
  "責務": { "name": "Engine の表示名を返す" },
  "戻り値": { "name": "merry_slime" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" }
}
*/
std::string MerrySlimeEngine::name() const {
    return "merry_slime";
}

/*
{
  "責務": { "search": "局面の最善手を、評価成分の統合と既存αβ探索で求める" },
  "処理": [
    "depth_limit（無ければ default_depth）が1以上か確かめる",
    "Strict で時間制限があれば拒否する",
    "根の合法手を生成し、根が終局または合法手が無ければ指さずに返す",
    "根の各手の子局面を終局判定し、終局でなければ子の探索結果を反転して採点する",
    "時間上限に達したら残りの根手を評価せず打ち切る",
    "採点できた候補から select_root_candidate で1手を選ぶ",
    "1手も採点できなければ合法手の先頭を返す"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "深さ・ノード・時間の制限"
  },
  "戻り値": { "result": "最善手・評価値（根の手番側 cp）・ノード数・深さ・停止理由を含む探索結果" },
  "副作用": { "なし": "局面は変更しない" },
  "エラー": {
    "std::invalid_argument": "depth_limit が 0、Strict で時間制限を指定、または node_limit が 0"
  }
}
*/
shogi::SearchResult MerrySlimeEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const unsigned depth = limits.depth_limit.value_or(config_.default_depth);
    if (depth == 0) {
        throw std::invalid_argument("depth_limit must be 1 or more");
    }
    if (limits.node_limit && *limits.node_limit == 0) {
        throw std::invalid_argument("node_limit must be 1 or more");
    }
    if (config_.determinism == DeterminismMode::Strict && limits.time_limit) {
        throw std::invalid_argument("strict determinism does not accept time_limit");
    }

    shogi::SearchResult result;

    // 根が終局、または合法手が無ければ指さずに返す
    const shogi::TerminalPositionResult root_terminal = shogi::adjudicate_terminal_position(position);
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    if (root_terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        result.score_cp = terminal_child_score(root_terminal, position.side_to_move());
        result.info = "merry_slime stop=terminal";
        return result;
    }
    if (legal.empty()) {
        result.score_cp = -alpha_beta::kMateScore;
        result.info = "merry_slime stop=no_legal_moves";
        return result;
    }

    // 根の各手を採点する。時間上限は開始からの経過で判定する
    const auto started = std::chrono::steady_clock::now();
    alpha_beta::AlphaBetaSearch searcher(evaluator_);
    std::vector<RootCandidate> candidates;
    candidates.reserve(legal.size());
    std::uint64_t nodes = 0;
    std::string stop = "complete";
    for (const shogi::Move& move : legal) {
        // 残り時間を子の探索へ渡す。残りが無ければ打ち切る
        std::optional<std::int64_t> child_time_ms{};
        if (limits.time_limit) {
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
            const auto remaining = *limits.time_limit - elapsed;
            if (remaining <= std::chrono::milliseconds(0)) {
                stop = "time_limit";
                break;
            }
            child_time_ms = remaining.count();
        }

        // 子局面を終局判定し、終局ならそれを、そうでなければ子を探索して評価値を反転する
        const shogi::Position child = position.after_move(move);
        const shogi::TerminalPositionResult child_terminal = shogi::adjudicate_terminal_position(child);
        int child_score = 0;
        if (child_terminal.status != shogi::TerminalPositionStatus::Ongoing) {
            child_score = terminal_child_score(child_terminal, child.side_to_move());
            ++nodes;
        } else if (depth == 1) {
            child_score = evaluator_.evaluate(child);
            ++nodes;
        } else {
            alpha_beta::SearchOptions options;
            options.max_depth = static_cast<int>(depth - 1);
            if (limits.node_limit) {
                options.node_limit = to_node_budget(*limits.node_limit);
            }
            options.time_limit_ms = child_time_ms;
            const alpha_beta::SearchResult child_result = searcher.search(child, options);
            child_score = child_result.score;
            nodes += child_result.nodes;
        }
        candidates.push_back(RootCandidate{move, -child_score});
    }

    // 1手も採点できなければ合法手の先頭を返す（決定的な最後の fallback）
    if (candidates.empty()) {
        result.best_move = legal.front();
        result.score_cp = evaluator_.evaluate(position);
        result.nodes = nodes;
        result.depth = 0;
        result.info = "merry_slime stop=" + stop + " fallback=first_legal";
        return result;
    }

    const std::size_t index = select_root_candidate(candidates, config_.randomizer);
    result.best_move = candidates[index].move;
    result.score_cp = candidates[index].score_cp;
    result.nodes = nodes;
    result.depth = depth;
    result.info = "merry_slime depth=" + std::to_string(depth) + " candidates=" + std::to_string(candidates.size()) +
                  "/" + std::to_string(legal.size()) + " stop=" + stop + " selected=" + std::to_string(index) +
                  " randomizer_margin_cp=" + std::to_string(config_.randomizer.margin_cp);
    return result;
}

} // namespace kadoka::merry_slime
