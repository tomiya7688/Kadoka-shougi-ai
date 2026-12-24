#include "kadoka/stardust/specimen_archive.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::stardust {

namespace {

/*
{
  "責務": "check_params: 方策の範囲を確かめる",
  "処理": ["1: material_percent が 50〜150 の外なら例外にする", "2: mobility_weight が 0〜30 の外なら例外にする"],
  "引数": { "params": "確かめる方策" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "範囲の外の時" }
}
*/
void check_params(const StrategyParams& params) {
    if (params.material_percent < 50 || params.material_percent > 150) {
        throw std::invalid_argument("material_percent must be in [50, 150]");
    }
    if (params.mobility_weight < 0 || params.mobility_weight > 30) {
        throw std::invalid_argument("mobility_weight must be in [0, 30]");
    }
}

/*
{
  "責務": "check_axis: 記述子の軸が区分の範囲内か確かめる",
  "引数": { "value": "軸の値", "bins": "区分数", "name": "軸の名前（例外の文言に使う）" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "0以上 bins 未満の外の時" }
}
*/
void check_axis(int value, int bins, const char* name) {
    if (value < 0 || value >= bins) {
        throw std::invalid_argument(std::string(name) + " is out of range");
    }
}

/*
{
  "責務": "check_descriptor: 記述子の全軸が範囲内か確かめる",
  "引数": { "descriptor": "確かめる記述子" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "いずれかの軸が範囲の外の時" }
}
*/
void check_descriptor(const Descriptor& descriptor) {
    check_axis(descriptor.style, kStyleBins, "style");
    check_axis(descriptor.attack, kAttackBins, "attack");
    check_axis(descriptor.difficulty, kDifficultyBins, "difficulty");
}

/*
{
  "責務": "better_candidate: 候補の品質が現在の標本より厳密に高いかを調べる（置き換えの判定）",
  "処理": ["1: 候補と現在の標本の全体の品質を求める", "2: 候補の方が厳密に高ければ true にする"],
  "引数": { "candidate": "候補の標本", "incumbent": "現在の標本" },
  "戻り値": { "better": "候補が厳密に高いか" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool better_candidate(const Specimen& candidate, const Specimen& incumbent) {
    return quality(candidate.total) > quality(incumbent.total);
}

/*
{
  "責務": "append_record: 記録を正規化した文字列にして連結する",
  "引数": { "out": "連結先の文字列", "record": "記録" },
  "戻り値": "なし",
  "副作用": { "out": "文字列を追記する" },
  "エラー": "なし"
}
*/
void append_record(std::string& out, const Record& record) {
    out += std::to_string(record.wins) + "/" + std::to_string(record.draws) + "/" + std::to_string(record.losses);
}

} // namespace

/*
{
  "責務": "default_strategy_params: 標本箱が空の時に使う既定の方策を返す",
  "戻り値": { "params": "駒の重み100%、手数の重み0 の方策" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
StrategyParams default_strategy_params() noexcept {
    return StrategyParams{100, 0};
}

/*
{
  "責務": "difficulty_bin: 合法手数から局面難度の区分を決める",
  "処理": ["1: 負の値は例外にする", "2: 20以下は0、51以上は2、それ以外は1にする"],
  "引数": { "legal_move_count": "局面の合法手数" },
  "戻り値": { "bin": "局面難度の区分" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "legal_move_count が負の時" }
}
*/
int difficulty_bin(int legal_move_count) {
    if (legal_move_count < 0) {
        throw std::invalid_argument("legal_move_count must be non-negative");
    }
    // 境界の 20 と 51 は暫定値（#556）。設計書の区分（20以下・51以上）に合わせる
    if (legal_move_count <= 20) {
        return 0;
    }
    if (legal_move_count >= 51) {
        return 2;
    }
    return 1;
}

/*
{
  "責務": "describe: 方策と局面難度から記述子を決める",
  "処理": [
    "1: 方策の範囲と難度の範囲を確かめる",
    "2: 戦型を mobility_weight / 8 を kStyleBins - 1 で頭打ちにして決める",
    "3: 攻守を material_percent から決める（90未満は0、110以下は1、それ以外は2）"
  ],
  "引数": { "params": "方策", "difficulty": "局面難度の区分" },
  "戻り値": { "descriptor": "記述子" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "方策または difficulty の範囲の外の時" }
}
*/
Descriptor describe(const StrategyParams& params, int difficulty) {
    check_params(params);
    check_axis(difficulty, kDifficultyBins, "difficulty");

    Descriptor descriptor;
    // 区幅 8 と攻守の境界 90・110 は暫定値（#556）
    descriptor.style = std::min(kStyleBins - 1, params.mobility_weight / 8);
    if (params.material_percent < 90) {
        descriptor.attack = 0;
    } else if (params.material_percent <= 110) {
        descriptor.attack = 1;
    } else {
        descriptor.attack = 2;
    }
    descriptor.difficulty = difficulty;
    return descriptor;
}

