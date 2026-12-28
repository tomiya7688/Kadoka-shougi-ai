#include "kadoka/training/family_learner.hpp"

#include "kadoka/ai_technique/layer_update_contract.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <istream>
#include <limits>
#include <ostream>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::training {
namespace {

namespace ai = ::kadoka::ai_technique;

constexpr const char* kModelHeader = "kadoka-family-learner-v1";

/*
{
  "責務": { "split": "文字列を区切り文字で分ける" },
  "引数": { "text": "対象", "separator": "区切り文字" },
  "戻り値": { "parts": "分けた列（空の要素も保つ）" }
}
*/
std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::size_t begin = 0;
    while (true) {
        const std::size_t end = text.find(separator, begin);
        parts.push_back(text.substr(begin, end - begin));
        if (end == std::string::npos)
            return parts;
        begin = end + 1;
    }
}

/*
{
  "責務": { "parse_number": "文字列全体を有限の数値として読む" },
  "引数": { "text": "対象" },
  "戻り値": { "value": "数値" },
  "エラー": { "std::invalid_argument": "数値でない、余りがある、有限でない" }
}
*/
double parse_number(const std::string& text) {
    double value = 0.0;
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(value))
        throw std::invalid_argument("数値を読めません: " + text);
    return value;
}

/*
{
  "責務": { "check_records": "系統に必要な列がそろっているかを学習前に検査する" },
  "引数": { "family": "系統", "records": "学習データ" },
  "戻り値": { "void": "なし" },
  "エラー": { "std::invalid_argument": "データが空、合法手・指し手・教師の論理値が足りない" }
}
*/
void check_records(LearningFamily family, const std::vector<LearnerRecord>& records) {
    if (records.empty())
        throw std::invalid_argument("学習データがありません");
    const bool needs_actions = family == LearningFamily::policy || family == LearningFamily::policy_value ||
                               family == LearningFamily::offline_rl || family == LearningFamily::multi_task ||
                               family == LearningFamily::distillation || family == LearningFamily::q;
    for (const LearnerRecord& record : records) {
        if (record.state.empty())
            throw std::invalid_argument("局面のキーが空です");
        ai::TeacherAnnotation annotation;
        annotation.source_strength = record.source_strength;
        annotation.confidence = record.confidence;
        annotation.source_id = record.episode;
        ai::validate_teacher_annotation(annotation);
        if (!needs_actions)
            continue;
        const std::set<std::string> unique(record.actions.begin(), record.actions.end());
        if (unique.size() != record.actions.size() || unique.count("") != 0)
            throw std::invalid_argument("合法手に重複または空があります: " + record.state);
        if (unique.count(record.action) == 0)
            throw std::invalid_argument("指し手が合法手の列にありません: " + record.state);
        if (family == LearningFamily::distillation && record.teacher_logits.size() != record.actions.size())
            throw std::invalid_argument("教師の論理値の数が合法手の数と違います: " + record.state);
    }
}

/*
{
  "責務": { "value_of": "局面の評価値を返す（未登録は 0）" },
  "引数": { "model": "モデル", "state": "局面のキー" },
  "戻り値": { "value": "評価値" }
}
*/
double value_of(const LearnerModel& model, const std::string& state) {
    const auto found = model.values.find(state);
    return found == model.values.end() ? 0.0 : found->second;
}

/*
{
  "責務": { "read_row": "局面の手ごとの値を、合法手の順の列で取り出す（未登録は 0）" },
  "引数": { "table": "局面・手ごとの表", "record": "局面と合法手" },
  "戻り値": { "row": "値の列" }
}
*/
std::vector<double> read_row(const std::map<std::string, std::map<std::string, double>>& table,
                             const LearnerRecord& record) {
    std::vector<double> row(record.actions.size(), 0.0);
    const auto state = table.find(record.state);
    if (state == table.end())
        return row;
    for (std::size_t i = 0; i < row.size(); ++i) {
        const auto found = state->second.find(record.actions[i]);
        if (found != state->second.end())
            row[i] = found->second;
    }
    return row;
}

