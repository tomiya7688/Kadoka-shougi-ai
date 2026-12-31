#include "kadoka/skill_check/skill_check_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::skill_check {

namespace {

// 終局（勝ち負け）の評価値（根視点の cp 換算。暫定値、#335）
constexpr int kTerminalScore = 100000;

// 深読みの難易度を決める合法手数の境界（暫定値、#335）
constexpr std::size_t kEasyMaxLegal = 10;
constexpr std::size_t kNormalMaxLegal = 30;

/*
{
  "責務": { "root_view_value": "局面を根の手番の視点の cp 値へ直す。終局は勝敗で固定値にする" },
  "処理": [
    "終局なら、勝者が根の手番なら +kTerminalScore、そうでなければ -kTerminalScore。引き分けは 0",
    "継続中なら、Core の素材評価（手番視点）を根の視点へ符号を合わせる"
  ],
  "引数": {
    "position": "評価する局面",
    "root": "探索の根の手番",
    "evaluator": "素材評価器"
  },
  "戻り値": { "value": "根の視点の評価値（cp）" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
int root_view_value(const Position& position, Color root, const alpha_beta::MaterialEvaluator& evaluator) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        if (!terminal.winner) {
            return 0;
        }
        return *terminal.winner == root ? kTerminalScore : -kTerminalScore;
    }
    const int mover_view = evaluator.evaluate(position);
    return position.side_to_move() == root ? mover_view : -mover_view;
}

/*
{
  "責務": { "one_ply_score": "合法手を 1 つ指した局面を、根の視点で静的評価する" },
  "引数": {
    "position": "根の局面",
    "move": "評価する根の合法手",
    "root": "根の手番",
    "evaluator": "素材評価器"
  },
  "戻り値": { "value": "根の視点の評価値（cp）" }
}
*/
int one_ply_score(const Position& position, const Move& move, Color root,
                  const alpha_beta::MaterialEvaluator& evaluator) {
    return root_view_value(position.after_move(move), root, evaluator);
}

/*
{
  "責務": { "two_ply_score": "合法手を指した後、相手の全応手のうち根に最も悪い手を選んだ評価を返す（2 手読み）" },
  "処理": [
    "根の手を指した局面の合法手（相手の応手）を列挙する",
    "応手が無ければ、その局面を終局または静的評価として返す",
    "各応手の根視点の評価の最小値を返す"
  ],
  "引数": {
    "position": "根の局面",
    "move": "評価する根の合法手",
    "root": "根の手番",
    "evaluator": "素材評価器"
  },
  "戻り値": { "value": "根の視点の 2 手読みの評価値（cp）" }
}
*/
int two_ply_score(const Position& position, const Move& move, Color root,
                  const alpha_beta::MaterialEvaluator& evaluator) {
    const Position child = position.after_move(move);
    const std::vector<Move> replies = generate_legal_moves(child);
    if (replies.empty()) {
        return root_view_value(child, root, evaluator);
    }
    int worst = std::numeric_limits<int>::max();
    for (const Move& reply : replies) {
        worst = std::min(worst, root_view_value(child.after_move(reply), root, evaluator));
    }
    return worst;
}

/*
{
  "責務": { "action_skill_for": "指す手の種類に対応する行動技能の id を返す" },
  "処理": [
    "駒打ちは drop",
    "成りは promotion",
    "相手の駒がある先への移動は capture",
    "それ以外は attack"
  ],
  "引数": { "position": "指す前の局面", "move": "指す手" },
  "戻り値": { "skill": "行動技能の id" }
}
*/
std::string action_skill_for(const Position& position, const Move& move) {
    if (move.is_drop()) {
        return "drop";
    }
    if (move.promote) {
        return "promotion";
    }
    if (position.at(move.to).type != PieceType::None) {
        return "capture";
    }
    return "attack";
}

/*
{
  "責務": { "action_difficulty": "行動判定の難易度を、手の種類から決める" },
  "処理": ["駒打ちは Hard、成りと捕獲は Normal、それ以外は Easy"],
  "引数": { "skill": "action_skill_for が返した技能 id" },
  "戻り値": { "difficulty": "難易度（暫定、#335）" }
}
*/
Difficulty action_difficulty(const std::string& skill) {
    if (skill == "drop") {
        return Difficulty::Hard;
    }
    if (skill == "promotion" || skill == "capture") {
        return Difficulty::Normal;
    }
    return Difficulty::Easy;
}

/*
{
  "責務": { "record_step": "判定の結果を、思考経路と知識状態の両方へ記録する" },
  "処理": ["判定の段を思考経路へ追加する", "判定記録を知識へ追加する"],
  "引数": {
    "report": "記録先の報告",
    "label": "段の名前",
    "check": "判定の記録",
    "detail": "補足"
  },
  "副作用": { "report": "thought_path と knowledge が更新される" }
}
*/
void record_step(SkillCheckReport& report, const std::string& label, const CheckResult& check,
                 const std::string& detail) {
    report.thought_path.push_back(ThoughtStep{label, check.outcome, detail});
    report.knowledge.record_check(check);
}

/*
{
  "責務": { "use_tool": "認知ツールのゲートを行い、計算量を計上し、結果を報告へ記録する" },
  "処理": [
    "gate_tools が false なら、ダイスなしで利用可能にする（roll は 0 と記録する）",
    "gate_tools が true なら、技能判定を 1 回行う。Critical の追加計算量を先に加える",
    "利用可能なら計算量を要求する。残量が足りなければ利用不可にして拒否計上する",
    "利用不可なら拒否計上する"
  ],
  "引数": {
    "roller": "出目を振る DiceRoller",
    "config": "探索器の設定",
    "report": "記録先の報告",
    "tool": "使う認知ツール",
    "label": "思考経路の段の名前"
  },
  "戻り値": { "grant": "ゲート結果" },
  "副作用": { "report": "grants・thought_path・knowledge・compute が更新される", "roller": "出目を振る場合がある" }
}
*/
ToolGrant use_tool(DiceRoller& roller, const SkillCheckReasonerConfig& config, SkillCheckReport& report,
                   const CognitiveTool& tool, const std::string& label) {
    ToolGrant grant{};
    grant.tool_id = tool.id;
    if (!config.gate_tools) {
        grant.check = CheckResult{tool.skill, tool.difficulty, config.skills.get(tool.skill), 0, CheckOutcome::Success};
        grant.granted = true;
    } else {
        grant.check = resolve_check(roller, config.skills, tool.skill, tool.difficulty, config.rules);
        grant.misleading = grant.check.outcome == CheckOutcome::Fumble;
        grant.granted = grant.check.succeeded() || grant.misleading;
        if (grant.check.outcome == CheckOutcome::Critical) {
            grant.bonus_nodes = config.critical_bonus_nodes;
            report.compute.add_bonus(grant.bonus_nodes);
        }
    }

    // 計算量は要求分だけ計上する。残量が足りなければ利用不可にする（計算量の配分）
    if (grant.granted) {
        if (report.compute.remaining >= tool.cost_nodes) {
            report.compute.request(tool.cost_nodes);
        } else {
            report.compute.deny(tool.cost_nodes);
            grant.granted = false;
        }
    } else {
        report.compute.deny(tool.cost_nodes);
    }

    record_step(report, label, grant.check, tool.id + (grant.granted ? "" : " 利用不可"));
    report.knowledge.record_grant(grant);
    report.grants.push_back(grant);
    return grant;
}

} // namespace

