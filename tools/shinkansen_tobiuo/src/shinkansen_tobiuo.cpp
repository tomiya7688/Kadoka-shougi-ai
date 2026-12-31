#include "kadoka/tobiuo/shinkansen_tobiuo.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::tobiuo {

namespace {

// 詰みの評価値（Core の評価関数と同じ基準点）
constexpr int kMate = alpha_beta::kMateScore;

// 評価差の上限。次善手が無い時や差が極端に大きい時に使う（#327 仮）
constexpr int kGapCapCp = 1000; // #327 仮

// 時間上限を確認する間隔（葉評価の数）。時刻の取得を毎回は行わない
constexpr std::uint64_t kClockCheckInterval = 256;

/*
{
  "責務": { "Budget": "1回の探索で使う葉評価の数と時間の上限を保持する" },
  "フィールド": {
    "limit": "葉評価の数の上限",
    "used": "使った葉評価の数",
    "deadline": "時間上限の時刻（空なら時間制限なし）",
    "exhausted": "上限に達したか"
  }
}
*/
struct Budget {
    std::uint64_t limit = 0;
    std::uint64_t used = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;

    // {
    //   責務: [spend: 葉評価を1つ行う権利を得る],
    //   処理: [1: 既に上限なら false] [2: 上限に達していれば打ち切って false] [3: 使用数を増やす] [4: 一定間隔で時刻を見て上限超過なら false]
    //   戻り値: [ok: 評価してよければ true],
    //   副作用: [used と exhausted を書き換える],
    //   エラー: [なし]
    // }
    bool spend() {
        if (exhausted) {
            return false;
        }
        if (used >= limit) {
            exhausted = true;
            return false;
        }
        ++used;
        if (deadline && used % kClockCheckInterval == 0 && std::chrono::steady_clock::now() >= *deadline) {
            exhausted = true;
            return false;
        }
        return true;
    }
};

/*
{
  "責務": { "ProbeResult": "根手1つを先読みした結果（相手の応手ごとの値と、予想の応手の情報）を保持する" },
  "フィールド": {
    "complete": "予算内に最後まで読み切ったか",
    "value": "根手の値（相手の応手を最悪とした3手先の値。手番側の視点）",
    "features": "次の自分の手番の候補集合の特徴量",
    "reply_values": "相手の応手ごとの値（手番側の視点）",
    "principal_key": "予想した相手の応手の後の局面の SFEN",
    "principal_own": "予想した相手の応手の後に自分が指す手（無ければ空）",
    "principal_width": "予想した相手の応手の後の候補幅",
    "principal_position": "予想した相手の応手の後の局面（数手先の費用の予測に使う）"
  }
}
*/
struct ProbeResult {
    bool complete = false;
    int value = 0;
    SelfComplexityFeatures features{};
    std::vector<int> reply_values{};
    std::string principal_key{};
    std::optional<shogi::Move> principal_own{};
    std::size_t principal_width = 0;
    std::optional<shogi::Position> principal_position{};
};

// {
//   責務: [same_move: 2つの指し手が移動元・移動先・打つ駒・成りの全てで一致するかを調べる],
//   引数: [lhs: 比較する一方の指し手] [rhs: 比較するもう一方の指し手],
//   戻り値: [全て一致すれば true],
//   処理: [1: 移動元の有無と値を比べる] [2: 移動先・打つ駒・成りを比べる]
// }
bool same_move(const shogi::Move& lhs, const shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [contains_move: 指し手が合法手の一覧に含まれるかを調べる],
//   引数: [legal: 合法手の一覧] [move: 調べる指し手],
//   戻り値: [含まれれば true],
//   処理: [1: 一覧を先頭から same_move で比べる]
// }
bool contains_move(const std::vector<shogi::Move>& legal, const shogi::Move& move) {
    return std::any_of(legal.begin(), legal.end(),
                       [&move](const shogi::Move& candidate) { return same_move(candidate, move); });
}

// {
//   責務: [count_within: 値の一覧で、最良から許容幅以内にある値の数を数える],
//   引数: [values: 評価値の一覧] [best: 最良の値] [tolerance: 許容幅],
//   戻り値: [count: best - tolerance 以上の値の数],
//   処理: [1: 一覧を走査して数える]
// }
std::size_t count_within(const std::vector<int>& values, int best, int tolerance) {
    std::size_t count = 0;
    for (const int value : values) {
        if (value >= best - tolerance) {
            ++count;
        }
    }
    return count;
}

// {
//   責務: [best_gap: 評価値の一覧の最良と次善の差を、上限付きで返す],
//   引数: [values: 評価値の一覧（空でないこと）],
//   戻り値: [gap: 最良 - 次善。次善が無い時は上限],
//   処理: [1: 一覧が1件以下なら上限を返す] [2: 降順に並べて先頭2件の差を上限で丸める]
// }
int best_gap(const std::vector<int>& values) {
    if (values.size() < 2) {
        return kGapCapCp;
    }
    std::vector<int> sorted = values;
    std::sort(sorted.begin(), sorted.end(), std::greater<int>());
    return std::min(sorted[0] - sorted[1], kGapCapCp);
}

// {
//   責務: [own_values: 局面で手番側が指せる各手の、相手番の評価を手番側の視点にした値の一覧を作る],
//   引数: [position: 手番側が指す局面] [evaluator: 評価関数] [budget: 葉評価の予算] [moves: 手番側の合法手],
//   戻り値: [values: 合法手ごとの値。予算切れの時は、そこまでに作れた値],
//   副作用: [budget.used と budget.exhausted を書き換える],
//   処理: [1: 各手の後の局面を評価関数で見る] [2: 予算が切れたら残りを捨てる]
// }
std::vector<int> own_values(const shogi::Position& position, const alpha_beta::Evaluator& evaluator,
                            const std::vector<shogi::Move>& moves, Budget& budget) {
    std::vector<int> values;
    values.reserve(moves.size());
    for (const shogi::Move& move : moves) {
        if (!budget.spend()) {
            break;
        }
        values.push_back(-evaluator.evaluate(position.after_move(move)));
    }
    return values;
}

// {
//   責務: [root_width: 現局面の自分の候補幅（最良から許容幅以内の手の数）を求める],
//   引数: [position: 手番側が指す局面] [evaluator: 評価関数] [width_tolerance: 許容幅] [budget: 葉評価の予算],
//   戻り値: [width: 候補幅。合法手が無ければ 0],
//   副作用: [budget を書き換える],
//   処理: [1: 合法手ごとに値を求める] [2: 最良から許容幅以内の数を数える]
// }
std::size_t root_width(const shogi::Position& position, const alpha_beta::Evaluator& evaluator, int width_tolerance,
                       Budget& budget) {
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return 0;
    }
    const std::vector<int> values = own_values(position, evaluator, moves, budget);
    if (values.empty()) {
        return 0;
    }
    const int best = *std::max_element(values.begin(), values.end());
    return count_within(values, best, width_tolerance);
}

// {
//   責務: [probe_root_move: 根手を3手先（根手・相手の応手・自分の手）まで読み、値と次の自分の手番の候補集合の特徴量を求める],
//   処理: [
//     "根手の後の相手の合法手を列挙する。無ければ相手は指せないので最善",
//     "相手の応手ごとに自分の合法手の値を求め、その最良を応手の値にする。自分の手が無ければ詰み",
//     "応手ごとの候補幅・合法手数・候補差を平均し、根手の値は応手の値の最小（相手の最善）とする",
//     "予算が切れたら complete を false にして返す"
//   ],
//   引数: [root: 探索する局面（変更しない）] [move: 根手] [evaluator: 評価関数] [width_tolerance: 候補幅の許容幅] [budget: 葉評価の予算],
//   戻り値: [probe: 根手の先読み結果],
//   副作用: [budget を書き換える],
//   エラー: [なし（予算切れは complete = false で表す）]
// }
ProbeResult probe_root_move(const shogi::Position& root, const shogi::Move& move,
                            const alpha_beta::Evaluator& evaluator, int width_tolerance, Budget& budget) {
    ProbeResult out;
    const shogi::Position child = root.after_move(move);
    const auto replies = shogi::generate_legal_moves(child);
    if (replies.empty()) {
        out.complete = true;
        out.value = kMate;
        out.features.value = kMate;
        return out;
    }

    double sum_width = 0.0;
    double sum_branch = 0.0;
    double sum_gap = 0.0;
    bool has_value = false;
    for (const shogi::Move& reply : replies) {
        const shogi::Position grand = child.after_move(reply);
        const auto own = shogi::generate_legal_moves(grand);
        int reply_value = -kMate;
        std::size_t width = 0;
        std::optional<shogi::Move> own_best{};
        if (!own.empty()) {
            // 自分の各手の値（相手番の評価を符号反転）を予算内で求める
            std::vector<int> values;
            values.reserve(own.size());
            for (const shogi::Move& next : own) {
                if (!budget.spend()) {
                    return out;
                }
                values.push_back(-evaluator.evaluate(grand.after_move(next)));
            }
            std::size_t best_index = 0;
            for (std::size_t i = 1; i < values.size(); ++i) {
                if (values[i] > values[best_index]) {
                    best_index = i;
                }
            }
            reply_value = values[best_index];
            own_best = own[best_index];
            width = count_within(values, reply_value, width_tolerance);
            sum_gap += best_gap(values);
        }
        sum_width += static_cast<double>(width);
        sum_branch += static_cast<double>(own.size());
        out.reply_values.push_back(reply_value);

        // 相手が最も嫌がる応手を、予想した相手の応手とする
        if (!has_value || reply_value < out.value) {
            has_value = true;
            out.value = reply_value;
            out.principal_key = grand.to_sfen();
            out.principal_own = own_best;
            out.principal_width = width;
            out.principal_position = grand;
        }
    }

    const auto count = static_cast<double>(replies.size());
    out.complete = true;
    out.features.value = out.value;
    out.features.expected_width = sum_width / count;
    out.features.expected_branch = sum_branch / count;
    out.features.expected_gap = sum_gap / count;
    out.features.replies = replies.size();
    return out;
}

// {
//   責務: [refined_value: 根手を4手先（根手・相手・自分・相手の応手）まで読み直した値を求める（臨界局面の深読み）],
//   処理: [
//     "相手の各応手について、自分の各手の後に相手が指す全ての手を見て、相手の最善を取る",
//     "自分の各手は、相手の応手後の最良を取る。相手の応手は最悪を取る",
//     "予算が切れたら、読み切れていないので空を返す"
//   ],
//   引数: [root: 探索する局面] [move: 根手] [evaluator: 評価関数] [budget: 葉評価の予算],
//   戻り値: [value: 根手の深読みの値（手番側の視点）。予算切れなら空],
//   副作用: [budget を書き換える],
//   エラー: [なし]
// }
std::optional<int> refined_value(const shogi::Position& root, const shogi::Move& move,
                                 const alpha_beta::Evaluator& evaluator, Budget& budget) {
    const shogi::Position child = root.after_move(move);
    const auto replies = shogi::generate_legal_moves(child);
    if (replies.empty()) {
        return kMate;
    }
    int worst = kMate + 1;
    for (const shogi::Move& reply : replies) {
        const shogi::Position grand = child.after_move(reply);
        const auto own = shogi::generate_legal_moves(grand);
        int reply_value = -kMate;
        for (const shogi::Move& next : own) {
            const shogi::Position after_own = grand.after_move(next);
            const auto opp = shogi::generate_legal_moves(after_own);
            int own_value = kMate;
            if (!opp.empty()) {
                // 相手の最善（我々にとって最も悪い）応手で4手目の局面を評価する
                int worst_leaf = kMate + 1;
                for (const shogi::Move& last : opp) {
                    if (!budget.spend()) {
                        return std::nullopt;
                    }
                    worst_leaf = std::min(worst_leaf, evaluator.evaluate(after_own.after_move(last)));
                }
                own_value = worst_leaf;
            }
            reply_value = std::max(reply_value, own_value);
        }
        worst = std::min(worst, reply_value);
    }
    return worst;
}

// {
//   責務: [make_info: 探索の結果を人間向けの1行の説明にする],
//   引数: [variant: 版] [stop: 停止理由] [nodes: 使った葉評価の数] [balance: ComputeBank の残高] [gap: 最良と次善の差] [alarms: 戦術警報の数] [candidates: 先読みできた根手の数],
//   戻り値: [info: 1行の説明],
//   処理: [1: 版・停止理由・数値を連結する]
// }
std::string make_info(TobiuoVariant variant, const std::string& stop, std::uint64_t nodes, std::uint64_t balance,
                      int gap, std::size_t alarms, std::size_t candidates) {
    std::string name = "official";
    if (variant != TobiuoVariant::Official) {
        name = "pure";
    }
    return std::string("shinkansen_tobiuo ") + name + " stop=" + stop + " nodes=" + std::to_string(nodes) +
           " bank=" + std::to_string(balance) + " gap=" + std::to_string(gap) + " alarms=" + std::to_string(alarms) +
           " candidates=" + std::to_string(candidates);
}

// {
//   責務: [variant_id: 版に対応する Registry ID を返す],
//   引数: [variant: 版],
//   戻り値: [id: Registry ID],
//   処理: [1: 版ごとの固定 ID を返す]
// }
std::string_view variant_id(TobiuoVariant variant) {
    switch (variant) {
    case TobiuoVariant::Official:
        return kShinkansenTobiuoId;
    case TobiuoVariant::PureSelfComplexityMinimizer:
        return kPureSelfComplexityMinimizerId;
    case TobiuoVariant::PureDecisionCompressionSelector:
        return kPureDecisionCompressionSelectorId;
    case TobiuoVariant::PureComputeConservingSearch:
        return kPureComputeConservingSearchId;
    }
    return kShinkansenTobiuoId;
}

// {
//   責務: [future_cost: 根手の予想の進行に沿って、数手番先までの自分の費用を割引して合計する（Future Compute Cost）],
//   処理: [
//     "1 手番先は根手の特徴量から予測する",
//     "予想した局面と自分の手から次の手番を先読みし、horizon まで繰り返す。詰みで手番が無ければ打ち切る",
//     "予算が切れたら空を返す"
//   ],
//   引数: [first: 根手の先読み結果] [config: 設定] [evaluator: 評価関数] [budget: 葉評価の予算],
//   戻り値: [cost: 割引した合計。予算切れなら空],
//   副作用: [budget を書き換える],
//   エラー: [なし]
// }
std::optional<double> future_cost(const ProbeResult& first, const TobiuoConfig& config,
                                  const alpha_beta::Evaluator& evaluator, Budget& budget) {
    std::vector<double> costs{predict_self_complexity(first.features, config, TobiuoVariant::Official)};
    ProbeResult current = first;
    for (std::size_t turn = 1; turn < config.future_horizon && current.principal_position && current.principal_own;
         ++turn) {
        ProbeResult next = probe_root_move(*current.principal_position, *current.principal_own, evaluator,
                                           config.width_tolerance_cp, budget);
        if (!next.complete) {
            return std::nullopt;
        }
        costs.push_back(
            next.features.replies == 0 ? 0.0 : predict_self_complexity(next.features, config, TobiuoVariant::Official));
        current = std::move(next);
    }
    return discounted_future_cost(costs, config.future_discount);
}

} // namespace

