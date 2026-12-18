#include "kadoka/expert_iteration/generation.hpp"

#include <cstdint>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace kadoka::expert_iteration {

namespace {

// {
//   "責務": "世代状態を保存用の英字の名前へ変換する",
//   "引数": {"status": "世代状態"},
//   "戻り値": "名前"
// }
const char* status_name(GenerationStatus status) {
    switch (status) {
    case GenerationStatus::Candidate:
        return "candidate";
    case GenerationStatus::Promoted:
        return "promoted";
    case GenerationStatus::Rejected:
        return "rejected";
    case GenerationStatus::RolledBack:
        return "rolled_back";
    }
    return "candidate";
}

// {
//   "責務": "保存用の名前を世代状態へ戻す",
//   "引数": {"name": "名前", "status": "復元先"},
//   "戻り値": "対応する名前なら真"
// }
bool parse_status(const std::string& name, GenerationStatus& status) {
    if (name == "candidate")
        status = GenerationStatus::Candidate;
    else if (name == "promoted")
        status = GenerationStatus::Promoted;
    else if (name == "rejected")
        status = GenerationStatus::Rejected;
    else if (name == "rolled_back")
        status = GenerationStatus::RolledBack;
    else
        return false;
    return true;
}

// {
//   "責務": "JSON の文字列として安全な形へ escape する",
//   "引数": {"text": "元の文字列"},
//   "戻り値": "引用符の中に入れられる文字列"
// }
std::string json_escape(const std::string& text) {
    std::string out;
    for (char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out += c;
            break;
        }
    }
    return out;
}

// {
//   "責務": "タブと改行を含まないよう、保存用に escape する",
//   "引数": {"text": "元の文字列"},
//   "戻り値": "escape 済みの文字列"
// }
std::string tsv_escape(const std::string& text) {
    std::string out;
    for (char c : text) {
        switch (c) {
        case '\\':
            out += "\\\\";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\n':
            out += "\\n";
            break;
        default:
            out += c;
            break;
        }
    }
    return out;
}

// {
//   "責務": "tsv_escape の逆変換を行う",
//   "引数": {"text": "escape 済みの文字列"},
//   "戻り値": "元の文字列"
// }
std::string tsv_unescape(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            const char next = text[++i];
            if (next == 't')
                out += '\t';
            else if (next == 'n')
                out += '\n';
            else
                out += next;
        } else {
            out += text[i];
        }
    }
    return out;
}

// {
//   "責務": "タブで区切って列の一覧にする",
//   "引数": {"line": "1行"},
//   "戻り値": "列の一覧（escape 済みのまま）"
// }
std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> cols;
    std::string cur;
    for (char c : line) {
        if (c == '\t') {
            cols.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    cols.push_back(cur);
    return cols;
}

// {
//   "責務": "数値の表示用に、十分な桁で文字列にする",
//   "引数": {"value": "数値"},
//   "戻り値": "文字列"
// }
std::string number_text(double value) {
    std::ostringstream out;
    out << std::setprecision(17) << value;
    return out.str();
}

// {
//   "責務": "理由の列を、区切り文字付きの1つの文字列にする",
//   "引数": {"items": "理由の列"},
//   "戻り値": "カンマ区切りの文字列"
// }
std::string join_reasons(const std::vector<std::string>& items) {
    std::string out;
    for (const std::string& item : items) {
        if (!out.empty())
            out += ",";
        out += item;
    }
    return out;
}

} // namespace

