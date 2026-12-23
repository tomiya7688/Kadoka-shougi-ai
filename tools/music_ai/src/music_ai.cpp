#include "kadoka/music/music_ai.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::music {

namespace {

/* 5音音階（ペンタトニック）の基準音からの半音数。度数は筋から決める */
constexpr std::array<int, 5> kPentatonicDegrees{0, 2, 4, 7, 9};

/* 駒の種類ごとの音価（拍）。歩から玉の順。値はすべて仮の値 #362 */
constexpr std::array<double, 8> kPieceDurations{
    0.25, /* 歩 #362 仮 */
    0.5,  /* 香 #362 仮 */
    0.5,  /* 桂 #362 仮 */
    0.5,  /* 銀 #362 仮 */
    0.75, /* 金 #362 仮 */
    1.0,  /* 角 #362 仮 */
    1.0,  /* 飛 #362 仮 */
    1.5,  /* 玉 #362 仮 */
};

/* 基準音の上限。最大のオクターブ差 24 と度数 9 を足して MIDI の 127 に収めるため 94 とする */
constexpr int kMaxBasePitch = 94;
/* MIDI ノート番号の上限 */
constexpr int kMaxMidiNote = 127;
/* 1オクターブの半音数 */
constexpr int kSemitonesPerOctave = 12;
/* 許容する最大の跳躍（半音数）の上限。2オクターブ分 */
constexpr int kMaxLeapLimit = 24;
/* 退化の検査を行う最小の音数 */
constexpr std::size_t kMinNotesForDegeneracy = 4;

/*
{
  "責務": { "require_in_range": "整数値が閉区間の範囲内かを検査する" },
  "処理": ["値が最小値以上で最大値以下か確かめる", "範囲外なら例外を送出する"],
  "引数": {
    "value": "検査する値",
    "low": "許容する最小値",
    "high": "許容する最大値",
    "name": "エラーに含める項目名"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "値が範囲外" }
}
*/
void require_in_range(const int value, const int low, const int high, const std::string& name) {
    if (value < low || value > high)
        throw std::invalid_argument(name + " must be in [" + std::to_string(low) + ", " + std::to_string(high) + "]");
}

/*
{
  "責務": { "pitch_class_relative": "音の基準音からの半音数を0から11へ正規化する" },
  "処理": ["基準音との差を12で割った余りを求める", "負の値を正へ直す"],
  "引数": { "pitch": "判定する音", "base_pitch": "基準音" },
  "戻り値": { "relative": "基準音からの半音数（0から11）" }
}
*/
int pitch_class_relative(const int pitch, const int base_pitch) {
    return ((pitch - base_pitch) % kSemitonesPerOctave + kSemitonesPerOctave) % kSemitonesPerOctave;
}

/*
{
  "責務": { "piece_duration": "駒の種類から音価（拍）を決める" },
  "処理": ["駒の種類を添字として音価の表から取り出す"],
  "引数": { "piece": "駒の種類" },
  "戻り値": { "beats": "音価（拍）" }
}
*/
double piece_duration(const PieceKind piece) {
    return kPieceDurations[static_cast<std::size_t>(piece)];
}

} /* namespace */

/*
{
  "責務": { "validate_move": "着手の値が写像の入力として有効かを検査する" },
  "処理": [
    "移動先の筋と段を1から9で検査する",
    "打ちでなければ移動元の筋と段を1から9で検査する",
    "打ちなら移動元を0で検査する"
  ],
  "引数": { "move": "検査する着手" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "範囲外の座標、または打ちと移動元の不整合" }
}
*/
void validate_move(const MoveEvent& move) {
    require_in_range(move.to_file, 1, 9, "to_file");
    require_in_range(move.to_rank, 1, 9, "to_rank");
    if (move.is_drop) {
        if (move.from_file != 0 || move.from_rank != 0)
            throw std::invalid_argument("drop move must have from_file and from_rank set to 0");
        return;
    }
    require_in_range(move.from_file, 1, 9, "from_file");
    require_in_range(move.from_rank, 1, 9, "from_rank");
}