/*
{
  "責務": { "write_row": "合法手の順の値の列を表へ書き戻す" },
  "引数": { "table": "局面・手ごとの表", "record": "局面と合法手", "row": "値の列" },
  "戻り値": { "void": "なし" }
}
*/
void write_row(std::map<std::string, std::map<std::string, double>>& table, const LearnerRecord& record,
               const std::vector<double>& row) {
    auto& state = table[record.state];
    for (std::size_t i = 0; i < row.size(); ++i)
        state[record.actions[i]] = row[i];
}

/*
{
  "責務": { "action_index": "指し手の、合法手の列内の位置を返す" },
  "引数": { "record": "検査済みの行" },
  "戻り値": { "index": "位置" }
}
*/
std::size_t action_index(const LearnerRecord& record) {
    return static_cast<std::size_t>(std::find(record.actions.begin(), record.actions.end(), record.action) -
                                    record.actions.begin());
}

/*
{
  "責務": { "train_episode": "1系列を系統の更新式で1回学習する" },
  "処理": ["系列単位の教師値（TD(lambda)・自己対局）は更新前に作る", "行の順に系統の式で更新する"],
  "引数": { "model": "モデル", "episode": "同じ系列の行", "random": "アンサンブルの採用に使う乱数" },
  "戻り値": { "void": "なし" }
}
*/
void train_episode(LearnerModel& model, const std::vector<LearnerRecord>& episode, std::mt19937_64& random) {
    const auto& p = model.parameters;
    const LearningFamily family = model.family;
    const double rate = p.at("learning_rate");
    const std::size_t plies = episode.size();

    std::vector<double> sequence_targets;
    if (family == LearningFamily::td_lambda) {
        std::vector<double> rewards;
        std::vector<double> values;
        for (const LearnerRecord& record : episode) {
            rewards.push_back(record.reward);
            values.push_back(value_of(model, record.state));
        }
        values.push_back(0.0); // 終局の次の評価は 0
        sequence_targets = ai::td_lambda_targets(rewards, values, p.at("discount"), p.at("trace_decay"));
    } else if (family == LearningFamily::self_play) {
        sequence_targets = ai::self_play_outcome_targets(plies, episode.front().target);
    }

    for (std::size_t t = 0; t < plies; ++t) {
        const LearnerRecord& record = episode[t];
        const double weight = record.source_strength * record.confidence;
        const auto update_value = [&](double target, double value_weight) {
            model.values[record.state] =
                ai::raw_update({value_of(model, record.state), target, rate, value_weight}).value;
        };
        const auto update_policy = [&](double advantage) {
            write_row(
                model.logits, record,
                ai::reinforce_logit_update(read_row(model.logits, record), action_index(record), advantage, rate));
        };

        switch (family) {
        case LearningFamily::value:
            update_value(record.target, weight);
            break;
        case LearningFamily::td: {
            const double next = t + 1 < plies ? value_of(model, episode[t + 1].state) : 0.0;
            update_value(ai::td0_target(record.reward, next, p.at("discount")), weight);
            break;
        }
        case LearningFamily::n_step_td: {
            const std::size_t end = std::min(plies, t + static_cast<std::size_t>(p.at("n_step")));
            std::vector<double> rewards;
            for (std::size_t i = t; i < end; ++i)
                rewards.push_back(episode[i].reward);
            const double bootstrap = end < plies ? value_of(model, episode[end].state) : 0.0;
            update_value(ai::n_step_return(rewards, bootstrap, p.at("discount")), weight);
            break;
        }
        case LearningFamily::td_lambda:
        case LearningFamily::self_play:
            update_value(sequence_targets[t], weight);
            break;
        case LearningFamily::policy:
            update_policy(record.target * weight);
            break;
        case LearningFamily::policy_value:
            update_policy((record.target - value_of(model, record.state)) * weight);
            update_value(record.target, weight);
            break;
        case LearningFamily::offline_rl: {
            const double advantage = record.target - value_of(model, record.state);
            update_policy(ai::advantage_weight(advantage, p.at("beta"), p.at("max_weight")) * weight);
            update_value(record.target, weight);
            break;
        }
        case LearningFamily::multi_task:
            update_policy(record.target * weight * p.at("policy_task_weight"));
            update_value(record.target, weight * p.at("value_task_weight"));
            break;
        case LearningFamily::q: {
            std::vector<double> next{0.0}; // 終局の次の行動価値は 0
            if (t + 1 < plies)
                next = read_row(model.q_values, episode[t + 1]);
            const double target = ai::q_learning_target(record.reward, next, p.at("discount"));
            std::vector<double> row = read_row(model.q_values, record);
            const std::size_t index = action_index(record);
            row[index] = ai::weighted_td0_update(row[index], target, rate, weight);
            write_row(model.q_values, record, row);
            break;
        }
        case LearningFamily::distillation: {
            std::vector<double> row = read_row(model.logits, record);
            const std::vector<double> gradient =
                ai::distillation_gradient(row, record.teacher_logits, p.at("temperature"));
            for (std::size_t i = 0; i < row.size(); ++i)
                row[i] -= rate * weight * gradient[i];
            write_row(model.logits, record, row);
            break;
        }
        case LearningFamily::ensemble: {
            auto& members = model.members[record.state];
            members.resize(static_cast<std::size_t>(p.at("member_count")), 0.0);
            ai::IntegratedUpdateInput input{{}, record.target, rate, weight};
            for (const double member : members) {
                // 上位53ビットを [0, 1) にする（処理系に依存しない）
                const double draw = static_cast<double>(random() >> 11) * 0x1.0p-53;
                ++model.draws;
                input.components.push_back({member, draw < p.at("inclusion_probability")});
            }
            members = ai::integrated_update(input).component_values;
            model.values[record.state] = ai::ensemble_predict(members);
            break;
        }
        }
    }
}