/*
{
  "責務": "Issue #313 の6段階をすべて通ったときだけ昇格させる",
  "処理": ["1: 6指標を順に閾値と比べる", "2: 未測定は missing として失敗にする", "3: 失敗が無ければ昇格"],
  "引数": {"metrics": "評価指標", "thresholds": "閾値"},
  "戻り値": "昇格の判定"
}
*/
PromotionDecision decide_promotion(const PromotionMetrics& metrics, const PromotionThresholds& thresholds) {
    PromotionDecision decision;
    auto check = [&decision](const char* name, const std::optional<double>& value, bool (*pass)(double, double),
                             double limit) {
        if (!value) {
            decision.failed_steps.push_back(std::string("missing:") + name);
            return;
        }
        if (!pass(*value, limit))
            decision.failed_steps.push_back(name);
    };
    auto le = [](double v, double limit) { return v <= limit; };
    auto ge = [](double v, double limit) { return v >= limit; };

    // 1. held-out の方策 KL（教師の出力に対する一致度）
    check("heldout_policy_kl", metrics.heldout_policy_kl, le, thresholds.max_heldout_kl);
    // 2. 戦術ベンチマーク
    check("tactical_score", metrics.tactical_score, ge, thresholds.min_tactical);
    // 3. 旧世代との直接対局
    check("old_generation_win_rate", metrics.old_generation_win_rate, ge, thresholds.min_old_win_rate);
    // 4. AI Pool リーグ（Rating の増分。0 未満は退行）
    check("league_rating_delta", metrics.league_rating_delta, ge, thresholds.min_rating_delta);
    // 5. held-out の相手
    check("held_out_opponent_win_rate", metrics.held_out_opponent_win_rate, ge,
          thresholds.min_held_out_opponent_win_rate);
    // 6. 複数の持ち時間（最も悪いもの）
    check("time_control_min_win_rate", metrics.time_control_min_win_rate, ge, thresholds.min_time_control_win_rate);

    decision.promote = decision.failed_steps.empty();
    return decision;
}

/*
{
  "責務": "候補世代を追加し、番号を振って返す",
  "処理": ["1: 親が指定されていれば存在を確かめる", "2: 次の番号を振って Candidate として追加する"],
  "引数": {"draft": "記録の下書き"},
  "戻り値": "振られた番号。親が存在しない場合は 0"
}
*/
std::uint32_t GenerationStore::add_candidate(GenerationRecord draft) {
    if (draft.parent_id) {
        bool found = false;
        for (const GenerationRecord& r : records_)
            found = found || (r.id == *draft.parent_id);
        if (!found)
            return 0;
    }
    draft.id = static_cast<std::uint32_t>(records_.size() + 1);
    draft.status = GenerationStatus::Candidate;
    draft.decision_reason.clear();
    records_.push_back(draft);
    return draft.id;
}

/*
{
  "責務": "判定結果を世代へ反映し、昇格なら現行に指定する",
  "処理": ["1: 世代を探す", "2: 昇格なら Promoted にして現行に指定する", "3: 不合格なら Rejected にし失敗ステップを残す"],
  "引数": {"id": "世代番号", "decision": "昇格判定"},
  "戻り値": "反映できたら真"
}
*/
bool GenerationStore::apply_decision(std::uint32_t id, const PromotionDecision& decision) {
    for (GenerationRecord& r : records_) {
        if (r.id != id)
            continue;
        if (decision.promote) {
            r.status = GenerationStatus::Promoted;
            r.decision_reason.clear();
            active_ = id;
        } else {
            r.status = GenerationStatus::Rejected;
            r.decision_reason = join_reasons(decision.failed_steps);
        }
        return true;
    }
    return false;
}

/*
{
  "責務": "現行世代を rollback し、昇格済みの祖先を現行にする",
  "処理": ["1: 現行を RolledBack にして理由を残す", "2: 親をたどり最初の Promoted を現行にする", "3: 無ければ現行を空にする"],
  "引数": {"reason": "rollback の理由"},
  "戻り値": "rollback できたら真"
}
*/
bool GenerationStore::rollback(const std::string& reason) {
    if (!active_)
        return false;
    std::optional<std::uint32_t> cursor = active_;
    for (GenerationRecord& r : records_) {
        if (r.id == *active_) {
            r.status = GenerationStatus::RolledBack;
            r.decision_reason = reason;
            cursor = r.parent_id;
            break;
        }
    }
    active_.reset();
    while (cursor) {
        const GenerationRecord* found = nullptr;
        for (const GenerationRecord& r : records_) {
            if (r.id == *cursor)
                found = &r;
        }
        if (found == nullptr)
            break;
        if (found->status == GenerationStatus::Promoted) {
            active_ = found->id;
            break;
        }
        cursor = found->parent_id;
    }
    return true;
}

