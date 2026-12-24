#include "kadoka/league/payoff_niche.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::league {

namespace {

/* {
  "責務": {
    "kSimplexPivotTolerance": "単体法で係数を正とみなす最小値"
  }
} */
constexpr double kSimplexPivotTolerance = 1e-12;

/* {
  "責務": {
    "kMaxSimplexPivots": "単体法の枝の移動回数の上限。超えたら収束失敗として例外にする"
  }
} */
constexpr std::size_t kMaxSimplexPivots = 20000;

/* {
  "責務": {
    "validate_matrix": "得点行列の形・ID・値域・対称性を検査する"
  },
  "処理": [
    "参加者数が1以上、かつ上限以下であることを確かめる",
    "IDが空でなく重複しないことを確かめる",
    "得点が有限で0以上1以下であることを確かめる",
    "対角が0.5、対になる得点の和が1であることを確かめる"
  ],
  "引数": {
    "matrix": "検査する得点行列"
  },
  "エラー": {
    "invalid_argument": "いずれかの条件に違反したとき"
  }
} */
void validate_matrix(const PayoffMatrix& matrix) {
    const std::size_t n = matrix.ids.size();
    if (n == 0 || n > kMaxPayoffParticipants) {
        throw std::invalid_argument("参加者数が範囲外です");
    }
    if (matrix.score.size() != n * n) {
        throw std::invalid_argument("得点行列の大きさが参加者数と一致しません");
    }
    std::set<std::string> seen;
    for (const std::string& id : matrix.ids) {
        if (id.empty()) {
            throw std::invalid_argument("空の参加者IDは使えません");
        }
        if (!seen.insert(id).second) {
            throw std::invalid_argument("参加者IDが重複しています");
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            const double s = matrix.score[i * n + j];
            if (!std::isfinite(s) || s < 0.0 || s > 1.0) {
                throw std::invalid_argument("得点は0以上1以下の有限値である必要があります");
            }
            if (i == j && std::fabs(s - 0.5) > kPayoffTolerance) {
                throw std::invalid_argument("対角の得点は0.5である必要があります");
            }
            if (i < j && std::fabs(s + matrix.score[j * n + i] - 1.0) > kPayoffTolerance) {
                throw std::invalid_argument("対になる得点の和は1である必要があります");
            }
        }
    }
}

/* {
  "責務": {
    "validate_options": "循環判定の閾値が有効な範囲にあるかを検査する"
  },
  "引数": {
    "options": "検査する循環判定の設定"
  },
  "エラー": {
    "invalid_argument": "win_margin が有限でない、または 0 以上 0.5 未満でないとき"
  }
} */
void validate_options(const NonTransitivityOptions& options) {
    if (!std::isfinite(options.win_margin) || options.win_margin < 0.0 || options.win_margin >= 0.5) {
        throw std::invalid_argument("win_margin は0以上0.5未満である必要があります");
    }
}

/* {
  "責務": {
    "build_beats": "閾値を超える得点の組を勝ちの辺として行列にする"
  },
  "処理": [
    "score[i*n+j] > 0.5 + win_margin の組を true にする"
  ],
  "引数": {
    "matrix": "検査済みの得点行列",
    "win_margin": "勝ちとみなす余裕"
  },
  "戻り値": "n×nの行優先の勝ち関係（i が j に勝つとき beats[i*n+j] が true）"
} */
std::vector<bool> build_beats(const PayoffMatrix& matrix, double win_margin) {
    const std::size_t n = matrix.ids.size();
    std::vector<bool> beats(n * n, false);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            beats[i * n + j] = matrix.score[i * n + j] > 0.5 + win_margin;
        }
    }
    return beats;
}