/*
{
  "責務": { "diagnosis_targets": "診断で評価値と比べる教師値を行ごとに作る。自己対局は学習時と同じ手番ごとの符号を使う" },
  "処理": [
    "系列（同じ episode の連続する行）ごとに分ける",
    "self_play は系列の先頭行の target から self_play_outcome_targets で手ごとの値を作る",
    "それ以外は各行の target をそのまま使う"
  ],
  "引数": { "family": "学習の系統", "records": "診断する行（系列の行は連続している）" },
  "戻り値": { "targets": "行と同じ数の教師値" }
}
*/
std::vector<double> diagnosis_targets(LearningFamily family, const std::vector<LearnerRecord>& records) {
    std::vector<double> targets;
    targets.reserve(records.size());
    for (std::size_t begin = 0; begin < records.size();) {
        std::size_t end = begin + 1;
        while (end < records.size() && records[end].episode == records[begin].episode)
            ++end;
        if (family == LearningFamily::self_play) {
            const std::vector<double> sequence = ai::self_play_outcome_targets(end - begin, records[begin].target);
            targets.insert(targets.end(), sequence.begin(), sequence.end());
        } else {
            for (std::size_t i = begin; i < end; ++i)
                targets.push_back(records[i].target);
        }
        begin = end;
    }
    return targets;
}

/*
{
  "責務": { "diagnose": "学習後の重みを学習データで診断する" },
  "処理": [
    "評価値があれば教師値との二乗誤差、方策があれば指し手の負の対数尤度（蒸留は教師分布との交差エントロピー）",
    "評価値の教師値は diagnosis_targets で作る（自己対局は学習時と同じ手番ごとの符号）",
    "multi_task は課題の重みで total_loss を足す"
  ],
  "引数": { "model": "モデル", "records": "学習データ" },
  "戻り値": { "metrics": "診断値" }
}
*/
std::map<std::string, double> diagnose(const LearnerModel& model, const std::vector<LearnerRecord>& records) {
    double value_error = 0.0;
    double policy_loss = 0.0;
    double q_error = 0.0;
    const std::vector<double> targets = diagnosis_targets(model.family, records);
    for (std::size_t index = 0; index < records.size(); ++index) {
        const LearnerRecord& record = records[index];
        const double error = value_of(model, record.state) - targets[index];
        value_error += error * error;
        if (!model.logits.empty()) {
            const std::vector<double> probabilities = ai::softmax(read_row(model.logits, record));
            if (model.family == LearningFamily::distillation) {
                std::vector<double> teacher = record.teacher_logits;
                for (double& logit : teacher)
                    logit /= model.parameters.at("temperature");
                const std::vector<double> wanted = ai::softmax(teacher);
                for (std::size_t i = 0; i < wanted.size(); ++i)
                    policy_loss -= wanted[i] * std::log(std::max(probabilities[i], std::numeric_limits<double>::min()));
            } else {
                policy_loss -=
                    std::log(std::max(probabilities[action_index(record)], std::numeric_limits<double>::min()));
            }
        }
        if (!model.q_values.empty()) {
            const double diff = read_row(model.q_values, record)[action_index(record)] - record.target;
            q_error += diff * diff;
        }
    }
    const auto count = static_cast<double>(records.size());
    std::map<std::string, double> metrics;
    if (!model.values.empty())
        metrics["value_mse"] = value_error / count;
    if (!model.logits.empty())
        metrics["policy_nll"] = policy_loss / count;
    if (!model.q_values.empty())
        metrics["q_mse"] = q_error / count;
    if (model.family == LearningFamily::multi_task) {
        const std::vector<double> losses{metrics["value_mse"], metrics["policy_nll"]};
        const std::vector<double> weights{model.parameters.at("value_task_weight"),
                                          model.parameters.at("policy_task_weight")};
        metrics["total_loss"] = ai::multi_task_loss(losses, weights);
    }
    return metrics;
}