/*
{
  "責務": "公式 AI の世代 manifest を JSON 風テキストで返す",
  "処理": ["1: 種別・Issue・現行番号を書く", "2: 各世代の記録を書く"],
  "戻り値": "JSON 文字列"
}
*/
std::string GenerationStore::manifest_json() const {
    std::ostringstream out;
    out << "{\n";
    out << "  \"kind\": \"kadoka_official_ai_expert_iteration\",\n";
    out << "  \"issue\": 313,\n";
    out << "  \"active_generation\": " << (active_ ? std::to_string(*active_) : std::string("null")) << ",\n";
    out << "  \"generations\": [\n";
    for (std::size_t i = 0; i < records_.size(); ++i) {
        const GenerationRecord& r = records_[i];
        out << "    {\"id\": " << r.id
            << ", \"parent_id\": " << (r.parent_id ? std::to_string(*r.parent_id) : std::string("null"))
            << ", \"status\": \"" << status_name(r.status) << "\", \"student_checkpoint_sha\": \""
            << json_escape(r.student_checkpoint_sha) << "\", \"teacher_set_version\": \""
            << json_escape(r.teacher_set_version) << "\", \"dataset_snapshot_id\": \""
            << json_escape(r.dataset_snapshot_id) << "\", \"training_config_hash\": \""
            << json_escape(r.training_config_hash) << "\", \"search_nodes\": " << r.search_nodes
            << ", \"target_source\": \"" << json_escape(r.target_source) << "\", \"decision_reason\": \""
            << json_escape(r.decision_reason) << "\", \"elo\": " << number_text(r.elo) << "}"
            << (i + 1 < records_.size() ? "," : "") << "\n";
    }
    out << "  ]\n}\n";
    return out.str();
}

/*
{
  "責務": "全世代と現行番号をタブ区切りテキストへ保存する（再開用）",
  "処理": ["1: 現行番号の行を書く", "2: 各世代を1行ずつ escape して書く"],
  "引数": {"path": "保存先", "error": "失敗理由の出力先"},
  "戻り値": "成功なら真"
}
*/
bool GenerationStore::save(const std::string& path, std::string* error) const {
    std::ofstream out(path, std::ios::trunc);
    if (!out) {
        if (error)
            *error = "open_failed";
        return false;
    }
    out << "ACTIVE\t" << (active_ ? std::to_string(*active_) : std::string("-")) << '\n';
    for (const GenerationRecord& r : records_) {
        out << "GEN\t" << r.id << '\t' << (r.parent_id ? std::to_string(*r.parent_id) : std::string("-")) << '\t'
            << status_name(r.status) << '\t' << tsv_escape(r.student_checkpoint_sha) << '\t'
            << tsv_escape(r.teacher_set_version) << '\t' << tsv_escape(r.dataset_snapshot_id) << '\t'
            << tsv_escape(r.training_config_hash) << '\t' << r.search_nodes << '\t' << tsv_escape(r.target_source)
            << '\t' << tsv_escape(r.decision_reason) << '\t' << number_text(r.elo) << '\n';
    }
    out.flush();
    if (!out) {
        if (error)
            *error = "write_failed";
        return false;
    }
    return true;
}

/*
{
  "責務": "save で書いた内容を読み込んで復元する",
  "処理": ["1: 現行番号を読む", "2: 世代の行を読み、番号の連続と状態を検査する"],
  "引数": {"path": "読み込むパス", "out": "復元先", "error": "失敗理由の出力先"},
  "戻り値": "成功なら真"
}
*/
bool GenerationStore::load(const std::string& path, GenerationStore& out, std::string* error) {
    auto fail = [error](const char* reason) {
        if (error)
            *error = reason;
        return false;
    };
    std::ifstream in(path);
    if (!in)
        return fail("open_failed");

    GenerationStore loaded;
    std::string line;
    bool saw_active = false;
    try {
        while (std::getline(in, line)) {
            const std::vector<std::string> cols = split_tabs(line);
            if (cols.empty() || cols[0].empty())
                continue;
            if (cols[0] == "ACTIVE") {
                if (cols.size() != 2)
                    return fail("bad_active_line");
                saw_active = true;
                if (cols[1] != "-")
                    loaded.active_ = static_cast<std::uint32_t>(std::stoul(cols[1]));
            } else if (cols[0] == "GEN") {
                if (cols.size() != 12)
                    return fail("bad_gen_line");
                GenerationRecord r;
                r.id = static_cast<std::uint32_t>(std::stoul(cols[1]));
                if (cols[2] != "-")
                    r.parent_id = static_cast<std::uint32_t>(std::stoul(cols[2]));
                if (!parse_status(cols[3], r.status))
                    return fail("bad_status");
                r.student_checkpoint_sha = tsv_unescape(cols[4]);
                r.teacher_set_version = tsv_unescape(cols[5]);
                r.dataset_snapshot_id = tsv_unescape(cols[6]);
                r.training_config_hash = tsv_unescape(cols[7]);
                r.search_nodes = std::stoull(cols[8]);
                r.target_source = tsv_unescape(cols[9]);
                r.decision_reason = tsv_unescape(cols[10]);
                r.elo = std::stod(cols[11]);
                if (r.id != loaded.records_.size() + 1)
                    return fail("id_sequence_broken");
                loaded.records_.push_back(r);
            } else {
                return fail("unknown_line");
            }
        }
    } catch (const std::exception&) {
        return fail("bad_number");
    }
    if (!saw_active)
        return fail("missing_active_line");
    if (loaded.active_) {
        bool found = false;
        for (const GenerationRecord& r : loaded.records_)
            found = found || (r.id == *loaded.active_);
        if (!found)
            return fail("active_not_found");
    }
    out = loaded;
    return true;
}