// {
//   責務: [discounted_future_cost: 手番ごとの費用を割引して合計する],
//   処理: [1: 先頭から割引の重みを掛けて足す],
//   引数: [costs: 近い順の費用] [discount: 割引率],
//   戻り値: [cost: 割引した合計],
//   副作用: [なし],
//   エラー: [なし]
// }
double discounted_future_cost(const std::vector<double>& costs, double discount) {
    double total = 0.0;
    double weight = 1.0;
    for (const double cost : costs) {
        total += weight * cost;
        weight *= discount;
    }
    return total;
}

// {
//   責務: [predict_self_complexity: 候補の特徴量から、自分の将来の意思決定コストを予測する（小さいほど単純）],
//   処理: [1: 版ごとの式で値を求める] [2: 公式は重みと割引率の線形式、Pure は固定の proxy],
//   引数: [features: 候補集合の特徴量] [config: 重みと割引率] [variant: 版],
//   戻り値: [complexity: 予測した将来の自分の意思決定コスト],
//   副作用: [なし],
//   エラー: [なし]
// }
double predict_self_complexity(const SelfComplexityFeatures& features, const TobiuoConfig& config,
                               TobiuoVariant variant) {
    switch (variant) {
    case TobiuoVariant::Official:
        return config.weight_width * features.expected_width +
               config.weight_branch * config.future_discount * features.expected_branch -
               config.weight_gap * features.expected_gap + config.bias;
    case TobiuoVariant::PureSelfComplexityMinimizer:
        return features.expected_width;
    case TobiuoVariant::PureDecisionCompressionSelector:
        return features.expected_width - features.expected_gap;
    case TobiuoVariant::PureComputeConservingSearch:
        return features.expected_width + config.future_discount * features.expected_branch;
    }
    return features.expected_width;
}