/*
{
  "責務": { "check_key": "モデルへ書くキーに区切り文字が無いことを検査する" },
  "引数": { "key": "局面・手・版の文字列" },
  "戻り値": { "key": "同じ文字列" },
  "エラー": { "std::runtime_error": "タブ・改行を含む" }
}
*/
const std::string& check_key(const std::string& key) {
    if (key.find_first_of("\t\r\n") != std::string::npos)
        throw std::runtime_error("キーにタブ・改行は使えません");
    return key;
}

} // namespace

std::string learner_template_id(LearningFamily family) {
    return "learner_" + std::string(ai::learning_family_name(family));
}

TrainingTemplate learner_training_template(LearningFamily family) {
    TrainingTemplate tmpl;
    tmpl.template_id = learner_template_id(family);
    tmpl.trainer_type = TrainerType::TemporalDifference;
    // 学習率と周回数の既定値・下限は既存の参照テンプレート（#66）と同じ。上限は更新式の条件 (0, 1]。
    tmpl.hyperparameters = {{"learning_rate", 1e-5, 1.0, 1e-3, false}, {"epochs", 1, 100, 10, true}};
    auto& h = tmpl.hyperparameters;
    const HyperparameterRange discount{"discount", 0.0, 1.0, 0.99, false}; // 既定値は td_value_baseline と同じ
    switch (family) {
    case LearningFamily::td:
        tmpl.display_name = "TD(0) 価値学習";
        h.push_back(discount);
        break;
    case LearningFamily::n_step_td:
        tmpl.display_name = "n-step TD 価値学習";
        h.push_back(discount);
        h.push_back({"n_step", 1, 1024, 1,
                     true}); // 既定値は探索の初期値。範囲の上限は仮（#211）。実際の値は tune_parameters が選ぶ
        break;
    case LearningFamily::td_lambda:
        tmpl.display_name = "TD(lambda) 価値学習";
        h.push_back(discount);
        h.push_back({"trace_decay", 0.0, 1.0, 0.8, false}); // 既定値は td_value_baseline と同じ
        break;
    case LearningFamily::policy:
        tmpl.display_name = "方策勾配学習";
        tmpl.trainer_type = TrainerType::Supervised;
        break;
    case LearningFamily::value:
        tmpl.display_name = "価値の教師あり学習";
        break;
    case LearningFamily::q:
        tmpl.display_name = "Q 学習";
        h.push_back(discount);
        break;
    case LearningFamily::policy_value:
        tmpl.display_name = "方策と価値の学習";
        tmpl.trainer_type = TrainerType::PolicyValue;
        break;
    case LearningFamily::offline_rl:
        tmpl.display_name = "オフラインRL（advantage重み）";
        tmpl.trainer_type = TrainerType::Supervised;
        h.push_back({"beta", 1e-6, 1e6, 1.0, false}); // 範囲は仮（#211）。値は tune_parameters が選ぶ
        h.push_back(
            {"max_weight", 1e-6, 1e6, 20.0, false}); // 範囲と既定値 20 は仮（#211）。値は tune_parameters が選ぶ
        break;
    case LearningFamily::self_play:
        tmpl.display_name = "自己対局の結果学習";
        break;
    case LearningFamily::distillation:
        tmpl.display_name = "蒸留";
        tmpl.trainer_type = TrainerType::Supervised;
        h.push_back({"temperature", 1e-6, 1e6, 1.0, false}); // 範囲は仮（#211）。値は tune_parameters が選ぶ
        break;
    case LearningFamily::multi_task:
        tmpl.display_name = "多課題学習（価値と方策）";
        tmpl.trainer_type = TrainerType::PolicyValue;
        h.push_back({"value_task_weight", 0.0, 1.0, 1.0, false});
        h.push_back({"policy_task_weight", 0.0, 1.0, 1.0, false});
        break;
    case LearningFamily::ensemble:
        tmpl.display_name = "アンサンブル（Integrated層）";
        h.push_back({"member_count", 2, 64, 2, true}); // 上限は仮（#211）。値は tune_parameters が選ぶ
        h.push_back({"inclusion_probability", 0.0, 1.0, 0.5,
                     false}); // 既定値は探索の初期値（#211）。値は tune_parameters が選ぶ
        break;
    default:
        throw std::invalid_argument("unknown learning family");
    }
    tmpl.required_dataset_roles = {"training"};
    tmpl.required_checkpoint_fields = {"weights", "family", "hyperparameters", "seed"};
    tmpl.hardware = {false, false, 0, "fp32"}; // 表形式のためCPUで動く
    tmpl.compatibility = {"tabular_family_v1", 1, 1, {"state_key_v1"}};
    return tmpl;
}