/* {
  "責務": {
    "find_strong_components": "Warshall法の到達可能性から、2名以上の強連結成分を列挙する"
  },
  "処理": [
    "勝ち関係の推移閉包を求める",
    "相互に到達できる参加者を同じ成分にまとめる",
    "成分が2名以上のものだけを入力順に返す"
  ],
  "引数": {
    "ids": "参加者IDの並び",
    "beats": "勝ち関係の行列"
  },
  "戻り値": "2名以上の強連結成分。各成分は入力順のID列"
} */
std::vector<std::vector<std::string>> find_strong_components(const std::vector<std::string>& ids,
                                                             const std::vector<bool>& beats) {
    const std::size_t n = ids.size();
    std::vector<bool> reach = beats;
    for (std::size_t k = 0; k < n; ++k) {
        for (std::size_t i = 0; i < n; ++i) {
            if (!reach[i * n + k]) {
                continue;
            }
            for (std::size_t j = 0; j < n; ++j) {
                if (reach[k * n + j]) {
                    reach[i * n + j] = true;
                }
            }
        }
    }
    std::vector<std::vector<std::string>> groups;
    std::vector<bool> assigned(n, false);
    for (std::size_t i = 0; i < n; ++i) {
        if (assigned[i]) {
            continue;
        }
        std::vector<std::string> members;
        for (std::size_t j = 0; j < n; ++j) {
            const bool same = (j == i) || (reach[i * n + j] && reach[j * n + i]);
            if (same) {
                assigned[j] = true;
                members.push_back(ids[j]);
            }
        }
        if (members.size() >= 2) {
            groups.push_back(std::move(members));
        }
    }
    return groups;
}

/* {
  "責務": {
    "count_cyclic_triples": "勝ち関係が巡回する三つ組（A>B>C>A）を数える"
  },
  "処理": [
    "全ての i<j<k について、2通りの巡回の向きのどちらかが3辺そろうかを確かめる"
  ],
  "引数": {
    "n": "参加者数",
    "beats": "勝ち関係の行列"
  },
  "戻り値": "巡回する三つ組の数"
} */
std::uint64_t count_cyclic_triples(std::size_t n, const std::vector<bool>& beats) {
    std::uint64_t count = 0;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            for (std::size_t k = j + 1; k < n; ++k) {
                const bool forward = beats[i * n + j] && beats[j * n + k] && beats[k * n + i];
                const bool backward = beats[i * n + k] && beats[k * n + j] && beats[j * n + i];
                if (forward || backward) {
                    ++count;
                }
            }
        }
    }
    return count;
}

/* {
  "責務": {
    "solve_column_lp": "B>0 の行列に対し max sum(y) s.t. B y <= 1, y >= 0 を単体法で解く"
  },
  "処理": [
    "スラック変数を初期基底とする表を作る",
    "負の被約費用のうち添字最小の列を入れる（Bland則）",
    "比の最小の行を出す。同値なら基底の添字が小さい行を選ぶ",
    "被約費用が非負になるまで枢軸操作を繰り返す"
  ],
  "引数": {
    "b": "正の要素を持つ n×n の行優先行列",
    "n": "行列の次数"
  },
  "戻り値": "最適解 y（長さ n）",
  "エラー": {
    "runtime_error": "枢軸操作が上限を超えたとき、または解が非有界のとき"
  },
  "副作用": "なし（内部の表は関数内で作る）"
} */
std::vector<double> solve_column_lp(const std::vector<double>& b, std::size_t n) {
    /* 列は y(0..n-1)、スラック(n..2n-1)、右辺(2n) の順。最後の行が目的関数の被約費用。 */
    const std::size_t width = 2 * n + 1;
    const std::size_t rhs = 2 * n;
    std::vector<double> table((n + 1) * width, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            table[i * width + j] = b[i * n + j];
        }
        table[i * width + n + i] = 1.0;
        table[i * width + rhs] = 1.0;
    }
    for (std::size_t j = 0; j < n; ++j) {
        table[n * width + j] = -1.0;
    }
    std::vector<std::size_t> basis(n);
    for (std::size_t i = 0; i < n; ++i) {
        basis[i] = n + i;
    }

    for (std::size_t pivots = 0;; ++pivots) {
        std::size_t enter = width;
        for (std::size_t j = 0; j < rhs; ++j) {
            if (table[n * width + j] < -kSimplexPivotTolerance) {
                enter = j;
                break;
            }
        }
        if (enter == width) {
            break;
        }
        if (pivots >= kMaxSimplexPivots) {
            throw std::runtime_error("単体法が上限回数内に収束しませんでした");
        }
        std::size_t leave = n;
        double best_ratio = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double a = table[i * width + enter];
            if (a <= kSimplexPivotTolerance) {
                continue;
            }
            const double ratio = table[i * width + rhs] / a;
            const bool better = leave == n || ratio < best_ratio - kSimplexPivotTolerance ||
                                (std::fabs(ratio - best_ratio) <= kSimplexPivotTolerance && basis[i] < basis[leave]);
            if (better) {
                leave = i;
                best_ratio = ratio;
            }
        }
        if (leave == n) {
            throw std::runtime_error("単体法の解が非有界です");
        }
        /* 枢軸要素で行を正規化し、他の行から枢軸列を消す。 */
        const double pivot = table[leave * width + enter];
        for (std::size_t j = 0; j < width; ++j) {
            table[leave * width + j] /= pivot;
        }
        for (std::size_t i = 0; i <= n; ++i) {
            if (i == leave) {
                continue;
            }
            const double factor = table[i * width + enter];
            if (factor == 0.0) {
                continue;
            }
            for (std::size_t j = 0; j < width; ++j) {
                table[i * width + j] -= factor * table[leave * width + j];
            }
        }
        basis[leave] = enter;
    }

    std::vector<double> y(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        if (basis[i] < n) {
            y[basis[i]] = std::max(0.0, table[i * width + rhs]);
        }
    }
    return y;
}

} /* namespace */

