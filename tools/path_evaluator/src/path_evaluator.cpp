#include "kadoka/path_evaluator/path_evaluator.hpp"

#include "kadoka/position.hpp"
#include "kadoka/training_sample/training_sample.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::path_evaluator {

namespace {

/*
{
  "責務": { "make_query_sample": "経路履歴から学習器のkeyを作るための最小のsampleを組み立てる" },
  "処理": ["現在局面を position_sfen に入れる", "保持着手列を moves_usi に入れる"],
  "引数": { "history": "現在局面と経路履歴" },
  "戻り値": { "sample": "keyを作るための sample（validate 済みではない）" },
  "副作用": { "なし": "" },
  "補足": ["TrainerV1::make_key は position_sfen と moves_usi しか使わない"]
}
*/
kadoka::training_sample::TrainingSample make_query_sample(const kadoka::shogi::ai_package::PathHistory& history) {
    kadoka::training_sample::TrainingSample sample;
    sample.position_sfen = history.current_position_sfen();
    sample.moves_usi = history.moves_usi();
    return sample;
}

/*
{
  "責務": { "check_candidates": "候補手が空文字・重複を含まず、現在局面で合法かを確かめる" },
  "処理": ["空文字と重複を検査する", "現在局面で USI 表記が合法手に解決できるか検査する"],
  "引数": {
    "position_sfen": "現在局面のSFEN",
    "candidates": "候補手のUSI表記"
  },
  "戻り値": [],
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "空文字・重複・非合法の候補がある場合" }
}
*/
void check_candidates(const std::string& position_sfen, std::span<const std::string> candidates) {
    // 現在局面を一度だけ読み、各候補の合法性を同じ局面で確かめる
    const kadoka::shogi::Position position = kadoka::shogi::Position::from_sfen(position_sfen);
    std::set<std::string> seen;
    for (const std::string& move : candidates) {
        if (move.empty()) {
            throw std::invalid_argument("path evaluator: 空の候補手は使えません");
        }
        if (!seen.insert(move).second) {
            throw std::invalid_argument("path evaluator: 候補手が重複しています: " + move);
        }
        if (!kadoka::shogi::move_from_usi(position, move).has_value()) {
            throw std::invalid_argument("path evaluator: 現在局面で合法でない候補手です: " + move);
        }
    }
}

} // namespace

/*
{
  "責務": { "TrainerModelSource": "学習済みの学習器を情報源として包む" },
  "処理": ["学習器を所有する"],
  "引数": { "trainer": "情報源にする学習器" },
  "戻り値": { "source": "情報源" },
  "副作用": { "なし": "" }
}
*/
TrainerModelSource::TrainerModelSource(kadoka::trainer_v1::TrainerV1 trainer) : trainer_(std::move(trainer)) {}

/*
{
  "責務": { "name": "情報源の名前を返す" },
  "処理": ["学習器のkeyの作り方を見る", "経路を使うなら trainer_history、局面のみなら trainer_position を返す"],
  "引数": {},
  "戻り値": { "name": "情報源の名前" },
  "副作用": { "なし": "" }
}
*/
std::string TrainerModelSource::name() const {
    // 経路を使う学習器かどうかで名前を変える
    return trainer_.mode() == kadoka::trainer_v1::KeyMode::history_aware ? "trainer_history" : "trainer_position";
}

/*
{
  "責務": { "lookup": "履歴に対応する統計を学習器から引く" },
  "処理": ["現在局面と着手列から学習器と同じkeyを作る", "統計にあり件数が1以上なら選択記録を返す"],
  "引数": { "history": "現在局面と経路履歴" },
  "戻り値": { "choice": "統計があれば選択記録、無ければ nullopt" },
  "副作用": { "なし": "" }
}
*/
std::optional<ChoiceStatistics>
TrainerModelSource::lookup(const kadoka::shogi::ai_package::PathHistory& history) const {
    // 学習時と同じ作り方でkeyを作り、統計を探す
    const std::string key = kadoka::trainer_v1::TrainerV1::make_key(trainer_.mode(), make_query_sample(history));
    const auto& stats = trainer_.stats();
    const auto found = stats.find(key);
    if (found == stats.end() || found->second.count == 0) {
        return std::nullopt;
    }
    ChoiceStatistics choice;
    choice.count = found->second.count;
    choice.chosen_counts = found->second.chosen_counts;
    return choice;
}