/*
{
  "責務": { "validate_preset": "写像の数値が音として有効な範囲かを検査する" },
  "処理": [
    "基準音が0から94の範囲か検査する",
    "基準の強さが1から127か検査する",
    "各加算が0から127か検査する"
  ],
  "引数": { "preset": "検査する写像の設定" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "範囲外の値が含まれる" }
}
*/
void validate_preset(const SonifierPreset& preset) {
    require_in_range(preset.base_pitch, 0, kMaxBasePitch, "base_pitch");
    require_in_range(preset.base_velocity, 1, kMaxMidiNote, "base_velocity");
    require_in_range(preset.capture_velocity_bonus, 0, kMaxMidiNote, "capture_velocity_bonus");
    require_in_range(preset.check_velocity_bonus, 0, kMaxMidiNote, "check_velocity_bonus");
    require_in_range(preset.promoted_velocity_bonus, 0, kMaxMidiNote, "promoted_velocity_bonus");
}

/*
{
  "責務": { "sonify_move": "1手を決定論的に1つの音へ変換する。同じ着手と版なら必ず同じ音になる" },
  "処理": [
    "着手と写像の設定を検査する",
    "移動先の段から3段ごとのオクターブを決める",
    "移動先の筋から5音音階の度数を決める",
    "駒の種類から音価を決める。打ちは音価を半分にする #362",
    "駒取り・王手・成りから強さを決め、1から127へ丸める",
    "先後からチャンネルを決める"
  ],
  "引数": { "move": "変換する着手", "preset": "写像の設定" },
  "戻り値": { "note": "変換された1つの音" },
  "エラー": { "std::invalid_argument": "着手または写像の設定が無効" }
}
*/
NoteEvent sonify_move(const MoveEvent& move, const SonifierPreset& preset) {
    validate_move(move);
    validate_preset(preset);

    /* 段が3つ上がるごとに1オクターブ上げる */
    const int octave = ((move.to_rank - 1) / 3) * kSemitonesPerOctave;
    /* 筋を5で割った余りを音階の度数として使う */
    const int degree = kPentatonicDegrees[static_cast<std::size_t>((move.to_file - 1) % 5)];

    NoteEvent note;
    note.pitch = preset.base_pitch + octave + degree;

    note.duration_beats = piece_duration(move.piece);
    if (move.is_drop)
        note.duration_beats *= 0.5; /* #362 仮: 打ちの音価の係数 */

    int velocity = preset.base_velocity;
    if (move.capture)
        velocity += preset.capture_velocity_bonus;
    if (move.check)
        velocity += preset.check_velocity_bonus;
    if (move.promoted)
        velocity += preset.promoted_velocity_bonus;
    note.velocity = std::clamp(velocity, 1, kMaxMidiNote);

    note.channel = move.side == Side::Black ? 0 : 1;
    note.tension_event = move.capture || move.check;
    return note;
}

/*
{
  "責務": { "MusicState": "窓の大きさとフレーズ長を指定して空の音列状態を作る" },
  "処理": ["窓とフレーズ長が1以上か検査する", "空の状態として保持する"],
  "引数": {
    "window": "直近に保持する音の最大数",
    "phrase_length": "1フレーズの音数"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "window または phrase_length が0" }
}
*/
MusicState::MusicState(const std::size_t window, const std::size_t phrase_length)
    : window_(window), phrase_length_(phrase_length) {
    if (window_ == 0 || phrase_length_ == 0)
        throw std::invalid_argument("window and phrase_length must be positive");
}

/*
{
  "責務": { "append": "音を1つ追加した新しい状態を返す。この状態は変えない" },
  "処理": [
    "直近の列の末尾へ音を追加する",
    "窓を超えた先頭の音を捨てる",
    "フレーズ内の位置を phrase_length で循環させる",
    "緊張の連続数を更新する"
  ],
  "引数": { "note": "追加する音" },
  "戻り値": { "next": "追加後の音列状態" }
}
*/
MusicState MusicState::append(const NoteEvent& note) const {
    MusicState next = *this;
    next.recent_.push_back(note);
    while (next.recent_.size() > next.window_)
        next.recent_.pop_front();
    next.total_notes_ += 1;
    next.phrase_position_ = (phrase_position_ + 1) % phrase_length_;
    next.tension_ = note.tension_event ? tension_ + 1 : 0;
    return next;
}

/*
{
  "責務": { "recent": "直近の音列を読み取り専用で返す" },
  "処理": ["内部の列への参照を返す"],
  "引数": {},
  "戻り値": { "notes": "直近の音列（古い順）" }
}
*/
const std::deque<NoteEvent>& MusicState::recent() const {
    return recent_;
}

/*
{
  "責務": { "phrase_position": "現在のフレーズ内の位置を返す" },
  "処理": ["保持している位置を返す"],
  "引数": {},
  "戻り値": { "position": "0からphrase_length-1の位置" }
}
*/
std::size_t MusicState::phrase_position() const {
    return phrase_position_;
}