NonTransitivityReport analyze_non_transitivity(const PayoffMatrix& matrix, const NonTransitivityOptions& options) {
    validate_matrix(matrix);
    validate_options(options);
    const std::size_t n = matrix.ids.size();
    const std::vector<bool> beats = build_beats(matrix, options.win_margin);

    NonTransitivityReport report;
    report.participant_count = static_cast<std::uint32_t>(n);
    const std::uint64_t dn = n;
    report.total_triples = n < 3 ? 0 : dn * (dn - 1) * (dn - 2) / 6;
    report.cyclic_triples = count_cyclic_triples(n, beats);
    report.transitivity = report.total_triples == 0 ? 1.0
                                                    : 1.0 - static_cast<double>(report.cyclic_triples) /
                                                                static_cast<double>(report.total_triples);
    report.cyclic_groups = find_strong_components(matrix.ids, beats);
    report.has_cycle = !report.cyclic_groups.empty();
    return report;
}

NicheResult find_game_theoretic_niche(const PayoffMatrix& matrix) {
    validate_matrix(matrix);
    const std::size_t n = matrix.ids.size();

    /* 得点に1を足すと全要素が1以上2以下になり、単体法の前提（正の行列）を満たす。 */
    std::vector<double> b(n * n);
    for (std::size_t k = 0; k < n * n; ++k) {
        b[k] = matrix.score[k] + 1.0;
    }
    const std::vector<double> y = solve_column_lp(b, n);
    double sum = 0.0;
    for (double value : y) {
        sum += value;
    }
    if (!(sum > 0.0)) {
        throw std::runtime_error("Nash重みを正規化できませんでした");
    }

    NicheResult result;
    result.weights.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        result.weights[i] = y[i] / sum;
        if (result.weights[i] > kSupportWeightThreshold) {
            result.niche_ids.push_back(matrix.ids[i]);
        }
    }

    /* 各純粋戦略が Nash 重みに対して得る得点の最大値から、均衡値0.5を引く。 */
    double best = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        double against = 0.0;
        for (std::size_t j = 0; j < n; ++j) {
            against += matrix.score[i * n + j] * result.weights[j];
        }
        best = (i == 0) ? against : std::max(best, against);
    }
    result.exploitability = best - 0.5;
    return result;
}

NicheChampion select_niche_champion(const PayoffMatrix& matrix, const NicheResult& niche,
                                    const std::vector<double>& ratings) {
    validate_matrix(matrix);
    const std::size_t n = matrix.ids.size();
    if (ratings.size() != n || niche.weights.size() != n) {
        throw std::invalid_argument("評価値またはニッチの大きさが参加者数と一致しません");
    }
    for (double rating : ratings) {
        if (!std::isfinite(rating)) {
            throw std::invalid_argument("評価値は有限である必要があります");
        }
    }

    bool found = false;
    NicheChampion champion;
    for (std::size_t i = 0; i < n; ++i) {
        if (!(niche.weights[i] > kSupportWeightThreshold)) {
            continue;
        }
        /* 同値のときは先に見た参加者を残すため、厳密な大小比較だけで更新する。 */
        if (!found || ratings[i] > champion.rating) {
            found = true;
            champion.participant_id = matrix.ids[i];
            champion.index = i;
            champion.rating = ratings[i];
        }
    }
    if (!found) {
        throw std::invalid_argument("ニッチが空のため代表を選べません");
    }
    return champion;
}