void register_learner_training_templates(TrainingTemplateRegistry& registry) {
    TrainingTemplateRegistry staged = registry;
    for (const LearningFamily family : ai::kLearningFamilies)
        staged.register_template(learner_training_template(family));
    registry = std::move(staged);
}

LearnerModel make_learner_model(LearningFamily family, const std::map<std::string, double>& overrides,
                                std::uint64_t seed) {
    LearnerModel model;
    model.family = family;
    model.seed = seed;
    const TrainingTemplate tmpl = learner_training_template(family);
    for (const HyperparameterRange& range : tmpl.hyperparameters)
        model.parameters[range.name] = range.default_value;
    for (const auto& [name, value] : overrides) {
        const auto range = std::find_if(tmpl.hyperparameters.begin(), tmpl.hyperparameters.end(),
                                        [&name = name](const HyperparameterRange& r) { return r.name == name; });
        if (range == tmpl.hyperparameters.end())
            throw std::invalid_argument("この学習器に無いパラメータです: " + name);
        if (!std::isfinite(value) || value < range->minimum || value > range->maximum ||
            (range->integer && value != std::floor(value)))
            throw std::invalid_argument("パラメータが範囲外です: " + name);
        model.parameters[name] = value;
    }
    return model;
}

std::vector<LearnerRecord> read_learner_records(std::istream& in) {
    std::vector<LearnerRecord> records;
    std::set<std::string> finished;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty() || line.front() == '#')
            continue;
        const std::vector<std::string> columns = split(line, '\t');
        if (columns.size() != 9)
            throw std::invalid_argument("学習データはタブ区切りの9列です");
        LearnerRecord record{columns[0],
                             columns[1],
                             columns[2],
                             parse_number(columns[3]),
                             parse_number(columns[4]),
                             parse_number(columns[5]),
                             parse_number(columns[6]),
                             {},
                             {}};
        if (columns[7] != "-")
            record.actions = split(columns[7], ',');
        if (columns[8] != "-") {
            for (const std::string& logit : split(columns[8], ','))
                record.teacher_logits.push_back(parse_number(logit));
        }
        if (record.source_strength < 0.0 || record.source_strength > 1.0 || record.confidence < 0.0 ||
            record.confidence > 1.0)
            throw std::invalid_argument("source_strength と confidence は [0, 1] です");
        if (!records.empty() && records.back().episode != record.episode)
            finished.insert(records.back().episode);
        if (finished.count(record.episode) != 0)
            throw std::invalid_argument("同じ系列の行は続けて並べます: " + record.episode);
        records.push_back(std::move(record));
    }
    if (records.empty())
        throw std::invalid_argument("学習データがありません");
    return records;
}