/*
{
  "責務": "直近 window 世代の推移から、停滞と自己模倣ループを判定する",
  "処理": ["1: 履歴が足りなければ判定しない", "2: Elo の増分で停滞を見る", "3: KL の減少と不一致・多様性で自己模倣ループを見る", "4: 対策を推奨する"],
  "引数": {"history": "世代ごとの観測（古い順）", "config": "閾値"},
  "戻り値": "停滞の判定"
}
*/
PlateauReport detect_plateau(const std::vector<GenerationSignals>& history, const PlateauConfig& config) {
    PlateauReport report;
    if (config.window == 0 || history.size() < config.window + 1) {
        report.triggered.push_back("insufficient_history");
        return report;
    }
    const GenerationSignals& first = history[history.size() - 1 - config.window];
    const GenerationSignals& last = history.back();

    const bool elo_flat = (last.elo - first.elo) < config.min_elo_gain;
    const bool kl_stuck = (first.kl_to_teacher - last.kl_to_teacher) < config.min_kl_drop;
    const bool disagreement_collapsed = last.teacher_disagreement < config.min_disagreement;
    const bool diversity_low = last.diversity < config.min_diversity;

    if (elo_flat)
        report.triggered.emplace_back("elo_plateau");
    if (kl_stuck)
        report.triggered.emplace_back("kl_not_decreasing");
    if (disagreement_collapsed)
        report.triggered.emplace_back("teacher_disagreement_collapse");
    if (diversity_low)
        report.triggered.emplace_back("diversity_low");

    report.plateau = elo_flat;
    report.self_imitation_loop = kl_stuck && (disagreement_collapsed || diversity_low);
    if (report.plateau || report.self_imitation_loop) {
        report.actions = {"stronger_or_different_teacher", "adversarial_positions", "old_checkpoint_exploiters",
                          "external_data", "increase_exploration"};
    }
    return report;
}

/*
{
  "責務": "同一計算量の対局結果を集計し、Student 探索が基準を超えたかを判定する",
  "処理": ["1: ノード予算が一致し正であるか見る", "2: 対局数が足りるか見る", "3: 勝率を求め閾値と比べる"],
  "引数": {"config": "計算量と閾値", "outcomes": "各対局の結果"},
  "戻り値": "判定結果"
}
*/
SameComputeResult evaluate_same_compute(const SameComputeConfig& config, const std::vector<double>& outcomes) {
    SameComputeResult result;
    result.games = outcomes.size();
    if (config.student_nodes == 0 || config.student_nodes != config.baseline_nodes) {
        result.reason = "budget_mismatch";
        return result;
    }
    if (outcomes.size() < config.min_games) {
        result.reason = "too_few_games";
        return result;
    }
    double total = 0.0;
    for (double o : outcomes)
        total += o;
    result.valid = true;
    result.win_rate = total / static_cast<double>(outcomes.size());
    result.passes = result.win_rate >= config.min_win_rate;
    if (!result.passes)
        result.reason = "below_min_win_rate";
    return result;
}

} // namespace kadoka::expert_iteration