/* {
  "責務": {
    "build_payoff_matrix": "対局結果の一覧から、参加者同士の期待得点の得点行列を作る"
  },
  "処理": [
    "参加者IDが空でなく重複せず、人数が上限以内であることを確かめる",
    "各対局の両者が参加者で、同一でなく、先手側得点が0・0.5・1のいずれかであることを確かめる",
    "組ごとに得点と対局数を合計する",
    "対局の無い組が無いことを確かめ、先手側の期待得点を平均で求めて対称に置く"
  ],
  "引数": {
    "ids": "参加者IDの並び",
    "outcomes": "対局結果の一覧"
  },
  "戻り値": "得点行列",
  "エラー": {
    "invalid_argument": "IDが不正、対局の参加者が不明か同一、得点が不正、または対局の無い組があるとき"
  }
} */
PayoffMatrix build_payoff_matrix(const std::vector<std::string>& ids, const std::vector<MatchOutcome>& outcomes) {
    const std::size_t n = ids.size();
    if (n == 0 || n > kMaxPayoffParticipants) {
        throw std::invalid_argument("参加者数は1以上、上限以下である必要があります");
    }
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < n; ++i) {
        if (ids[i].empty() || !index.emplace(ids[i], i).second) {
            throw std::invalid_argument("参加者IDは空でなく、重複してはなりません");
        }
    }

    std::vector<double> points(n * n, 0.0);
    std::vector<std::size_t> games(n * n, 0);
    for (const MatchOutcome& outcome : outcomes) {
        const auto first = index.find(outcome.first_id);
        const auto second = index.find(outcome.second_id);
        if (first == index.end() || second == index.end() || first->second == second->second) {
            throw std::invalid_argument("対局の参加者は既知の別の参加者である必要があります");
        }
        const double p = outcome.first_points;
        if (!(p == 0.0 || p == 0.5 || p == 1.0)) {
            throw std::invalid_argument("対局の得点は0、0.5、1のいずれかである必要があります");
        }
        const std::size_t a = first->second;
        const std::size_t b = second->second;
        points[a * n + b] += p;
        points[b * n + a] += 1.0 - p;
        ++games[a * n + b];
        ++games[b * n + a];
    }

    PayoffMatrix matrix;
    matrix.ids = ids;
    matrix.score.assign(n * n, 0.5);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            /* 対局の無い組は期待得点が定まらないため、推測で埋めずに拒否する。 */
            if (games[i * n + j] == 0) {
                throw std::invalid_argument("対局の無い組があるため得点行列を作れません");
            }
            const double s = points[i * n + j] / static_cast<double>(games[i * n + j]);
            matrix.score[i * n + j] = s;
            matrix.score[j * n + i] = 1.0 - s;
        }
    }
    validate_matrix(matrix);
    return matrix;
}

/* {
  "責務": {
    "register_niche_champions": "ニッチの代表を殿堂へ登録する。殿堂に既にあるIDは追加しない"
  },
  "処理": [
    "代表を入力の並びで順に見る",
    "IDが空なら拒否する",
    "殿堂に同じIDが無ければ末尾へ追加し、件数を数える"
  ],
  "引数": {
    "hall": "登録先の殿堂",
    "champions": "登録する代表の一覧"
  },
  "戻り値": "新たに追加した件数",
  "エラー": {
    "invalid_argument": "代表のIDが空のとき"
  }
} */
std::size_t register_niche_champions(HallOfFame& hall, const std::vector<NicheChampion>& champions) {
    std::size_t added = 0;
    for (const NicheChampion& champion : champions) {
        if (champion.participant_id.empty()) {
            throw std::invalid_argument("殿堂へ登録する参加者IDは空であってはなりません");
        }
        if (std::find(hall.member_ids.begin(), hall.member_ids.end(), champion.participant_id) ==
            hall.member_ids.end()) {
            hall.member_ids.push_back(champion.participant_id);
            ++added;
        }
    }
    return added;
}

} /* namespace kadoka::league */