/*
{
  "責務": "cell_index: 記述子の区画番号を返す",
  "処理": ["1: 各軸が範囲内か確かめる", "2: (difficulty * kStyleBins + style) * kAttackBins + attack を返す"],
  "引数": { "descriptor": "区画を調べる記述子" },
  "戻り値": { "index": "区画番号" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "いずれかの軸が範囲の外の時" }
}
*/
std::size_t cell_index(const Descriptor& descriptor) {
    check_descriptor(descriptor);
    const auto index = (descriptor.difficulty * kStyleBins + descriptor.style) * kAttackBins + descriptor.attack;
    return static_cast<std::size_t>(index);
}

/*
{
  "責務": "Record::games: 対局数（勝ち・引き分け・負けの合計）を返す",
  "戻り値": { "games": "対局数" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::uint32_t Record::games() const noexcept {
    return wins + draws + losses;
}

/*
{
  "責務": "Record::score: 得点（勝ち + 0.5 × 引き分け）を返す",
  "戻り値": { "score": "得点" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
double Record::score() const noexcept {
    return static_cast<double>(wins) + 0.5 * static_cast<double>(draws);
}

/*
{
  "責務": "quality: 勝敗の比率を事前分布で縮めた品質を返す",
  "処理": ["1: 事前分布の強さが0以下なら例外にする", "2: (得点 + K × 0.5) / (対局数 + K) を返す"],
  "引数": { "record": "対局記録", "prior_strength": "事前分布の強さ K" },
  "戻り値": { "quality": "0〜1 の品質" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "prior_strength が0以下の時" }
}
*/
double quality(const Record& record, double prior_strength) {
    if (prior_strength <= 0.0) {
        throw std::invalid_argument("prior_strength must be positive");
    }
    return (record.score() + prior_strength * 0.5) / (static_cast<double>(record.games()) + prior_strength);
}

/*
{
  "責務": "opponent_quality: 相手ごとの品質を、全体の品質へ縮めて返す",
  "処理": [
    "1: 事前分布の強さが0以下なら例外にする",
    "2: 相手の識別子が空なら全体の品質を返す",
    "3: 相手での得点と K × 全体の品質の和を、相手での対局数 + K で割る"
  ],
  "引数": { "specimen": "標本", "opponent": "相手の識別子", "prior_strength": "事前分布の強さ K" },
  "戻り値": { "quality": "相手に応じた品質" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "prior_strength が0以下の時" }
}
*/
double opponent_quality(const Specimen& specimen, std::string_view opponent, double prior_strength) {
    const double overall = quality(specimen.total, prior_strength);
    if (opponent.empty()) {
        return overall;
    }
    Record record{};
    const auto found = specimen.by_opponent.find(opponent);
    if (found != specimen.by_opponent.end()) {
        record = found->second;
    }
    return (record.score() + prior_strength * overall) / (static_cast<double>(record.games()) + prior_strength);
}

/*
{
  "責務": "SpecimenArchive::offer: 候補の標本を区画に入れる。空の区画、または品質が厳密に高い時だけ入れる",
  "処理": ["1: 記述子から区画番号を求める", "2: 空なら入れる", "3: 候補の品質が現在より厳密に高ければ置き換える", "4: 同点や低い時は残す"],
  "引数": { "candidate": "入れる標本", "descriptor": "標本の区画を決める記述子" },
  "戻り値": { "stored": "入れたか" },
  "副作用": { "cells_": "区画の標本を置き換え得る" },
  "エラー": { "std::invalid_argument": "記述子が範囲の外の時、または標本の id が空の時" }
}
*/
bool SpecimenArchive::offer(const Specimen& candidate, const Descriptor& descriptor) {
    if (candidate.id.empty()) {
        throw std::invalid_argument("specimen id must not be empty");
    }
    auto& slot = cells_[cell_index(descriptor)];
    if (!slot.has_value() || better_candidate(candidate, *slot)) {
        slot = candidate;
        return true;
    }
    return false;
}