std::uint64_t derive_dice_seed(std::uint64_t seed, const Position& position) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char ch : position.to_sfen()) {
        hash = (hash ^ static_cast<unsigned char>(ch)) * 0x100000001b3ULL;
    }
    std::uint64_t mixed = hash ^ (seed + 0x9e3779b97f4a7c15ULL);
    mixed = (mixed ^ (mixed >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    mixed = (mixed ^ (mixed >> 27U)) * 0x94d049bb133111ebULL;
    return mixed ^ (mixed >> 31U);
}

SkillCheckReasonerConfig make_reasoner_config(std::string_view reference, std::uint64_t seed) {
    SkillCheckReasonerConfig config{};
    config.seed = seed;
    if (reference == kReferenceSkillCheckReasonerV1) {
        return config;
    }
    if (reference == kReferenceDiceGatedSearchV1) {
        // 認知ツールだけダイスで判定し、実行は最善手をそのまま指す
        config.gate_execution = false;
        return config;
    }
    if (reference == kReferenceStochasticCognitiveAccessV1) {
        // 認知ツールだけダイスで判定し、致命を無効にする
        config.gate_execution = false;
        config.rules.critical_enabled = false;
        return config;
    }
    throw std::invalid_argument("unknown skill check reference: " + std::string(reference));
}

SkillCheckReasoner::SkillCheckReasoner(SkillCheckReasonerConfig config) : config_(std::move(config)) {}

std::string SkillCheckReasoner::name() const {
    return std::string(kReferenceSkillCheckReasonerV1);
}

const SkillCheckReport& SkillCheckReasoner::last_report() const noexcept {
    return report_;
}

SearchResult SkillCheckReasoner::search(const Position& position, const SearchLimits& limits) {
    report_ = SkillCheckReport{};
    const std::vector<Move> moves = generate_legal_moves(position);
    std::uint64_t budget = config_.node_budget;
    if (limits.node_limit) {
        budget = std::min(budget, *limits.node_limit);
    }
    report_.compute.remaining = budget;

    SearchResult result{};
    if (moves.empty()) {
        report_.stop_reason = "no_legal_moves";
        result.info = "no_legal_moves";
        return result;
    }

    const auto started = std::chrono::steady_clock::now();
    const auto out_of_time = [&]() {
        return limits.time_limit && std::chrono::steady_clock::now() - started >= *limits.time_limit;
    };

    DiceRoller roller(derive_dice_seed(config_.seed, position));
    const alpha_beta::MaterialEvaluator evaluator;
    const Color root = position.side_to_move();
    const std::size_t legal = moves.size();

    // 時間管理: 時間制限があるときだけ判定し、失敗なら重い認知を省く（緊急時の fallback）
    bool time_pressure = false;
    if (limits.time_limit && config_.gate_tools) {
        const CheckResult check =
            resolve_check(roller, config_.skills, "time_management", Difficulty::Normal, config_.rules);
        record_step(report_, "時間管理", check, "");
        time_pressure = !check.succeeded();
    }
    const bool hurry = time_pressure || out_of_time();

    // 局面評価: 成功した時だけ静的評価を使う。失敗なら合法手の列挙順（代替の候補順）
    std::vector<int> one_ply(legal);
    for (std::size_t index = 0; index < legal; ++index) {
        one_ply[index] = one_ply_score(position, moves[index], root, evaluator);
    }
    const ToolGrant eval_grant =
        use_tool(roller, config_, report_, CognitiveTool{"static_evaluation", "evaluation", Difficulty::Normal, legal},
                 "局面評価");
    std::vector<int> values(legal);
    for (std::size_t index = 0; index < legal; ++index) {
        if (eval_grant.granted) {
            values[index] = eval_grant.misleading ? -one_ply[index] : one_ply[index];
        } else {
            values[index] = -static_cast<int>(index);
        }
    }

    // 深読み: 成功なら 2 手読みで評価を置き換える。時間切れ気味なら省く
    bool deep_attempted = false;
    bool deep_granted = false;
    bool deep_misleading = false;
    std::vector<int> deep_values(legal);
    if (!hurry) {
        deep_attempted = true;
        Difficulty deep_difficulty = Difficulty::Hard;
        if (legal <= kEasyMaxLegal) {
            deep_difficulty = Difficulty::Easy;
        } else if (legal <= kNormalMaxLegal) {
            deep_difficulty = Difficulty::Normal;
        }
        const ToolGrant deep_grant = use_tool(
            roller, config_, report_, CognitiveTool{"deep_read", "deep_read", deep_difficulty, legal}, "深読み");
        deep_granted = deep_grant.granted;
        deep_misleading = deep_grant.misleading;
        if (deep_granted) {
            for (std::size_t index = 0; index < legal; ++index) {
                const int value = two_ply_score(position, moves[index], root, evaluator);
                deep_values[index] = deep_misleading ? -value : value;
            }
            values = deep_values;
        }
    } else {
        report_.thought_path.push_back(ThoughtStep{"深読み", CheckOutcome::Failure, "時間切れのため省略"});
        report_.knowledge.unavailable_tools.insert("deep_read");
    }

    // 候補の順番（評価の高い順、同点は列挙順）
    std::vector<std::size_t> order(legal);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&values](std::size_t lhs, std::size_t rhs) { return values[lhs] > values[rhs]; });

    // 実行: 候補を順に判定し、成功した手を指す。失敗なら次の候補へ。ファンブルなら最低評価の合法手を指す
    std::size_t chosen = order.front();
    std::string stop_reason = "executed";
    CheckResult last_exec{};
    std::string last_exec_skill;
    if (!config_.gate_execution) {
        report_.thought_path.push_back(ThoughtStep{"実行", CheckOutcome::Success, "判定なし"});
    } else {
        const std::size_t attempts = hurry ? 1 : legal;
        bool executed = false;
        for (std::size_t attempt = 0; attempt < attempts && !executed; ++attempt) {
            const std::size_t index = order[attempt];
            const std::string skill = action_skill_for(position, moves[index]);
            const CheckResult check =
                resolve_check(roller, config_.skills, skill, action_difficulty(skill), config_.rules);
            record_step(report_, "実行", check, "候補" + std::to_string(attempt + 1) + "/" + std::to_string(legal));
            last_exec = check;
            last_exec_skill = skill;
            if (check.outcome == CheckOutcome::Critical) {
                report_.compute.add_bonus(config_.critical_bonus_nodes);
            }
            if (check.succeeded()) {
                chosen = index;
                executed = true;
            } else if (check.outcome == CheckOutcome::Fumble) {
                // 誤った手を指すが、手は合法手の中から選ぶ
                chosen = order.back();
                stop_reason = "fumble";
                executed = true;
            }
        }
        if (!executed) {
            // 全候補が失敗したときは、既定の安全側として最善手へ戻す（暫定、#335）
            chosen = order.front();
            stop_reason = "fallback";
        }
    }

    // 寄与の推定（leave-one-tool-out）
    if (eval_grant.granted || deep_attempted) {
        // 評価ツールなしの代替は列挙順の先頭手。その手との静的評価の差を寄与とする
        const double eval_contribution = eval_grant.granted ? leave_one_tool_out(static_cast<double>(one_ply[chosen]),
                                                                                 static_cast<double>(one_ply.front()))
                                                            : 0.0;
        report_.credits.push_back(
            SkillCredit{"evaluation", eval_contribution, eval_grant.check.succeeded(), eval_grant.misleading});
    }
    if (deep_attempted) {
        const double deep_with = deep_granted ? static_cast<double>(deep_values[chosen]) : 0.0;
        report_.credits.push_back(SkillCredit{"deep_read",
                                              leave_one_tool_out(deep_with, static_cast<double>(one_ply[chosen])),
                                              deep_granted, deep_misleading});
    }
    if (config_.gate_execution && !last_exec_skill.empty()) {
        // 最善手が 1 回目の判定で指せた時だけ、実行技能の寄与を 1 とする
        const bool first_try = stop_reason == "executed" && order.front() == chosen;
        report_.credits.push_back(SkillCredit{last_exec_skill, first_try ? 1.0 : 0.0, last_exec.succeeded(),
                                              last_exec.outcome == CheckOutcome::Fumble});
    }

    report_.knowledge.current_plan = "候補" + std::to_string(chosen + 1);
    report_.stop_reason = stop_reason;
    report_.dice_log = roller.log();

    result.best_move = moves[chosen];
    result.score_cp = static_cast<std::int32_t>(std::clamp(one_ply[chosen], -kTerminalScore, kTerminalScore));
    result.nodes = report_.compute.granted;
    result.depth = deep_granted ? 2U : 1U;
    result.info = format_thought_path(report_.thought_path) + " | stop=" + stop_reason;
    return result;
}

} // namespace kadoka::shogi::skill_check
