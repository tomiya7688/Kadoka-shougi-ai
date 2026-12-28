#include "kadoka/static_machine/static_machine_engine.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::static_machine {

namespace {

// 同点の手を並べ替える鍵。(移動元の有無, 移動元の筋, 段, 行先の筋, 段, 打つ駒, 成り) の順に比べる。
using MoveKey = std::array<int, 7>;

/*
{
  "責務": { "move_key": "指し手を同点の並べ替えに使う整数の鍵に変換する" },
  "処理": ["打つ手かどうかと移動元を並べる", "行先・打つ駒・成りを並べる"],
  "引数": { "move": "変換する指し手" },
  "戻り値": { "key": "比較に使う整数の列" },
  "副作用": "なし"
}
*/
MoveKey move_key(const shogi::Move& move) {
    const bool has_from = move.from.has_value();
    return MoveKey{
        has_from ? 1 : 0,
        has_from ? static_cast<int>(move.from->file) : 0,
        has_from ? static_cast<int>(move.from->rank) : 0,
        static_cast<int>(move.to.file),
        static_cast<int>(move.to.rank),
        static_cast<int>(move.drop_piece),
        move.promote ? 1 : 0,
    };
}

/*
{
  "責務": { "material_difference": "特徴量の盤上と持駒の駒価値から、指定の色から見た材料差を求める" },
  "処理": ["色ごとの盤上と持駒の駒価値を足す", "視点の色から相手の色を引く"],
  "引数": {
    "features": "材料を数えた特徴量（extract_features の結果）",
    "mover": "視点の色"
  },
  "戻り値": { "difference": "視点の色から見た材料差（正なら優勢）" },
  "副作用": "なし"
}
*/
int material_difference(const dynamic_machine::PositionFeatures& features, shogi::Color mover) {
    // 特徴量の添字は Color の値（黒=0, 白=1）。駒価値は #359 の piece_value の1箇所だけで定める。
    const std::size_t mover_index = static_cast<std::size_t>(mover);
    const std::size_t opponent_index = 1 - mover_index;
    const int mover_material = features.material_on_board[mover_index] + features.material_in_hand[mover_index];
    const int opponent_material =
        features.material_on_board[opponent_index] + features.material_in_hand[opponent_index];
    return mover_material - opponent_material;
}

/*
{
  "責務": { "validate_epsilon": "強さガードの epsilon が有限で0以上かを確かめる" },
  "処理": ["値がある場合だけ有限かつ0以上かを見る"],
  "引数": { "epsilon": "強さガードの許容差（空なら公式Pure）" },
  "戻り値": [],
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "負または非有限のとき" }
}
*/
void validate_epsilon(const std::optional<double>& epsilon) {
    if (!epsilon)
        return;
    if (!std::isfinite(*epsilon) || *epsilon < 0.0)
        throw std::invalid_argument("strength guard epsilon must be finite and non-negative");
}

} // namespace

/*
{
  "責務": { "is_preferred_static_move": "公式の選択順で、左の手が右の手より先かを判定する" },
  "処理": ["総量、駒配置の変化量、手の鍵の順に比べる"],
  "引数": {
    "left_signature": "左の手の変化量の内訳",
    "left": "左の手",
    "right_signature": "右の手の変化量の内訳",
    "right": "右の手"
  },
  "戻り値": { "preferred": "左の手が先なら true" },
  "副作用": "なし"
}
*/
bool is_preferred_static_move(const dynamic_machine::DynamicSignature& left_signature, const shogi::Move& left,
                              const dynamic_machine::DynamicSignature& right_signature, const shogi::Move& right) {
    if (left_signature.total != right_signature.total)
        return left_signature.total < right_signature.total;
    constexpr auto placement = static_cast<std::size_t>(dynamic_machine::DeltaComponent::PiecePlacement);
    if (left_signature.raw[placement] != right_signature.raw[placement])
        return left_signature.raw[placement] < right_signature.raw[placement];
    return move_key(left) < move_key(right);
}

/*
{
  "責務": { "count_low_delta_candidates": "StaticFootprint が閾値以下の合法手を数える" },
  "処理": ["閾値を検査する", "閾値以下の件数を数える"],
  "引数": {
    "choice": "選択結果",
    "threshold": "低遷移とみなす上限"
  },
  "戻り値": { "count": "件数" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "閾値が負または非有限のとき" }
}
*/
std::size_t count_low_delta_candidates(const StaticChoice& choice, const double threshold) {
    if (!std::isfinite(threshold) || threshold < 0.0)
        throw std::invalid_argument("low delta threshold must be finite and non-negative");
    return static_cast<std::size_t>(std::count_if(choice.footprints.begin(), choice.footprints.end(),
                                                  [threshold](const double value) { return value <= threshold; }));
}