// {
//   責務: [select_simplest_safe: 最良から許容幅以内の候補の中で、予測複雑さが最小の候補の位置を返す],
//   処理: [
//     "最良の値を求め、最良 - 許容幅 以上の候補を安全帯とする",
//     "seed から決まる順に候補を走査し、複雑さが厳密に小さい候補だけで置き換える（同点は先に走査した方）"
//   ],
//   引数: [candidates: 根手の値と複雑さの一覧] [tolerance_cp: 安全帯の幅] [seed: 走査順の回転に使う値],
//   戻り値: [position: 選んだ候補の一覧内の位置。候補が空なら空],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<std::size_t> select_simplest_safe(const std::vector<SafeCandidate>& candidates, int tolerance_cp,
                                                std::uint64_t seed) {
    if (candidates.empty()) {
        return std::nullopt;
    }
    int best = candidates.front().value;
    for (const SafeCandidate& candidate : candidates) {
        best = std::max(best, candidate.value);
    }
    const std::size_t count = candidates.size();
    const std::size_t rotation = static_cast<std::size_t>(seed % count);
    std::optional<std::size_t> chosen{};
    for (std::size_t step = 0; step < count; ++step) {
        const std::size_t position = (step + rotation) % count;
        const SafeCandidate& candidate = candidates[position];
        if (candidate.value < best - tolerance_cp) {
            continue;
        }
        if (!chosen || candidate.complexity < candidates[*chosen].complexity) {
            chosen = position;
        }
    }
    return chosen;
}