/*
{
  "責務": { "tension": "駒取りまたは王手の連続数を返す" },
  "処理": ["保持している連続数を返す"],
  "引数": {},
  "戻り値": { "count": "連続した緊張イベントの数" }
}
*/
std::size_t MusicState::tension() const {
    return tension_;
}

/*
{
  "責務": { "total_notes": "これまでに追加された音の総数を返す" },
  "処理": ["保持している総数を返す"],
  "引数": {},
  "戻り値": { "count": "追加された音の総数" }
}
*/
std::size_t MusicState::total_notes() const {
    return total_notes_;
}

/*
{
  "責務": { "any": "いずれかの退化が検出されたかを返す" },
  "処理": ["2つのフラグの論理和を返す"],
  "引数": {},
  "戻り値": { "flagged": "退化が1つでもあれば true" }
}
*/
bool DegeneracyFlags::any() const {
    return constant_run || trivial_repetition;
}

/*
{
  "責務": { "RuleMusicEvaluator": "写像の設定、重み、許容跳躍を検査して評価器を作る" },
  "処理": [
    "写像の設定を検査する",
    "重みが有限で0以上、合計が0より大きいか検査する",
    "許容跳躍が0から24か検査する"
  ],
  "引数": {
    "preset": "基準音を含む写像の設定",
    "weights": "各項目の重み",
    "max_leap": "許容する最大音程（半音数）"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "設定、重み、許容跳躍のいずれかが無効" }
}
*/
RuleMusicEvaluator::RuleMusicEvaluator(SonifierPreset preset, MusicWeights weights, const int max_leap)
    : preset_(std::move(preset)), weights_(weights), max_leap_(max_leap) {
    validate_preset(preset_);
    const std::array<double, 4> values{weights_.scale, weights_.leap, weights_.repetition, weights_.cadence};
    double sum = 0.0;
    for (const double value : values) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("music weights must be finite and nonnegative");
        sum += value;
    }
    if (sum <= 0.0)
        throw std::invalid_argument("music weights must sum to more than zero");
    require_in_range(max_leap_, 0, kMaxLeapLimit, "max_leap");
}

/*
{
  "責務": { "evaluate": "音階・跳躍・反復・終止の4項目を計算し、重み付き平均を返す" },
  "処理": [
    "音が空なら音階・跳躍・反復を1、終止を0とする",
    "基準音からの音程で音階に収まる音の割合を求める",
    "隣接音の音程が max_leap 以下の割合を求める",
    "隣接音で同音が続く割合を求め、反復は1からその割合を引く",
    "末尾音が基準音と同じ音名なら終止を1とする",
    "重みで合計し、重みの合計で割る"
  ],
  "引数": { "state": "評価する音列状態" },
  "戻り値": { "score": "項目ごとの値と合計（各0から1）" }
}
*/
MusicScore RuleMusicEvaluator::evaluate(const MusicState& state) const {
    const auto& notes = state.recent();
    const std::size_t count = notes.size();
    const std::size_t pairs = count >= 2 ? count - 1 : 0;

    /* 音階に収まる音の数 */
    std::size_t in_scale = 0;
    for (const NoteEvent& note : notes) {
        const int relative = pitch_class_relative(note.pitch, preset_.base_pitch);
        if (std::find(kPentatonicDegrees.begin(), kPentatonicDegrees.end(), relative) != kPentatonicDegrees.end())
            ++in_scale;
    }

    /* 隣接音の跳躍と同音の数を一度に数える */
    std::size_t leap_ok = 0;
    std::size_t identical = 0;
    for (std::size_t i = 1; i < count; ++i) {
        const int interval = std::abs(notes[i].pitch - notes[i - 1].pitch);
        if (interval <= max_leap_)
            ++leap_ok;
        if (interval == 0)
            ++identical;
    }

    MusicScore score;
    score.scale = count == 0 ? 1.0 : static_cast<double>(in_scale) / static_cast<double>(count);
    score.leap = pairs == 0 ? 1.0 : static_cast<double>(leap_ok) / static_cast<double>(pairs);
    score.repetition = pairs == 0 ? 1.0 : 1.0 - static_cast<double>(identical) / static_cast<double>(pairs);
    score.cadence = (count > 0 && pitch_class_relative(notes.back().pitch, preset_.base_pitch) == 0) ? 1.0 : 0.0;

    const double weight_sum = weights_.scale + weights_.leap + weights_.repetition + weights_.cadence;
    score.total = (weights_.scale * score.scale + weights_.leap * score.leap + weights_.repetition * score.repetition +
                   weights_.cadence * score.cadence) /
                  weight_sum;
    return score;
}