/*
{
  "責務": { "is_reversible_move": "次の1手で着手前の盤面と持駒へ戻せるかを判定する" },
  "処理": ["打つ手・成る手・取る手・王手回避を除く", "着手後の盤面で手番を戻し、逆向きの擬似合法手を探す"],
  "引数": {
    "position": "着手前の局面",
    "move": "合法手"
  },
  "戻り値": { "reversible": "戻せるなら true" },
  "副作用": "なし"
}
*/
bool is_reversible_move(const shogi::Position& position, const shogi::Move& move) {
    const shogi::Color mover = position.side_to_move();
    // 戻した後の局面は着手前と同じになるため、着手前の王手は戻す手の王手放置を意味する。
    if (!move.from || move.promote || !position.at(move.to).empty() || shogi::is_in_check(position, mover))
        return false;

    // SFEN の手番欄（最初の空白の次の1文字）を書き換え、相手が何もしなかった局面を作る。
    std::string sfen = position.after_move(move).to_sfen();
    sfen.at(sfen.find(' ') + 1) = mover == shogi::Color::Black ? 'b' : 'w';
    const shogi::Position passed = shogi::Position::from_sfen(sfen);

    const auto replies = shogi::generate_pseudo_legal_moves(passed);
    return std::any_of(replies.begin(), replies.end(), [&move](const shogi::Move& back) {
        return back.from && !back.promote && back.from->file == move.to.file && back.from->rank == move.to.rank &&
               back.to.file == move.from->file && back.to.rank == move.from->rank;
    });
}

/*
{
  "責務": { "opponent_reply_delta": "相手の全合法応手の BoardDelta を集計する" },
  "処理": ["手を適用する", "各応手の変化量を求める", "平均・最小・最大をまとめる"],
  "引数": {
    "position": "着手前の局面",
    "move": "合法手",
    "evaluator": "BoardDelta の評価器"
  },
  "戻り値": { "summary": "集計結果（応手が無ければすべて0）" },
  "副作用": "なし"
}
*/
OpponentReplySummary opponent_reply_delta(const shogi::Position& position, const shogi::Move& move,
                                          const dynamic_machine::BoardDeltaEvaluator& evaluator) {
    const shogi::Position after = position.after_move(move);
    const dynamic_machine::PositionFeatures after_features = dynamic_machine::extract_features(after);

    OpponentReplySummary summary;
    double sum = 0.0;
    for (const auto& reply : shogi::generate_legal_moves(after)) {
        const double total =
            evaluator.evaluate(after_features, dynamic_machine::extract_features(after.after_move(reply))).total;
        summary.minimum = summary.replies == 0 ? total : std::min(summary.minimum, total);
        summary.maximum = std::max(summary.maximum, total);
        sum += total;
        ++summary.replies;
    }
    if (summary.replies != 0)
        summary.mean = sum / static_cast<double>(summary.replies);
    return summary;
}

/*
{
  "責務": { "StaticMachine": "設定を検証してスタティックマシンを作る" },
  "処理": ["強さガードの epsilon が有限で0以上かを確かめる", "設定を保存する"],
  "引数": { "options": "設定（既定は公式Pure）" },
  "戻り値": [],
  "副作用": "設定を保存する",
  "エラー": { "std::invalid_argument": "epsilon が負または非有限のとき" }
}
*/
StaticMachine::StaticMachine(StaticMachineOptions options) : options_(std::move(options)) {
    validate_epsilon(options_.strength_guard_epsilon);
}

/*
{
  "責務": { "name": "公式Pureまたは強さガード変種の識別名を返す" },
  "処理": ["強さガードの有無で識別名を選ぶ"],
  "引数": {},
  "戻り値": { "name": "設定に応じた識別名" },
  "副作用": "なし"
}
*/
std::string StaticMachine::name() const {
    return std::string(options_.strength_guard_epsilon ? kStrengthGuardName : kPureName);
}

/*
{
  "責務": { "choose": "局面から1手を選び、その根拠（内訳・候補数・ガード通過数）を返す" },
  "処理": ["合法手を生成する", "合法手が無ければ例外にする", "choose_among で手を選ぶ"],
  "引数": { "position": "手を選ぶ局面" },
  "戻り値": { "choice": "選んだ手と根拠" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "合法手が無いとき" }
}
*/
StaticChoice StaticMachine::choose(const shogi::Position& position) const {
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        throw std::invalid_argument("StaticMachine requires at least one legal move");
    return choose_among(position, moves);
}

