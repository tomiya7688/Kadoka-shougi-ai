#include "kadoka/memory/case_memory.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace kadoka::memory {
namespace {

/* {
  "責務": {"require_finite_features": "特徴ベクトルが空でなく、すべて有限値であることを確認する"},
  "処理": ["空でないことを検査する", "各要素が有限であることを検査する"],
  "引数": {"features": "検査する特徴ベクトル"},
  "戻り値": {},
  "エラー": {"invalid_argument": "空、または非有限値を含む場合"}
} */
void require_finite_features(std::span<const double> features) {
    // 空の特徴では類似度を定義できない
    if (features.empty())
        throw std::invalid_argument("features must not be empty");
    for (const double value : features) {
        if (!std::isfinite(value))
            throw std::invalid_argument("features must be finite");
    }
}

/* {
  "責務": {"require_threshold": "しきい値が有限かつ0以上1以下であることを確認する"},
  "処理": ["有限性と範囲を検査する"],
  "引数": {"threshold": "検査するしきい値"},
  "戻り値": {},
  "エラー": {"invalid_argument": "非有限、または0未満・1より大きい場合"}
} */
void require_threshold(const double threshold) {
    if (!std::isfinite(threshold) || threshold < 0.0 || threshold > 1.0)
        throw std::invalid_argument("threshold must be finite and within [0, 1]");
}

} // namespace

/* {
  "責務": {"similarity": "2つの特徴ベクトルのコサイン類似度を返す"},
  "処理": ["長さが等しく有限であることを検査する", "内積とノルムからコサイン類似度を求める", "ノルムが0なら拒否する"],
  "引数": {"a": "比較する特徴ベクトル1", "b": "比較する特徴ベクトル2"},
  "戻り値": {"value": "コサイン類似度（-1以上1以下）"},
  "エラー": {"invalid_argument": "長さが違う、空、非有限値を含む、またはノルムが0の場合"}
} */
double similarity(std::span<const double> a, std::span<const double> b) {
    require_finite_features(a);
    require_finite_features(b);
    if (a.size() != b.size())
        throw std::invalid_argument("feature dimensions must match");
    // 内積とそれぞれのノルムの二乗を同時に求める
    double dot = 0.0;
    double norm_a = 0.0;
    double norm_b = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        dot += a[i] * b[i];
        norm_a += a[i] * a[i];
        norm_b += b[i] * b[i];
    }
    if (norm_a == 0.0 || norm_b == 0.0)
        throw std::invalid_argument("feature norm must not be zero");
    // 丸め誤差で1を超えないように範囲へ収める
    const double value = dot / (std::sqrt(norm_a) * std::sqrt(norm_b));
    return std::clamp(value, -1.0, 1.0);
}

/* {
  "責務": {"record": "局面の特徴と避けるべき手を1件の失敗として記録する"},
  "処理": ["入力を検査する", "同じ特徴・同じ手が既にあれば件数を増やす", "無ければ件数1の事例を追加する"],
  "引数": {"features": "局面の特徴ベクトル", "avoided_move": "避けるべき手の識別子"},
  "戻り値": {},
  "副作用": {"cases_": "事例を追加するか件数を増やす"},
  "エラー": {"invalid_argument": "特徴が空・非有限、手の識別子が空、または既存事例と長さが違う場合"}
} */
void CaseMemory::record(std::span<const double> features, std::string_view avoided_move) {
    require_finite_features(features);
    if (avoided_move.empty())
        throw std::invalid_argument("avoided_move must not be empty");
    // 既存事例と特徴の長さを揃える（最初の事例の長さを基準にする）
    if (!cases_.empty() && cases_.front().features.size() != features.size())
        throw std::invalid_argument("feature dimensions must match recorded cases");
    // 同じ特徴・同じ手の再記録は件数を増やす
    for (FailureCase& existing : cases_) {
        if (existing.avoided_move == avoided_move &&
            std::equal(existing.features.begin(), existing.features.end(), features.begin(), features.end())) {
            ++existing.count;
            return;
        }
    }
    FailureCase created;
    created.features.assign(features.begin(), features.end());
    created.avoided_move = std::string(avoided_move);
    created.count = 1;
    cases_.push_back(std::move(created));
}