// {
//   責務: [is_critical_position: 局面が臨界（深い読みが必要）かを判定する],
//   処理: [1: 王手を受けていれば臨界] [2: 最良と次善の差が強さの許容幅未満なら臨界] [3: 戦術警報があれば臨界],
//   引数: [gap_cp: 最良と次善の評価差] [tactical_alarms: 戦術警報の数] [in_check: 王手を受けているか] [config: 許容幅],
//   戻り値: [critical: 臨界なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_critical_position(int gap_cp, std::size_t tactical_alarms, bool in_check, const TobiuoConfig& config) {
    return in_check || gap_cp < config.strength_tolerance_cp || tactical_alarms > 0;
}

// {
//   責務: [is_fast_confident: 軽い確認で即指しの信頼が十分かを判定する（Fast Confidence）],
//   処理: [1: 臨界なら false] [2: 最良と次善の差が fast_gap_cp 以上なら true],
//   引数: [gap_cp: 最良と次善の評価差] [tactical_alarms: 戦術警報の数] [in_check: 王手を受けているか] [config: 設定],
//   戻り値: [fast: 即指しの信頼が十分なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_fast_confident(int gap_cp, std::size_t tactical_alarms, bool in_check, const TobiuoConfig& config) {
    if (is_critical_position(gap_cp, tactical_alarms, in_check, config)) {
        return false;
    }
    return gap_cp >= config.fast_gap_cp;
}

// {
//   責務: [ComputeBank: 基準の探索費用より節約した葉評価の数を時間予備として貯める],
//   引数: [reserve_floor: 引き出さずに残す下限],
//   副作用: [なし],
//   エラー: [なし]
// }
ComputeBank::ComputeBank(std::uint64_t reserve_floor) : reserve_floor_(reserve_floor) {}

// {
//   責務: [deposit: 節約した葉評価の数を貯める],
//   引数: [amount: 貯める数],
//   戻り値: [なし],
//   副作用: [balance_ を増やす],
//   エラー: [なし]
// }
void ComputeBank::deposit(std::uint64_t amount) {
    balance_ += amount;
}