/*
{
  "責務": { "MusicGuard": "許容値を検査してガードを作る" },
  "処理": ["max_constant_run が2以上か検査する", "max_identical_ratio が0から1か検査する"],
  "引数": {
    "max_constant_run": "同音連続の許容長",
    "max_identical_ratio": "隣接同音割合の許容上限"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "許容値が範囲外" }
}
*/
MusicGuard::MusicGuard(const std::size_t max_constant_run, const double max_identical_ratio)
    : max_constant_run_(max_constant_run), max_identical_ratio_(max_identical_ratio) {
    if (max_constant_run_ < 2)
        throw std::invalid_argument("max_constant_run must be at least 2");
    if (!std::isfinite(max_identical_ratio_) || max_identical_ratio_ < 0.0 || max_identical_ratio_ > 1.0)
        throw std::invalid_argument("max_identical_ratio must be in [0, 1]");
}

/*
{
  "責務": { "inspect": "音列の退化を検出する" },
  "処理": [
    "音が4未満なら退化なしとする",
    "最長の同音連続が許容長以上ならconstant_runを立てる",
    "隣接同音割合が許容上限を超えたらtrivial_repetitionを立てる"
  ],
  "引数": { "state": "検査する音列状態" },
  "戻り値": { "flags": "検出された退化" }
}
*/
DegeneracyFlags MusicGuard::inspect(const MusicState& state) const {
    const auto& notes = state.recent();
    DegeneracyFlags flags;
    if (notes.size() < kMinNotesForDegeneracy)
        return flags;

    std::size_t longest_run = 1;
    std::size_t run = 1;
    std::size_t identical = 0;
    for (std::size_t i = 1; i < notes.size(); ++i) {
        if (notes[i].pitch == notes[i - 1].pitch) {
            ++identical;
            ++run;
            longest_run = std::max(longest_run, run);
        } else {
            run = 1;
        }
    }

    const double ratio = static_cast<double>(identical) / static_cast<double>(notes.size() - 1);
    flags.constant_run = longest_run >= max_constant_run_;
    flags.trivial_repetition = ratio > max_identical_ratio_;
    return flags;
}

/*
{
  "責務": { "select_move": "合法手の候補から、適用後の音列評価が最も高い手を選ぶ。合法性の判定は呼び出し側が行う" },
  "処理": [
    "候補が空なら例外にする",
    "罰則の値を検査する",
    "各候補の音を作って音列へ追加する",
    "追加後の状態を評価し、退化があれば罰則を引く",
    "最も高い最終得点を選ぶ。同点は先に並んだ候補を選ぶ"
  ],
  "引数": {
    "state": "現在の音列状態",
    "candidates": "合法手の候補（呼び出し側が合法性を保証する）",
    "preset": "写像の設定",
    "evaluator": "評価器",
    "guard": "退化検出器",
    "guard_penalty": "退化が検出された候補から引く得点（0以上）"
  },
  "戻り値": { "selection": "選ばれた候補の添字と評価" },
  "エラー": { "std::invalid_argument": "候補が空、または罰則や写像の設定が無効" }
}
*/
MusicSelection select_move(const MusicState& state, const std::vector<MoveEvent>& candidates,
                           const SonifierPreset& preset, const MusicEvaluator& evaluator, const MusicGuard& guard,
                           const double guard_penalty) {
    if (candidates.empty())
        throw std::invalid_argument("candidates must not be empty");
    if (!std::isfinite(guard_penalty) || guard_penalty < 0.0)
        throw std::invalid_argument("guard_penalty must be finite and nonnegative");

    MusicSelection best;
    bool has_best = false;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const MusicState next = state.append(sonify_move(candidates[i], preset));
        const MusicScore score = evaluator.evaluate(next);
        const DegeneracyFlags flags = guard.inspect(next);
        const double final_score = score.total - (flags.any() ? guard_penalty : 0.0);
        /* 同点では先に並んだ候補を残すため、厳密な大小比較だけで更新する */
        if (!has_best || final_score > best.final_score) {
            best = MusicSelection{i, score, flags, final_score};
            has_best = true;
        }
    }
    return best;
}

} /* namespace kadoka::music */