/*
{
  "責務": { "choose_among": "渡された合法手の一覧から BoardDelta が最小の手を選び、その根拠を返す" },
  "処理": [
    "前局面の特徴量を1回だけ作る",
    "各手の着手後の特徴量・BoardDelta・材料差を求める",
    "強さガードがあれば最良材料差から epsilon 以内の手に絞る",
    "BoardDelta 最小の手を選ぶ（同点は is_preferred_static_move の順）"
  ],
  "引数": {
    "position": "手を選ぶ局面",
    "moves": "position の合法手の一覧（空でないこと）"
  },
  "戻り値": { "choice": "選んだ手と根拠" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "moves が空のとき" }
}
*/
StaticChoice StaticMachine::choose_among(const shogi::Position& position, const std::vector<shogi::Move>& moves) const {
    if (moves.empty())
        throw std::invalid_argument("StaticMachine requires at least one legal move");

    // 特徴量は手ごとに同じ前局面を使い、着手後の局面だけを作り直す。
    const shogi::Color mover = position.side_to_move();
    const dynamic_machine::PositionFeatures before = dynamic_machine::extract_features(position);

    struct Candidate {
        shogi::Move move{};
        dynamic_machine::DynamicSignature signature{};
        int material{0};
    };
    std::vector<Candidate> scored;
    scored.reserve(moves.size());
    for (const auto& move : moves) {
        const shogi::Position after = position.after_move(move);
        // 着手後の特徴量は1回だけ作り、変化量と材料差の両方に使う。
        const dynamic_machine::PositionFeatures after_features = dynamic_machine::extract_features(after);
        scored.push_back(Candidate{move, options_.evaluator.evaluate(before, after_features),
                                   material_difference(after_features, mover)});
    }

    // 強さガード変種は、最良の材料差から epsilon 以内の手だけを候補にする。
    int best_material = scored.front().material;
    for (const auto& candidate : scored) {
        if (candidate.material > best_material)
            best_material = candidate.material;
    }
    std::vector<const Candidate*> pool;
    pool.reserve(scored.size());
    for (const auto& candidate : scored) {
        const bool passes = !options_.strength_guard_epsilon ||
                            static_cast<double>(candidate.material) >=
                                static_cast<double>(best_material) - *options_.strength_guard_epsilon;
        if (passes)
            pool.push_back(&candidate);
    }

    // 総量、駒配置の変化量、手の鍵の順で最小の手を選び、順序に依らず決まるようにする。
    const Candidate* chosen = pool.front();
    for (const Candidate* candidate : pool) {
        if (is_preferred_static_move(candidate->signature, candidate->move, chosen->signature, chosen->move))
            chosen = candidate;
    }

    StaticChoice choice;
    choice.move = chosen->move;
    choice.signature = chosen->signature;
    choice.material_after = chosen->material;
    choice.candidates = moves.size();
    choice.guarded = pool.size();
    choice.footprints.reserve(scored.size());
    for (const auto& candidate : scored)
        choice.footprints.push_back(candidate.signature.total);
    return choice;
}

/*
{
  "責務": { "search": "局面から1手を選び、Engine の結果として返す（合法手が無い局面も例外にしない）" },
  "処理": [
    "合法手が無ければ最善手を空にし、投了（EngineAction::Resign）として返す",
    "合法手は1回だけ生成し、choose_among で手を選ぶ",
    "手・材料差のcp換算（探索の評価値ではない）・評価した局面数を結果に詰める"
  ],
  "引数": {
    "position": "探索する局面",
    "limits": "探索制限（1手先読みでは参照しない）"
  },
  "戻り値": { "result": "選んだ手と内訳の要約（合法手が無いときは空の手と投了）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "送出しない" }
}
*/
shogi::SearchResult StaticMachine::search(const shogi::Position& position, const shogi::SearchLimits&) {
    shogi::SearchResult result;

    // 合法手が無い局面は例外にせず、最善手を空にして投了として返す。
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.nodes = 0;
        result.depth = 0;
        result.info = name() + " no_legal_moves";
        return result;
    }

    // 合法手は上で1回だけ生成したものを choose_among に渡し、二重生成を避ける。
    const StaticChoice choice = choose_among(position, moves);

    // 盤面変化量は評価値ではないため、score_cp には着手後の材料差（1駒価値=100cp）を入れる。
    // nodes は着手後の局面を評価した数（候補数と同じ）。根の特徴量は数えない。
    result.best_move = choice.move;
    result.score_cp = static_cast<std::int32_t>(choice.material_after * 100);
    result.nodes = choice.candidates;
    result.depth = 1;
    result.info = name() + " total=" + std::to_string(choice.signature.total) +
                  " candidates=" + std::to_string(choice.candidates) + " guarded=" + std::to_string(choice.guarded);
    return result;
}

} // namespace kadoka::static_machine