// {
//   責務: [withdraw: 下限を残せる範囲で、要求された数まで引き出す],
//   処理: [1: 引き出せる数を求める] [2: 小さい方を残高から引く],
//   引数: [request: 引き出したい数],
//   戻り値: [amount: 実際に引き出した数],
//   副作用: [balance_ を減らす],
//   エラー: [なし]
// }
std::uint64_t ComputeBank::withdraw(std::uint64_t request) {
    const std::uint64_t take = std::min(request, available());
    balance_ -= take;
    return take;
}

// {
//   責務: [available: 今引き出せる数を返す],
//   処理: [1: 残高が下限以下なら 0] [2: 残高から下限を引いた値を返す],
//   戻り値: [amount: 引き出せる数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t ComputeBank::available() const {
    return balance_ > reserve_floor_ ? balance_ - reserve_floor_ : 0;
}

// {
//   責務: [balance: 貯めている総数を返す],
//   戻り値: [balance: 貯めている数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t ComputeBank::balance() const {
    return balance_;
}

// {
//   責務: [PreparedLineCache: 件数の上限を設定して空のキャッシュを作る],
//   引数: [capacity: 保持する最大件数],
//   副作用: [なし],
//   エラー: [なし]
// }
PreparedLineCache::PreparedLineCache(std::size_t capacity) : capacity_(capacity) {}

// {
//   責務: [store: 局面の SFEN に、指す手と予測した候補幅を登録する],
//   処理: [1: 上限が0なら何もしない] [2: 登録する] [3: 上限を超えたら先頭を捨てる],
//   引数: [key: 局面の SFEN] [entry: 登録する値],
//   戻り値: [なし],
//   副作用: [entries_ を書き換える],
//   エラー: [なし]
// }
void PreparedLineCache::store(const std::string& key, const Entry& entry) {
    if (capacity_ == 0) {
        return;
    }
    entries_[key] = entry;
    while (entries_.size() > capacity_) {
        entries_.erase(entries_.begin());
    }
}

// {
//   責務: [lookup: 局面の SFEN に対応する先読みを返す],
//   引数: [key: 局面の SFEN],
//   戻り値: [entry: 登録があれば値、無ければ空],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<PreparedLineCache::Entry> PreparedLineCache::lookup(const std::string& key) const {
    const auto found = entries_.find(key);
    if (found == entries_.end()) {
        return std::nullopt;
    }
    return found->second;
}

// {
//   責務: [clear: 保持している先読みをすべて捨てる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [entries_ を空にする],
//   エラー: [なし]
// }
void PreparedLineCache::clear() {
    entries_.clear();
}

// {
//   責務: [size: 保持している件数を返す],
//   戻り値: [size: 件数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t PreparedLineCache::size() const {
    return entries_.size();
}

// {
//   責務: [tobiuo_failure_name: 失敗類型の固定名を返す],
//   引数: [failure: 失敗類型],
//   戻り値: [name: 固定名],
//   処理: [1: 類型ごとの名前を返す]
// }
std::string_view tobiuo_failure_name(TobiuoFailure failure) {
    switch (failure) {
    case TobiuoFailure::FastLoss:
        return "FAST_LOSS";
    case TobiuoFailure::FalseSimple:
        return "FALSE_SIMPLE";
    case TobiuoFailure::FutureComplexityBomb:
        return "FUTURE_COMPLEXITY_BOMB";
    case TobiuoFailure::OverSimplification:
        return "OVER_SIMPLIFICATION";
    case TobiuoFailure::ClockHoarding:
        return "CLOCK_HOARDING";
    case TobiuoFailure::BankUnused:
        return "BANK_UNUSED";
    case TobiuoFailure::BadInvestment:
        return "BAD_INVESTMENT";
    case TobiuoFailure::MazeCaptured:
        return "MAZE_CAPTURED";
    case TobiuoFailure::CacheTrap:
        return "CACHE_TRAP";
    case TobiuoFailure::DrawSimplification:
        return "DRAW_SIMPLIFICATION";
    case TobiuoFailure::EngineSpecificOverfit:
        return "ENGINE_SPECIFIC_OVERFIT";
    }
    return "UNKNOWN";
}

// {
//   責務: [official_manifest: 公式AI 新幹線トビウオの manifest を返す],
//   戻り値: [manifest: 名前・ID・版・Issue番号],
//   処理: [1: 固定の値を詰める]
// }
OfficialManifest official_manifest() {
    OfficialManifest manifest;
    manifest.name = "新幹線トビウオ";
    manifest.id = std::string(kShinkansenTobiuoId);
    manifest.version = "v1";
    manifest.issue = "#327";
    return manifest;
}

// {
//   責務: [ShinkansenTobiuoEngine: 設定と版を保持して探索器を作る],
//   引数: [config: 設定], [variant: 版],
//   副作用: [なし],
//   エラー: [normal_node_budget・refine_top_k が0、または future_discount が0以上1以下でない時は std::invalid_argument]
// }
ShinkansenTobiuoEngine::ShinkansenTobiuoEngine(TobiuoConfig config, TobiuoVariant variant)
    : config_(config), variant_(variant), bank_(config.bank_reserve_floor), cache_(config.cache_capacity) {
    if (config_.normal_node_budget == 0) {
        throw std::invalid_argument("normal_node_budget must be at least 1");
    }
    if (config_.refine_top_k == 0) {
        throw std::invalid_argument("refine_top_k must be at least 1");
    }
    if (config_.future_discount < 0.0 || config_.future_discount > 1.0) {
        throw std::invalid_argument("future_discount must be in [0, 1]");
    }
}