std::vector<LearnerRecord> synthetic_learner_records() {
    // 値は動作確認用の合成データ（#211）。手 a を指した系列は結果 1、手 b の系列は -1 とする。
    // 局面の鍵は結果ごとに分ける（g0..g2 と b0..b2）。同じ結果の系列どうしで鍵を共有し、結果の符号を局面で当てられるようにする。
    // 旧版は両方の結果が同じ局面を共有して教師値の平均が 0 になり、どの学習率も学習しない 1e-5 が選ばれていた。
    std::vector<LearnerRecord> records;
    for (int episode = 0; episode < 4; ++episode) {
        const bool good = episode % 2 == 0;
        const double result = good ? 1.0 : -1.0;
        for (int ply = 0; ply < 3; ++ply) {
            records.push_back({"synthetic-" + std::to_string(episode),
                               std::string(good ? "g" : "b") + std::to_string(ply),
                               good ? "a" : "b",
                               ply == 2 ? result : 0.0,
                               result,
                               1.0,
                               good ? 1.0 : 0.5,
                               {"a", "b"},
                               good ? std::vector<double>{1.0, -1.0} : std::vector<double>{-1.0, 1.0}});
        }
    }
    return records;
}

LearnerReport train_learner(LearnerModel& model, const std::vector<LearnerRecord>& records,
                            const std::string& dataset_version) {
    if (dataset_version.empty() || dataset_version.find_first_of("\t\r\n") != std::string::npos)
        throw std::invalid_argument("dataset_version が空か、改行・タブを含みます");
    check_records(model.family, records);

    LearnerModel next = model; // 途中の失敗で呼び出し側のモデルを変えない
    std::mt19937_64 random(next.seed);
    random.discard(next.draws);
    const auto epochs = static_cast<std::uint64_t>(next.parameters.at("epochs"));
    for (std::uint64_t epoch = 0; epoch < epochs; ++epoch) {
        std::vector<LearnerRecord> episode;
        for (std::size_t i = 0; i < records.size(); ++i) {
            episode.push_back(records[i]);
            if (i + 1 == records.size() || records[i + 1].episode != records[i].episode) {
                train_episode(next, episode, random);
                episode.clear();
            }
        }
        ++next.epochs_done;
    }
    next.dataset_version = dataset_version;
    LearnerReport report{records.size(), records.size() * epochs, diagnose(next, records)};
    model = std::move(next);
    return report;
}

