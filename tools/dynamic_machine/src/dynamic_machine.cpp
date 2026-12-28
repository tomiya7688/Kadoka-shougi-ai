#include "kadoka/dynamic_machine/dynamic_machine.hpp"

#include "kadoka/movegen.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::dynamic_machine {
namespace {

// 同点の手を並べ替える鍵。(移動元の有無, 移動元の筋, 段, 行先の筋, 段, 打つ駒, 成り) の順に比べる。
using MoveKey = std::array<int, 7>;

/*
{
  "責務": { "move_key": "指し手を同点の並べ替えに使う整数の鍵に変換する" },
  "処理": ["打つ手かどうかと移動元を並べる", "行先・打つ駒・成りを並べる"],
  "引数": { "move": "変換する指し手" },
  "戻り値": { "key": "比較に使う整数の列" }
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
  "戻り値": { "difference": "視点の色から見た材料差（正なら優勢）" }
}
*/
int material_difference(const PositionFeatures& features, shogi::Color mover) {
    // 特徴量の添字は Color の値（黒=0, 白=1）。駒価値は piece_value の1箇所だけで定める。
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
  "引数": { "epsilon": "強さガードの許容差（空なら Pure）" },
  "エラー": { "std::invalid_argument": "負または非有限のとき" }
}
*/
void validate_epsilon(const std::optional<double>& epsilon) {
    if (!epsilon)
        return;
    if (!std::isfinite(*epsilon) || *epsilon < 0.0)
        throw std::invalid_argument("strength guard epsilon must be finite and non-negative");
}

/*
{
  "責務": { "reply_deltas": "着手後の局面から、応手側も BoardDelta 最大の手を指すと仮定した変化量の列を作る（#359）" },
  "処理": [
    "合法手が無ければそこで打ち切る",
    "各合法手の変化量を計算し、最大の手（同点は手の鍵が小さい方）を1手進める",
    "指定の手数まで繰り返す"
  ],
  "引数": {
    "position": "着手後の局面",
    "features": "position の特徴量",
    "plies": "読む応手の手数（0以上）",
    "evaluator": "BoardDelta の評価器",
    "evaluated": "計算した局面数を加算する先"
  },
  "戻り値": { "replies": "応手ごとの BoardDelta（先頭が最初の応手）" }
}
*/
std::vector<double> reply_deltas(shogi::Position position, PositionFeatures features, int plies,
                                 const BoardDeltaEvaluator& evaluator, std::size_t& evaluated) {
    std::vector<double> replies;
    for (int ply = 0; ply < plies; ++ply) {
        const auto moves = shogi::generate_legal_moves(position);
        if (moves.empty())
            break;
        std::optional<shogi::Move> best_move;
        double best_total = 0.0;
        shogi::Position best_position = position;
        PositionFeatures best_features;
        for (const auto& move : moves) {
            shogi::Position next = position.after_move(move);
            PositionFeatures next_features = extract_features(next);
            const double total = evaluator.evaluate(features, next_features).total;
            ++evaluated;
            if (!best_move || total > best_total || (total == best_total && move_key(move) < move_key(*best_move))) {
                best_move = move;
                best_total = total;
                best_position = std::move(next);
                best_features = std::move(next_features);
            }
        }
        replies.push_back(best_total);
        position = std::move(best_position);
        features = std::move(best_features);
    }
    return replies;
}

} // namespace

/*
{
  "責務": { "reference_options": "Pure/Reference の識別名に対応する設定を作る" },
  "処理": ["識別名ごとに有効にする成分と読み手数を決める"],
  "引数": { "name": "kReferenceNames の識別名" },
  "戻り値": { "options": "識別名に対応する設定" },
  "エラー": { "std::invalid_argument": "未知の名前、または未実装の潜在距離のとき（#359）" }
}
*/
DynamicMachineOptions reference_options(std::string_view name) {
    std::array<double, kDeltaComponentCount> weights{};
    const auto enable = [&weights](DeltaComponent component) { weights[static_cast<std::size_t>(component)] = 1.0; };
    DynamicMachineOptions options;
    if (name == kPureName || name == kPureDynamicCascadeName) {
        weights = BoardDeltaEvaluator::default_weights();
        options.identity = name == kPureName ? kPureName : kPureDynamicCascadeName;
        options.cascade_depth = name == kPureName ? 1 : kDefaultCascadeDepth;
    } else if (name == kPureBoardStateDeltaName) {
        enable(DeltaComponent::PiecePlacement);
        enable(DeltaComponent::Material);
        enable(DeltaComponent::Promotion);
        options.identity = kPureBoardStateDeltaName;
    } else if (name == kPureControlMapDeltaName) {
        enable(DeltaComponent::Control);
        options.identity = kPureControlMapDeltaName;
    } else if (name == kPureContactGraphDeltaName) {
        enable(DeltaComponent::Contact);
        options.identity = kPureContactGraphDeltaName;
    } else {
        throw std::invalid_argument("unsupported dynamic machine reference name: " + std::string(name));
    }
    options.evaluator = BoardDeltaEvaluator(weights);
    return options;
}