/* {
  "責務": {"cases": "記録された失敗事例の一覧を返す"},
  "処理": ["内部の一覧への参照を返す"],
  "引数": {},
  "戻り値": {"cases": "記録順の失敗事例の一覧"},
  "副作用": {},
  "エラー": {}
} */
std::span<const FailureCase> CaseMemory::cases() const {
    return cases_;
}

/* {
  "責務": {"find_similar": "問い合わせ局面に類似度がしきい値以上で似ている事例を選ぶ"},
  "処理": [
    "しきい値を検査する",
    "問い合わせ特徴を検査し、事例がある場合は長さを合わせる",
    "各事例とのコサイン類似度を求め、しきい値以上のものを選ぶ",
    "類似度の高い順、同点は記録順で並べる"
  ],
  "引数": {"query": "問い合わせ局面の特徴ベクトル", "threshold": "類似とみなす下限（以上で採用）"},
  "戻り値": {"similar": "類似度の高い順に並べた、似た事例の一覧"},
  "副作用": {},
  "エラー": {"invalid_argument": "しきい値が範囲外または非有限、問い合わせが不正、または長さが事例と違う場合"}
} */
std::vector<SimilarCase> CaseMemory::find_similar(std::span<const double> query, const double threshold) const {
    require_threshold(threshold);
    require_finite_features(query);
    std::vector<SimilarCase> similar;
    for (std::size_t i = 0; i < cases_.size(); ++i) {
        // 類似度の計算が長さの違いを拒否する
        const double value = similarity(query, cases_[i].features);
        if (value >= threshold)
            similar.push_back({i, value});
    }
    // 類似度の降順、同点は記録順（添字の昇順）
    std::stable_sort(similar.begin(), similar.end(),
                     [](const SimilarCase& lhs, const SimilarCase& rhs) { return lhs.similarity > rhs.similarity; });
    return similar;
}

/* {
  "責務": {"avoided_moves": "似た事例で件数が最小件数以上の手を、件数の多い順に集計する"},
  "処理": [
    "最小件数を検査する",
    "find_similar で似た事例を選ぶ",
    "似た事例の件数を避ける手ごとに合計する",
    "合計が最小件数以上の手を、件数の多い順、同数は手の識別子の辞書順で並べる"
  ],
  "引数": {
    "query": "問い合わせ局面の特徴ベクトル",
    "threshold": "類似とみなす下限",
    "min_count": "避ける手として採用する最小件数（1以上）"
  },
  "戻り値": {"moves": "避けるべき手の一覧（件数の多い順）"},
  "副作用": {},
  "エラー": {"invalid_argument": "find_similar の条件に加え、最小件数が0の場合"}
} */
std::vector<AvoidedMove> CaseMemory::avoided_moves(std::span<const double> query, const double threshold,
                                                   const std::size_t min_count) const {
    if (min_count == 0)
        throw std::invalid_argument("min_count must be at least 1");
    const std::vector<SimilarCase> similar = find_similar(query, threshold);
    // 手ごとの合計件数（辞書順に並ぶ map を使う）
    std::map<std::string, std::size_t> totals;
    for (const SimilarCase& item : similar) {
        const FailureCase& failure = cases_[item.index];
        totals[failure.avoided_move] += failure.count;
    }
    std::vector<AvoidedMove> moves;
    for (const auto& [move, count] : totals) {
        if (count >= min_count)
            moves.push_back({move, count});
    }
    // 件数の降順、同数は手の識別子の辞書順（map の順序を保つ安定ソート）
    std::stable_sort(moves.begin(), moves.end(),
                     [](const AvoidedMove& lhs, const AvoidedMove& rhs) { return lhs.count > rhs.count; });
    return moves;
}

} // namespace kadoka::memory