namespace {

/*
{
  "責務": { "is_tunable": "自動調整の対象（既定値が仮の項目と学習率。#211）かを返す" },
  "引数": { "name": "パラメータ名" },
  "戻り値": { "tunable": "対象なら true" }
}
*/
bool is_tunable(const std::string& name) {
    static const std::set<std::string> names{
        "learning_rate", "n_step", "beta", "max_weight", "temperature", "member_count", "inclusion_probability"};
    return names.count(name) != 0;
}

/*
{
  "責務": { "tuning_candidates": "調整対象の候補値を作る（範囲内、昇順、重複なし）" },
  "処理": [
    "確率（inclusion_probability）は 0.1 刻み",
    "整数は範囲の下限から2倍ずつ",
    "その他は 10 の累乗（範囲の端は範囲に収めて含める）"
  ],
  "引数": { "range": "調整対象の範囲" },
  "戻り値": { "values": "候補値の列" }
}
*/
std::vector<double> tuning_candidates(const HyperparameterRange& range) {
    std::vector<double> values;
    if (range.name == "inclusion_probability") {
        for (int i = 1; i <= 9; ++i)
            values.push_back(i / 10.0);
    } else if (range.integer) {
        for (double value = range.minimum; value <= range.maximum; value *= 2.0)
            values.push_back(value);
    } else {
        const int low = static_cast<int>(std::floor(std::log10(range.minimum)));
        const int high = static_cast<int>(std::ceil(std::log10(range.maximum)));
        for (int exponent = low; exponent <= high; ++exponent)
            values.push_back(std::min(range.maximum, std::max(range.minimum, std::pow(10.0, exponent))));
    }
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

/*
{
  "責務": { "validation_loss": "検証の行で診断し、評価値・方策・Q の誤差の和を返す" },
  "引数": { "model": "学習済みモデル", "records": "検証の行" },
  "戻り値": { "loss": "損失（計算できない時は無限大）" }
}
*/
double validation_loss(const LearnerModel& model, const std::vector<LearnerRecord>& records) {
    const auto metrics = diagnose(model, records);
    double loss = 0.0;
    for (const char* name : {"value_mse", "policy_nll", "q_mse"}) {
        const auto found = metrics.find(name);
        if (found != metrics.end())
            loss += found->second;
    }
    return std::isfinite(loss) ? loss : std::numeric_limits<double>::infinity();
}

} // namespace

TuningResult tune_parameters(LearningFamily family, const std::map<std::string, double>& fixed,
                             const std::vector<LearnerRecord>& records, std::uint64_t seed) {
    if (records.empty())
        throw std::invalid_argument("学習データがありません");
    check_records(family, records);

    // 系列を初出の順に番号づけし、系列単位の K 折に分ける（K は系列数と 4 の小さい方。系列が1つだけなら K = 1）
    std::map<std::string, std::size_t> order;
    for (const LearnerRecord& record : records)
        order.emplace(record.episode, order.size());
    const std::size_t count = order.size();
    const std::size_t folds = count < 2 ? 1 : std::min<std::size_t>(count, 4);
    struct Fold {
        std::vector<LearnerRecord> training;
        std::vector<LearnerRecord> validation;
    };
    std::vector<Fold> splits(folds);
    for (const LearnerRecord& record : records) {
        const std::size_t index = order.at(record.episode);
        for (std::size_t fold = 0; fold < folds; ++fold) {
            if (folds == 1) {
                // 系列が1つだけの時は学習データで代用する（検証の値は参考程度）
                splits[fold].training.push_back(record);
                splits[fold].validation.push_back(record);
            } else {
                (index % folds == fold ? splits[fold].validation : splits[fold].training).push_back(record);
            }
        }
    }

    const TrainingTemplate tmpl = learner_training_template(family);
    const auto merged = [&](const std::map<std::string, double>& chosen) {
        std::map<std::string, double> parameters = fixed;
        parameters.insert(chosen.begin(), chosen.end());
        return parameters;
    };
    // 各折で学習し、検証損失の平均を返す
    const auto score = [&](const std::map<std::string, double>& chosen) {
        double total = 0.0;
        for (const Fold& split : splits) {
            LearnerModel model = make_learner_model(family, merged(chosen), seed);
            train_learner(model, split.training, "tuning-split");
            total += validation_loss(model, split.validation);
        }
        return total / static_cast<double>(folds);
    };

    TuningResult result;
    // 検証に使った系列の数（各系列は1回ずつ検証に使う。系列が1つだけの時は 0）
    result.validation_episodes = count < 2 ? 0 : count;
    std::map<std::string, double> chosen;
    double best_score = score(chosen);

    // 学習率を先に調整し、残りを順に調整する（1周の座標降下）
    std::vector<HyperparameterRange> targets;
    for (const HyperparameterRange& range : tmpl.hyperparameters)
        if (range.name == "learning_rate" && fixed.count(range.name) == 0)
            targets.push_back(range);
    for (const HyperparameterRange& range : tmpl.hyperparameters)
        if (range.name != "learning_rate" && is_tunable(range.name) && fixed.count(range.name) == 0)
            targets.push_back(range);

    for (const HyperparameterRange& range : targets) {
        const bool log_scale = range.name != "inclusion_probability" && !range.integer;
        std::vector<double> candidates = tuning_candidates(range);
        candidates.insert(candidates.begin(), range.default_value); // 既定値を先に評価する
        // 既定値は現在の最良として評価済みなので、同点では既定値（先に評価した値）を残す
        double best_value = range.default_value;
        const auto try_value = [&](double value) {
            if (!(value >= range.minimum && value <= range.maximum))
                return;
            std::map<std::string, double> trial = chosen;
            trial[range.name] = value;
            const double trial_score = score(trial);
            if (trial_score < best_score) {
                best_score = trial_score;
                best_value = value;
            }
        };
        for (const double value : candidates)
            try_value(value);
        if (log_scale) {
            const double step = std::sqrt(10.0);
            try_value(best_value * step);
            try_value(best_value / step);
        }
        chosen[range.name] = best_value;
    }
    result.values = chosen;
    result.validation_score = best_score;
    return result;
}

std::string content_dataset_version(const std::vector<LearnerRecord>& records) {
    std::ostringstream text;
    text.precision(17);
    for (const LearnerRecord& record : records) {
        text << record.episode << '\t' << record.state << '\t' << record.action << '\t' << record.reward << '\t'
             << record.target << '\t' << record.source_strength << '\t' << record.confidence << '\t';
        for (const std::string& action : record.actions)
            text << action << ',';
        text << '\t';
        for (const double logit : record.teacher_logits)
            text << logit << ',';
        text << '\n';
    }
    std::uint64_t hash = 14695981039346656037ULL; // FNV-1a 64bit
    for (const unsigned char byte : text.str()) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    std::ostringstream out;
    out << "records-" << std::hex << std::setw(16) << std::setfill('0') << hash;
    return out.str();
}

void save_learner_model(const LearnerModel& model, std::ostream& out) {
    out.precision(17);
    out << kModelHeader << '\n';
    out << "family\t" << ai::learning_family_name(model.family) << '\n';
    out << "dataset\t" << check_key(model.dataset_version) << '\n';
    out << "seed\t" << model.seed << "\nepochs\t" << model.epochs_done << "\ndraws\t" << model.draws << '\n';
    for (const auto& [name, value] : model.parameters)
        out << "param\t" << name << '\t' << value << '\n';
    for (const auto& [state, value] : model.values)
        out << "v\t" << check_key(state) << '\t' << value << '\n';
    for (const auto& [state, members] : model.members) {
        for (const double member : members)
            out << "m\t" << check_key(state) << '\t' << member << '\n';
    }
    for (const auto& [state, row] : model.logits) {
        for (const auto& [action, value] : row)
            out << "p\t" << check_key(state) << '\t' << check_key(action) << '\t' << value << '\n';
    }
    for (const auto& [state, row] : model.q_values) {
        for (const auto& [action, value] : row)
            out << "q\t" << check_key(state) << '\t' << check_key(action) << '\t' << value << '\n';
    }
    out << "end\n";
    if (!out)
        throw std::runtime_error("モデルを書き出せません");
}

LearnerModel load_learner_model(std::istream& in) {
    std::string line;
    if (!std::getline(in, line) || line != kModelHeader)
        throw std::runtime_error("モデルの見出しが違います");
    LearnerModel model;
    bool has_family = false;
    while (std::getline(in, line)) {
        if (line == "end" && has_family)
            return model;
        const std::vector<std::string> c = split(line, '\t');
        try {
            if (c.size() == 2 && c[0] == "family") {
                const auto family = ai::learning_family_from_name(c[1]);
                if (!family)
                    break;
                model.family = *family;
                has_family = true;
            } else if (c.size() == 2 && c[0] == "dataset") {
                model.dataset_version = c[1];
            } else if (c.size() == 2 && c[0] == "seed") {
                model.seed = std::stoull(c[1]);
            } else if (c.size() == 2 && c[0] == "epochs") {
                model.epochs_done = std::stoull(c[1]);
            } else if (c.size() == 2 && c[0] == "draws") {
                model.draws = std::stoull(c[1]);
            } else if (c.size() == 3 && c[0] == "param") {
                model.parameters[c[1]] = parse_number(c[2]);
            } else if (c.size() == 3 && c[0] == "v") {
                model.values[c[1]] = parse_number(c[2]);
            } else if (c.size() == 3 && c[0] == "m") {
                model.members[c[1]].push_back(parse_number(c[2]));
            } else if (c.size() == 4 && c[0] == "p") {
                model.logits[c[1]][c[2]] = parse_number(c[3]);
            } else if (c.size() == 4 && c[0] == "q") {
                model.q_values[c[1]][c[2]] = parse_number(c[3]);
            } else {
                break;
            }
        } catch (const std::logic_error&) {
            throw std::runtime_error("モデルの数値を読めません");
        }
    }
    throw std::runtime_error("モデルの行の形式が違うか、途中で切れています");
}

} // namespace kadoka::shogi::training
