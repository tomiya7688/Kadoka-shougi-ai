#include "kadoka/training/bad_move_teacher.hpp"

#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace kadoka::shogi::training {

namespace {

// {
//   責務: [is_unit_interval: 値が有限かつ[0,1]の範囲にあるかを判定する],
//   処理: [1: 有限かを確認する 2: 0以上1以下かを確認する],
//   引数: [value: 判定する値],
//   戻り値: [bool: 有限かつ[0,1]ならtrue]
// }
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

// {
//   責務: [make_record_id: 対局IDと手数から分割用のレコードIDを作る],
//   処理: [1: 対局IDに区切り記号と手数を付ける（手数は数字だけなので末尾の区切りで一意に読める）],
//   引数: [game_id: 対局の識別子] [ply: 手数],
//   戻り値: [record_id: 分割用のレコードID],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string make_record_id(const std::string& game_id, const std::uint64_t ply) {
    return game_id + "#" + std::to_string(ply);
}

// {
//   責務: [validate_config: 教師データ生成の設定の出所IDを検査する],
//   処理: [1: データセットIDが空でないか確かめる 2: データセットの版が空でないか確かめる],
//   引数: [config: 検査する設定],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [std::invalid_argument: データセットIDまたは版が空の場合]
// }
void validate_config(const BadMoveTeacherConfig& config) {
    if (config.dataset_id.empty() || config.dataset_revision.empty())
        throw std::invalid_argument("dataset_id and dataset_revision must not be empty");
}

} // namespace

// {
//   責務: [build_bad_move_teacher: 対局記録から悪手の教師データ（候補の教師行・対局単位の分割・不一致の収集）を作る],
//   処理: [1: 設定の出所IDと対局IDを検査し、(game_id, ply) の重複を拒否する]
//        [2: 各記録を悪手候補の入力にして generate_bad_move_labels で候補を作る]
//        [3: 候補になった記録だけを教師行にし、深刻度を target_badness とする]
//        [4: 全記録を対局単位で split_by_game により分割し、各行へ割り当てる]
//        [5: 後続評価の観測がある記録について、候補を「危険」・非候補を「安全」として collect_mistakes で不一致を収集する],
//   引数: [records: 対局記録の局面一覧] [config: 教師データ生成の設定],
//   戻り値: [set: 教師行・件数・不一致の収集結果・分割結果],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 出所IDや対局IDが空、(game_id, ply) が重複、信頼度や観測値が不正、または閾値・比率・不一致閾値が範囲外の場合]
// }
BadMoveTeacherSet build_bad_move_teacher(std::span<const BadMoveTeacherRecord> records,
                                         const BadMoveTeacherConfig& config) {
    validate_config(config);

    // 1. 対局IDと (game_id, ply) の一意性を検査する。候補の対応付けは一意性に依存する。
    std::set<std::pair<std::string, std::uint64_t>> seen;
    for (const BadMoveTeacherRecord& record : records) {
        if (record.game_id.empty())
            throw std::invalid_argument("game_id must not be empty");
        if (!seen.emplace(record.game_id, record.ply).second)
            throw std::invalid_argument("duplicate (game_id, ply): " + make_record_id(record.game_id, record.ply));
        // 後続評価の観測は、与えられた時だけ検査する（未観測は除外として扱う）。
        if (record.observed_collapse.has_value() && !is_unit_interval(record.observed_confidence))
            throw std::invalid_argument("observed_confidence must be finite and within [0, 1]");
    }

    // 2. 悪手候補を作る。generate_bad_move_labels は候補だけを入力順に返す。
    std::vector<BadMoveCandidateInput> inputs;
    inputs.reserve(records.size());
    for (const BadMoveTeacherRecord& record : records) {
        BadMoveCandidateInput input;
        input.game_id = record.game_id;
        input.ply = record.ply;
        input.eval_before_cp = record.eval_before_cp;
        input.eval_after_cp = record.eval_after_cp;
        input.material_loss = record.material_loss;
        input.king_safety_drop_cp = record.king_safety_drop_cp;
        input.confidence = record.confidence;
        input.provenance = record.provenance;
        inputs.push_back(std::move(input));
    }
    const std::vector<BadMoveLabel> labels = generate_bad_move_labels(inputs, config.thresholds);

    // 候補の順序は入力順と一致するため、先頭から突き合わせて候補か判定する。
    std::vector<bool> is_candidate(records.size(), false);
    std::size_t label_index = 0;
    for (std::size_t i = 0; i < records.size(); ++i) {
        if (label_index < labels.size() && labels[label_index].game_id == records[i].game_id &&
            labels[label_index].ply == records[i].ply) {
            is_candidate[i] = true;
            ++label_index;
        }
    }
    // 候補の対応が全て取れたことを確認する。取れない場合は入力と出力の対応が崩れている。
    if (label_index != labels.size())
        throw std::runtime_error("bad move labels do not match input order");

    // 3. 分割は候補の有無に関係なく全記録で行い、対局の途中での漏れを防ぐ。
    std::vector<kadoka::dataset::SplitRecord> split_records;
    split_records.reserve(records.size());
    for (const BadMoveTeacherRecord& record : records)
        split_records.push_back({make_record_id(record.game_id, record.ply), record.game_id});
    kadoka::dataset::SplitResult split = kadoka::dataset::split_by_game(split_records, config.seed, config.ratios);

    std::unordered_map<std::string, kadoka::dataset::SplitName> split_of;
    for (const kadoka::dataset::SplitAssignment& assignment : split.assignments)
        split_of.emplace(assignment.record_id, assignment.split);

    BadMoveTeacherSet set;
    set.split = std::move(split);

    // 4. 候補の教師行を作る。候補にならなかった局面は負例にせず件数だけ数える。
    for (std::size_t i = 0; i < records.size(); ++i) {
        if (!is_candidate[i]) {
            ++set.unlabeled_count;
            continue;
        }
        const BadMoveLabel& label = labels[set.rows.size()];
        BadMoveTeacherRow row;
        row.game_id = label.game_id;
        row.ply = label.ply;
        row.split = split_of.at(make_record_id(label.game_id, label.ply));
        row.target_badness = label.severity;
        row.reasons = label.reasons;
        row.confidence = label.confidence;
        row.provenance = label.provenance;
        set.rows.push_back(std::move(row));
    }

    // 5. 後続評価がある記録だけ不一致を収集する。候補を「危険」、非候補を「安全」とみなす。
    std::vector<mining::JudgementCase> cases;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const BadMoveTeacherRecord& record = records[i];
        if (!record.observed_collapse.has_value())
            continue;
        mining::JudgementCase judgement;
        judgement.provenance.dataset_id = config.dataset_id;
        judgement.provenance.dataset_revision = config.dataset_revision;
        judgement.provenance.sample_id = make_record_id(record.game_id, record.ply);
        judgement.predicted = is_candidate[i] ? mining::SafetyVerdict::unsafe : mining::SafetyVerdict::safe;
        judgement.observed = *record.observed_collapse ? mining::SafetyVerdict::unsafe : mining::SafetyVerdict::safe;
        judgement.observed_confidence = record.observed_confidence;
        cases.push_back(std::move(judgement));
    }
    set.hard_mining = mining::collect_mistakes(cases, config.mistake_thresholds);

    return set;
}

} // namespace kadoka::shogi::training