/*
{
  "責務": { "DynamicMachine": "設定を検証して公式AIを作る" },
  "処理": ["epsilon・識別名・読み手数・割引率の組み合わせを確かめる", "設定を保存する"],
  "引数": { "options": "設定（既定は公式Pure）" },
  "エラー": { "std::invalid_argument": "設定の値か組み合わせが不正なとき" }
}
*/
DynamicMachine::DynamicMachine(DynamicMachineOptions options) : options_(std::move(options)) {
    validate_epsilon(options_.strength_guard_epsilon);

    // 識別名は別の挙動に流用しないよう、実装がある名前と手数の組だけを受け付ける。
    const std::string_view identity = options_.identity;
    const bool cascade = identity == kPureDynamicCascadeName;
    if (identity != kPureName && !cascade && identity != kPureBoardStateDeltaName &&
        identity != kPureControlMapDeltaName && identity != kPureContactGraphDeltaName)
        throw std::invalid_argument("unsupported dynamic machine identity");
    if (cascade ? options_.cascade_depth < 2 : options_.cascade_depth != 1)
        throw std::invalid_argument("cascade depth does not match the dynamic machine identity");
    if (!std::isfinite(options_.cascade_gamma) || options_.cascade_gamma < 0.0 || options_.cascade_gamma > 1.0)
        throw std::invalid_argument("cascade gamma must be within [0, 1]");
    if (options_.strength_guard_epsilon && identity != kPureName)
        throw std::invalid_argument("strength guard is only defined for the official position identity");
    if (options_.guard_evaluator && !options_.strength_guard_epsilon)
        throw std::invalid_argument("guard evaluator requires strength guard epsilon");
}

std::string DynamicMachine::name() const {
    return std::string(options_.strength_guard_epsilon ? kStrengthGuardName : options_.identity);
}

/*
{
  "責務": { "choose": "局面から1手を選び、その根拠（内訳・候補数・ガード通過数）を返す" },
  "処理": ["合法手を生成する", "合法手が無ければ例外にする", "choose_among で手を選ぶ"],
  "引数": { "position": "手を選ぶ局面" },
  "戻り値": { "choice": "選んだ手と根拠" },
  "エラー": { "std::invalid_argument": "合法手が無いとき" }
}
*/
DynamicChoice DynamicMachine::choose(const shogi::Position& position) const {
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        throw std::invalid_argument("DynamicMachine requires at least one legal move");
    return choose_among(position, moves);
}