// {
//   責務: [name: Engine の表示名（版の Registry ID）を返す],
//   戻り値: [name: 版の Registry ID],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string ShinkansenTobiuoEngine::name() const {
    return std::string(variant_id(variant_));
}

// {
//   責務: [bank_balance: ComputeBank の残高を返す],
//   戻り値: [balance: 残高],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t ShinkansenTobiuoEngine::bank_balance() const {
    return bank_.balance();
}

// {
//   責務: [new_game: 対局ごとの状態を初期化する],
//   処理: [1: 銀行とキャッシュを作り直す] [2: 予想と記録を消す],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [bank_・cache_・last_expected_・trace_ を初期化する],
//   エラー: [なし]
// }
void ShinkansenTobiuoEngine::new_game() {
    bank_ = ComputeBank(config_.bank_reserve_floor);
    cache_.clear();
    last_expected_ = false;
    trace_.clear();
}

// {
//   責務: [trace: 探索ごとの記録を返す],
//   戻り値: [trace: 古い順の記録],
//   副作用: [なし],
//   エラー: [なし]
// }
const std::vector<MoveTrace>& ShinkansenTobiuoEngine::trace() const {
    return trace_;
}

// {
//   責務: [search: 局面の根手を、自分の将来の意思決定コストを下げる基準で選ぶ],
//   処理: [
//     "合法手が無ければ詰みの結果を返し、1手なら即座にその手を返す",
//     "Official は先読みの予想と一致し、候補幅が小さければ即指しする",
//     "各根手を3手先まで読み、値と次の自分の手番の候補集合の特徴量を求める",
//     "Official は安全帯と深読み対象の根手について、数手番先の費用を割引して足す（全件読めた時だけ使う）",
//     "安全帯の中で予測複雑さが最小の根手を選ぶ",
//     "Official は読み切れない時、現局面の準備した手があれば fallback に使う",
//     "各探索の記録を trace_ に追加する",
//     "Official は臨界局面（衝撃を含む）で ComputeBank から引き出して上位根手を4手先まで読み直す",
//     "Official は選んだ手の予想した相手の応手と自分の応手を先読みキャッシュに登録する"
//   ],
//   引数: [position: 探索する局面（変更しない）] [limits: 時間・ノード・深さの制限。node_limit があれば深読みしない],
//   戻り値: [result: 選んだ合法手・評価値（手番側の視点）・使った葉評価の数・深さ・停止理由],
//   副作用: [bank_ と cache_ と last_expected_ と trace_ を書き換える],
//   エラー: [なし（時間切れ・予算切れでも合法手を返す）]
// }
shogi::SearchResult ShinkansenTobiuoEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto root = shogi::generate_legal_moves(position);
    if (root.empty()) {
        out.score_cp = -kMate;
        out.info = "shinkansen_tobiuo no_legal_moves";
        last_expected_ = false;
        return out;
    }

    const bool official = variant_ == TobiuoVariant::Official;
    const std::uint64_t normal = limits.node_limit ? *limits.node_limit : config_.normal_node_budget;
    const bool explicit_budget = limits.node_limit.has_value();
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    if (limits.time_limit) {
        deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    const alpha_beta::MaterialEvaluator evaluator;
    const bool in_check = shogi::is_in_check(position, position.side_to_move());

    if (root.size() == 1) {
        out.best_move = root.front();
        out.info = make_info(variant_, "single_legal_move", 0, bank_.balance(), kGapCapCp, 0, 1);
        if (official) {
            // 1手しか無い局面は、基準の探索費用をすべて節約できる
            bank_.deposit(normal);
            cache_.clear();
            last_expected_ = false;
        }
        MoveTrace record;
        record.normal_budget = normal;
        record.bank_balance = bank_.balance();
        record.gap = kGapCapCp;
        record.candidates = 1;
        trace_.push_back(record);
        return out;
    }

    // 先読みの一致（予想した相手の応手が指された）と、複雑さの衝撃を調べる
    std::uint64_t width_nodes = 0;
    bool shock = false;
    std::optional<shogi::Move> prepared_fallback{};
    if (official && last_expected_) {
        // 予想した局面の候補幅が狭かった時だけ、準備した手を信用して即指しする（葉評価は使わない）
        const auto hit = cache_.lookup(position.to_sfen());
        if (hit && contains_move(root, hit->move)) {
            // 候補幅が広くても、読み切れない時の安全な手として残す
            prepared_fallback = hit->move;
        }
        if (hit && !in_check && contains_move(root, hit->move) &&
            hit->predicted_width < config_.shock_width_threshold) {
            out.best_move = hit->move;
            out.nodes = 0;
            out.depth = 1;
            out.info = make_info(variant_, "prepared_line_hit", 0, bank_.balance(), kGapCapCp, 0, 1);
            bank_.deposit(normal);
            cache_.clear();
            last_expected_ = false;
            MoveTrace record;
            record.normal_budget = normal;
            record.bank_balance = bank_.balance();
            record.gap = kGapCapCp;
            record.candidates = 1;
            record.expected_width = static_cast<double>(hit->predicted_width);
            record.depth = 1;
            record.prepared_hit = true;
            trace_.push_back(record);
            return out;
        }
        // 予想と違う局面（相手の逸脱）：現局面の候補幅を測り、大きければ複雑さの衝撃として臨界扱いにする
        Budget width_budget{normal, 0, deadline, false};
        const std::size_t width = root_width(position, evaluator, config_.width_tolerance_cp, width_budget);
        width_nodes = width_budget.used;
        shock = width >= config_.shock_width_threshold;
    }

    // 通常の3手先の先読み（予算内で、読み切れた根手だけを候補にする）
    Budget budget{normal, 0, deadline, false};
    std::vector<std::pair<std::size_t, ProbeResult>> probes;
    for (std::size_t i = 0; i < root.size() && !budget.exhausted; ++i) {
        ProbeResult probe = probe_root_move(position, root[i], evaluator, config_.width_tolerance_cp, budget);
        if (probe.complete) {
            probes.emplace_back(i, std::move(probe));
        }
    }

    if (probes.empty()) {
        // 1手も読み切れなかった：準備した手、無ければ合法手の先頭を返す（合法 fallback）
        out.best_move = prepared_fallback ? *prepared_fallback : root.front();
        out.score_cp = 0;
        out.nodes = budget.used + width_nodes;
        out.depth = 0;
        out.info = make_info(variant_, prepared_fallback ? "cached_fallback" : "fallback", out.nodes, bank_.balance(),
                             0, 0, 0);
        cache_.clear();
        last_expected_ = false;
        MoveTrace record;
        record.nodes = out.nodes;
        record.normal_budget = normal;
        record.bank_balance = bank_.balance();
        record.shock = shock;
        record.fallback = true;
        trace_.push_back(record);
        return out;
    }

    // 最良と次善の差、最良手の戦術警報の数
    std::vector<int> values;
    values.reserve(probes.size());
    for (const auto& entry : probes) {
        values.push_back(entry.second.value);
    }
    const int gap = best_gap(values);
    std::size_t best_probe = 0;
    for (std::size_t i = 1; i < probes.size(); ++i) {
        if (probes[i].second.value > probes[best_probe].second.value) {
            best_probe = i;
        }
    }
    const int best_value = probes[best_probe].second.value;
    std::size_t alarms = 0;
    for (const int reply_value : probes[best_probe].second.reply_values) {
        if (reply_value < best_value - config_.shock_cp) {
            ++alarms;
        }
    }
    const bool critical = official && (shock || is_critical_position(gap, alarms, in_check, config_));

    // 安全帯の中で、予測複雑さが最小の根手を選ぶ
    std::vector<SafeCandidate> safe_in;
    safe_in.reserve(probes.size());
    for (std::size_t i = 0; i < probes.size(); ++i) {
        safe_in.push_back(SafeCandidate{probes[i].first, probes[i].second.value,
                                        predict_self_complexity(probes[i].second.features, config_, variant_)});
    }
    // 数手番先の費用は、比較が公平になるよう対象の全件を読めた時だけ使う
    if (official && config_.future_horizon >= 2) {
        std::vector<std::size_t> ranked(probes.size());
        std::iota(ranked.begin(), ranked.end(), std::size_t{0});
        std::stable_sort(ranked.begin(), ranked.end(), [&probes](std::size_t lhs, std::size_t rhs) {
            return probes[lhs].second.value > probes[rhs].second.value;
        });
        std::vector<std::pair<std::size_t, double>> extended;
        bool all_read = true;
        for (std::size_t rank = 0; rank < ranked.size(); ++rank) {
            const std::size_t p = ranked[rank];
            if (rank >= config_.refine_top_k && probes[p].second.value < best_value - config_.strength_tolerance_cp) {
                break;
            }
            const auto cost = future_cost(probes[p].second, config_, evaluator, budget);
            if (!cost) {
                all_read = false;
                break;
            }
            extended.emplace_back(p, *cost);
        }
        if (all_read) {
            for (const auto& [p, cost] : extended) {
                safe_in[p].complexity = cost;
            }
        }
    }
    const std::size_t normal_pick = *select_simplest_safe(safe_in, config_.strength_tolerance_cp, config_.seed);
    std::size_t chosen_probe = normal_pick;
    int chosen_value = probes[normal_pick].second.value;
    std::string stop = official ? "normal" : "pure";
    std::uint64_t total = budget.used + width_nodes;
    bool refined = false;
    std::uint64_t available = 0;
    std::uint64_t withdrawn = 0;

    if (critical) {
        stop = shock ? "shock_unrefined" : "critical_unrefined";
        // 臨界局面では、ComputeBank から深読み用の予算を引き出す（衝撃時は引き出せる全量）
        const std::uint64_t extra =
            shock ? bank_.available() : std::min(config_.critical_extra_budget, bank_.available());
        available = bank_.available();
        if (!explicit_budget && extra > 0) {
            const std::uint64_t granted = bank_.withdraw(extra);
            Budget refine_budget{granted, 0, deadline, false};
            std::vector<std::size_t> order(probes.size());
            std::iota(order.begin(), order.end(), std::size_t{0});
            std::stable_sort(order.begin(), order.end(), [&probes](std::size_t lhs, std::size_t rhs) {
                return probes[lhs].second.value > probes[rhs].second.value;
            });
            std::vector<SafeCandidate> refined_in;
            std::vector<std::size_t> refined_probe;
            for (std::size_t k = 0; k < std::min(config_.refine_top_k, order.size()); ++k) {
                const std::size_t p = order[k];
                const auto value = refined_value(position, root[probes[p].first], evaluator, refine_budget);
                if (value) {
                    refined_in.push_back(SafeCandidate{probes[p].first, *value, safe_in[p].complexity});
                    refined_probe.push_back(p);
                }
                if (refine_budget.exhausted) {
                    break;
                }
            }
            // 使わなかった予算は銀行へ戻す
            bank_.deposit(granted - refine_budget.used);
            total += refine_budget.used;
            withdrawn = granted;
            if (const auto pick = select_simplest_safe(refined_in, config_.strength_tolerance_cp, config_.seed)) {
                chosen_probe = refined_probe[*pick];
                chosen_value = refined_in[*pick].value;
                refined = true;
                stop = shock ? "shock_refined" : "critical_refined";
            }
        }
    }

    // 通常探索で節約した分を銀行へ貯める（深読みしなかった時）
    if (official && !refined) {
        const std::uint64_t spent = budget.used + width_nodes;
        if (spent < normal) {
            bank_.deposit(normal - spent);
        }
    }

    // 選んだ手の、予想した相手の応手と自分の応手を先読みキャッシュへ登録する
    cache_.clear();
    last_expected_ = false;
    const ProbeResult& picked = probes[chosen_probe].second;
    if (official && picked.principal_own) {
        cache_.store(picked.principal_key, PreparedLineCache::Entry{*picked.principal_own, picked.principal_width});
        last_expected_ = true;
    }

    out.best_move = root[probes[chosen_probe].first];
    out.score_cp = chosen_value;
    out.nodes = total;
    out.depth = refined ? 4U : 3U;
    out.info = make_info(variant_, stop, total, bank_.balance(), gap, alarms, probes.size());

    MoveTrace record;
    record.nodes = total;
    record.normal_budget = normal;
    record.bank_balance = bank_.balance();
    record.bank_available = available;
    record.bank_withdrawn = withdrawn;
    record.value = chosen_value;
    record.best_value = best_value;
    record.gap = gap;
    record.alarms = alarms;
    record.candidates = probes.size();
    record.expected_width = picked.features.expected_width;
    record.complexity = safe_in[chosen_probe].complexity;
    record.depth = out.depth;
    record.searched = true;
    record.critical = critical;
    record.shock = shock;
    trace_.push_back(record);
    return out;
}