/*
{
  "責務": "SpecimenArchive::record_result: 区画の標本の対局記録に、相手との1局の結果を加える",
  "処理": ["1: 区画番号を求める", "2: 区画が空なら何もしない", "3: 全体の記録を増やす", "4: 相手が空でなければ相手の記録も増やす"],
  "引数": { "descriptor": "対局の時に使った区画の記述子", "opponent": "相手の識別子", "outcome": "標本側の結果" },
  "戻り値": { "recorded": "記録したか" },
  "副作用": { "cells_": "区画の標本の対局記録を増やす" },
  "エラー": { "std::invalid_argument": "記述子が範囲の外の時" }
}
*/
bool SpecimenArchive::record_result(const Descriptor& descriptor, std::string_view opponent, Outcome outcome) {
    auto& slot = cells_[cell_index(descriptor)];
    if (!slot.has_value()) {
        return false;
    }
    Record delta{};
    if (outcome == Outcome::Win) {
        delta.wins = 1;
    } else if (outcome == Outcome::Draw) {
        delta.draws = 1;
    } else {
        delta.losses = 1;
    }
    auto add = [&delta](Record& target) {
        target.wins += delta.wins;
        target.draws += delta.draws;
        target.losses += delta.losses;
    };
    add(slot->total);
    if (!opponent.empty()) {
        add(slot->by_opponent[std::string(opponent)]);
    }
    return true;
}

/*
{
  "責務": "SpecimenArchive::select: 局面難度と相手に応じて標本を1体選ぶ",
  "処理": [
    "1: 難度の範囲を確かめる",
    "2: 同じ難度の区画で、相手に応じた品質が最も高い標本を選ぶ（同点は区画番号の小さい方）",
    "3: 同じ難度の区画に標本が無ければ、全区画から同じ基準で選ぶ",
    "4: 標本が無ければ空を返す"
  ],
  "引数": { "difficulty": "局面難度の区分", "opponent": "相手の識別子" },
  "戻り値": { "specimen": "選んだ標本。無ければ std::nullopt" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "difficulty が範囲の外の時" }
}
*/
std::optional<Specimen> SpecimenArchive::select(int difficulty, std::string_view opponent) const {
    check_axis(difficulty, kDifficultyBins, "difficulty");

    const std::size_t per_difficulty = static_cast<std::size_t>(kStyleBins * kAttackBins);
    const std::size_t begin = static_cast<std::size_t>(difficulty) * per_difficulty;

    // 同じ難度の区画を先に、次に全区画を見る。同点は先に見た（区画番号の小さい）方を残す
    for (const auto& range :
         {std::make_pair(begin, begin + per_difficulty), std::make_pair(std::size_t{0}, kCellCount)}) {
        const std::optional<Specimen>* best = nullptr;
        double best_quality = 0.0;
        for (std::size_t index = range.first; index < range.second; ++index) {
            const auto& slot = cells_[index];
            if (!slot.has_value()) {
                continue;
            }
            const double value = opponent_quality(*slot, opponent);
            if (best == nullptr || value > best_quality) {
                best = &slot;
                best_quality = value;
            }
        }
        if (best != nullptr) {
            return *best;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": "SpecimenArchive::cell: 区画の標本を返す",
  "処理": ["1: 記述子から区画番号を求める"],
  "引数": { "descriptor": "区画を決める記述子" },
  "戻り値": { "specimen": "区画の標本。無ければ std::nullopt" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "記述子が範囲の外の時" }
}
*/
const std::optional<Specimen>& SpecimenArchive::cell(const Descriptor& descriptor) const {
    return cells_[cell_index(descriptor)];
}

/*
{
  "責務": "SpecimenArchive::filled_count: 標本が入っている区画の数を返す",
  "処理": ["1: 区画を順に数える"],
  "戻り値": { "count": "標本のある区画の数" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::size_t SpecimenArchive::filled_count() const noexcept {
    std::size_t count = 0;
    for (const auto& slot : cells_) {
        if (slot.has_value()) {
            ++count;
        }
    }
    return count;
}

/*
{
  "責務": "SpecimenArchive::digest_source: 標本箱の内容を正規化した文字列にする",
  "処理": ["1: 区画ごとに番号を書く", "2: 標本があれば id・方策・全体の記録・相手ごとの記録（相手の識別子順）を連結する", "3: 空の区画は番号だけにする"],
  "戻り値": { "text": "区画順に並べた正規化した文字列" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string SpecimenArchive::digest_source() const {
    std::string text;
    for (std::size_t index = 0; index < cells_.size(); ++index) {
        text += "[" + std::to_string(index) + "]";
        const auto& slot = cells_[index];
        if (!slot.has_value()) {
            continue;
        }
        const Specimen& specimen = *slot;
        text += specimen.id + ":" + std::to_string(specimen.params.material_percent) + ":" +
                std::to_string(specimen.params.mobility_weight) + ":";
        append_record(text, specimen.total);
        for (const auto& [opponent, record] : specimen.by_opponent) {
            text += "|" + opponent + "=";
            append_record(text, record);
        }
    }
    return text;
}

} // namespace kadoka::stardust