/*
{
  "責務": { "choose_among": "渡された合法手の一覧から1手を選び、その根拠を返す（合法手の生成を呼び出し側が1回だけ行えるようにする）" },
  "処理": [
    "各手の着手後局面の BoardDelta と材料差を求める",
    "多手先読みでは応手の変化量の割引和を順位の値にする",
    "強さガードがあれば最良の Eval（未指定なら材料差）から epsilon 以内の手に絞る",
    "順位の値が最大の手を選ぶ（同点は手の鍵が小さい方）"
  ],
  "引数": {
    "position": "手を選ぶ局面",
    "moves": "position の合法手の一覧（空でないこと）"
  },
  "戻り値": { "choice": "選んだ手と根拠" },
  "エラー": {
    "std::invalid_argument": "moves が空のとき",
    "std::runtime_error": "ガードの評価器が非有限値を返したとき"
  }
}
*/
DynamicChoice DynamicMachine::choose_among(const shogi::Position& position,
                                           const std::vector<shogi::Move>& moves) const {
    if (moves.empty())
        throw std::invalid_argument("DynamicMachine requires at least one legal move");

    // 特徴量は手ごとに同じ前局面を使い、着手後の局面だけを作り直す。
    const shogi::Color mover = position.side_to_move();
    const PositionFeatures before = extract_features(position);

    struct Candidate {
        shogi::Move move{};
        DynamicSignature signature{};
        int material{0};
        double score{0.0};
        double guard{0.0};
    };
    std::vector<Candidate> scored;
    scored.reserve(moves.size());
    std::size_t evaluated = 0;
    for (const auto& move : moves) {
        const shogi::Position after = position.after_move(move);
        // 着手後の特徴量は1回だけ作り、変化量と材料差の両方に使う。
        const PositionFeatures after_features = extract_features(after);
        const DynamicSignature signature = options_.evaluator.evaluate(before, after_features);
        ++evaluated;
        const int material = material_difference(after_features, mover);

        double score = signature.total;
        if (options_.cascade_depth > 1) {
            const auto replies =
                reply_deltas(after, after_features, options_.cascade_depth - 1, options_.evaluator, evaluated);
            score = dynamic_cascade(signature.total, replies, options_.cascade_gamma);
        }

        double guard = static_cast<double>(material);
        if (options_.guard_evaluator) {
            guard = options_.guard_evaluator(after, mover);
            if (!std::isfinite(guard))
                throw std::runtime_error("guard evaluator must return a finite score");
        }
        scored.push_back(Candidate{move, signature, material, score, guard});
    }

    // 強さガード変種は、最良の Eval から epsilon 以内の手だけを候補にする。
    double best_guard = scored.front().guard;
    for (const auto& candidate : scored) {
        if (candidate.guard > best_guard)
            best_guard = candidate.guard;
    }
    std::vector<const Candidate*> pool;
    pool.reserve(scored.size());
    for (const auto& candidate : scored) {
        const bool passes =
            !options_.strength_guard_epsilon || candidate.guard >= best_guard - *options_.strength_guard_epsilon;
        if (passes)
            pool.push_back(&candidate);
    }

    // 順位の値（BoardDelta か割引和）が最大の手を選ぶ。同点は手の鍵が小さい方を選び、順序に依らず決まるようにする。
    const Candidate* chosen = pool.front();
    for (const Candidate* candidate : pool) {
        const bool better = candidate->score > chosen->score;
        const bool tie = candidate->score == chosen->score;
        if (better || (tie && move_key(candidate->move) < move_key(chosen->move)))
            chosen = candidate;
    }

    DynamicChoice choice;
    choice.move = chosen->move;
    choice.signature = chosen->signature;
    choice.material_after = chosen->material;
    choice.cascade_score = chosen->score;
    choice.evaluated = evaluated;
    choice.candidates = moves.size();
    choice.guarded = pool.size();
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
    "limits": "探索制限（参照しない）"
  },
  "戻り値": { "result": "選んだ手と内訳の要約" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "送出しない" }
}
*/
shogi::SearchResult DynamicMachine::search(const shogi::Position& position, const shogi::SearchLimits&) {
    shogi::SearchResult result;

    // 合法手が無い局面は例外にせず、AlphaBeta と同じく最善手を空にして返す。USI では投了（resign）になる。
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.nodes = 0;
        result.depth = 0;
        result.info = name() + " no_legal_moves";
        return result;
    }

    // 合法手は上で1回だけ生成したものを choose_among に渡し、二重生成を避ける。
    const DynamicChoice choice = choose_among(position, moves);

    // 盤面変化量は評価値ではないため、score_cp には着手後の材料差（1駒価値=100cp）を入れる。
    // nodes は変化量を計算した着手後局面の数（1手先読みでは候補数と同じ）。根の特徴量は数えない。
    result.best_move = choice.move;
    result.score_cp = static_cast<std::int32_t>(choice.material_after * 100);
    result.nodes = choice.evaluated;
    result.depth = options_.cascade_depth;
    result.info = name() + " total=" + std::to_string(choice.signature.total) +
                  " candidates=" + std::to_string(choice.candidates) + " guarded=" + std::to_string(choice.guarded);
    return result;
}

} // namespace kadoka::dynamic_machine