// {
//   責務: [make_shinkansen_tobiuo_participant: 版と設定から Registry に登録する競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 設定の各 hash を compute_config_hash で作る] [3: 個体の ID を計算する],
//   引数: [config: 設定] [variant: 版],
//   戻り値: [participant: 設定 hash と ID を設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_shinkansen_tobiuo_participant(const TobiuoConfig& config, TobiuoVariant variant) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = std::string(variant_id(variant));
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = std::string(variant_id(variant));
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(config.seed)},
        {"strength_tolerance_cp", std::to_string(config.strength_tolerance_cp)},
        {"width_tolerance_cp", std::to_string(config.width_tolerance_cp)},
        {"fast_gap_cp", std::to_string(config.fast_gap_cp)},
        {"shock_cp", std::to_string(config.shock_cp)},
        {"normal_node_budget", std::to_string(config.normal_node_budget)},
        {"critical_extra_budget", std::to_string(config.critical_extra_budget)},
        {"bank_reserve_floor", std::to_string(config.bank_reserve_floor)},
        {"refine_top_k", std::to_string(config.refine_top_k)},
        {"shock_width_threshold", std::to_string(config.shock_width_threshold)},
        {"cache_capacity", std::to_string(config.cache_capacity)},
        {"future_discount", std::to_string(config.future_discount)},
        {"future_horizon", std::to_string(config.future_horizon)},
        {"weight_width", std::to_string(config.weight_width)},
        {"weight_branch", std::to_string(config.weight_branch)},
        {"weight_gap", std::to_string(config.weight_gap)},
        {"bias", std::to_string(config.bias)},
        {"evaluator", "material"},
        {"variant", std::string(variant_id(variant))},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

// {
//   責務: [register_shinkansen_tobiuo_participant: 個体を作って ParticipantRegistry へ登録する],
//   処理: [1: 個体を作る] [2: Registry へ登録する（重複は拒否される）],
//   引数: [registry: 登録先の Registry] [config: 設定] [variant: 版],
//   戻り値: [participant: 登録した個体],
//   副作用: [registry へ個体を追加する],
//   エラー: [同じIDが登録済みなら std::invalid_argument]
// }
kadoka::best::Participant register_shinkansen_tobiuo_participant(kadoka::best::ParticipantRegistry& registry,
                                                                 const TobiuoConfig& config, TobiuoVariant variant) {
    kadoka::best::Participant participant = make_shinkansen_tobiuo_participant(config, variant);
    registry.register_participant(participant);
    return participant;
}

} // namespace kadoka::tobiuo