/*
{
  "責務": { "PathAwareEvaluator": "情報源の順と平滑化の係数を指定して評価器を作る" },
  "処理": ["係数が有限かつ正か確かめる", "情報源の順を保持する"],
  "引数": {
    "sources": "情報源の順",
    "smoothing": "平滑化の係数（既定値は仮の値。実測後に定義する #57）"
  },
  "戻り値": { "evaluator": "評価器" },
  "エラー": { "std::invalid_argument": "係数が有限でない、または正でない場合。空の情報源を含む場合" }
}
*/
PathAwareEvaluator::PathAwareEvaluator(std::vector<std::unique_ptr<PathFeatureSource>> sources, double smoothing)
    : sources_(std::move(sources)), smoothing_(smoothing) {
    // NaN と無限大は std::isfinite で除外し、0以下も拒否する
    if (!std::isfinite(smoothing_) || smoothing_ <= 0.0) {
        throw std::invalid_argument("path evaluator: 平滑化の係数は有限かつ正である必要があります");
    }
    for (const auto& source : sources_) {
        if (!source) {
            throw std::invalid_argument("path evaluator: 空の情報源は使えません");
        }
    }
}

/*
{
  "責務": { "evaluate": "経路履歴の現在局面に対する候補手を評価し、順位をつける" },
  "処理": ["候補を検査する", "情報源を順に引く", "記録があれば平滑化した選択頻度を評価値にする", "記録が無ければ全候補を0にする", "評価値の降順に並べる（同点は入力順）"],
  "引数": {
    "history": "現在局面と経路履歴",
    "candidates": "候補手のUSI表記"
  },
  "戻り値": { "result": "順位づけした候補と使った情報源の名前" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "候補が不正な場合" }
}
*/
EvaluationResult PathAwareEvaluator::evaluate(const kadoka::shogi::ai_package::PathHistory& history,
                                              std::span<const std::string> candidates) const {
    EvaluationResult result;
    if (candidates.empty()) {
        result.source = "empty";
        return result;
    }
    check_candidates(history.current_position_sfen(), candidates);

    // 情報源を先頭から順に引き、最初に記録が見つかったものを使う
    std::optional<ChoiceStatistics> choice;
    for (const auto& source : sources_) {
        choice = source->lookup(history);
        if (choice.has_value()) {
            result.source = source->name();
            break;
        }
    }
    if (!choice.has_value()) {
        result.source = "empty";
    }

    // 評価値は平滑化した選択頻度 (c + s) / (n + s * k)。k は候補数、s は smoothing_
    const double k = static_cast<double>(candidates.size());
    result.ranked.reserve(candidates.size());
    for (const std::string& move : candidates) {
        RankedCandidate ranked;
        ranked.move_usi = move;
        if (choice.has_value()) {
            const auto chosen = choice->chosen_counts.find(move);
            const double c = chosen == choice->chosen_counts.end() ? 0.0 : static_cast<double>(chosen->second);
            const double n = static_cast<double>(choice->count);
            ranked.score = (c + smoothing_) / (n + smoothing_ * k);
        } else {
            // 空モデルでは全候補が同じ評価値になり、入力順のまま残る
            ranked.score = 0.0;
        }
        result.ranked.push_back(std::move(ranked));
    }

    // 同点を崩さないよう安定ソートで降順に並べる
    std::stable_sort(result.ranked.begin(), result.ranked.end(),
                     [](const RankedCandidate& lhs, const RankedCandidate& rhs) { return lhs.score > rhs.score; });
    return result;
}

} // namespace kadoka::path_evaluator
