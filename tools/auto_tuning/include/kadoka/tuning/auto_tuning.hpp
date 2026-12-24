#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::tuning {

// {
//   責務: [ParameterSpec: 1つのハイパーパラメータの名前と探索範囲を表す],
//   フィールド: [name: パラメータ名（空でなく、空間内で一意）] [min: 下限] [max: 上限（min以上）]
//              [steps: グリッド探索での分割数（1以上。1なら下限だけを使う）]
// }
struct ParameterSpec {
    std::string name;
    double min = 0.0;
    double max = 0.0;
    std::size_t steps = 1;
};

// {
//   責務: [ParameterSpace: 探索するハイパーパラメータの集合を表す],
//   フィールド: [parameters: パラメータ仕様の一覧（この順に候補の値を並べる）]
// }
struct ParameterSpace {
    std::vector<ParameterSpec> parameters;
};

// {
//   責務: [ParameterValue: 候補設定の1つのパラメータとその値を表す],
//   フィールド: [name: パラメータ名] [value: 値]
// }
struct ParameterValue {
    std::string name;
    double value = 0.0;
};

// {
//   責務: [CandidateConfig: 1回の試行で使うハイパーパラメータの組を表す],
//   フィールド: [index: 生成された順番（0始まり）] [values: パラメータ空間の順に並んだ値]
// }
struct CandidateConfig {
    std::size_t index = 0;
    std::vector<ParameterValue> values;
};

// {
//   責務: [ObjectiveResult: 候補1件の目的関数の結果を表す],
//   フィールド: [candidate_index: 対象候補のindex] [objective: 目的関数の値（有限値。大きいほど良い）]
// }
struct ObjectiveResult {
    std::size_t candidate_index = 0;
    double objective = 0.0;
};

// {
//   責務: [TuningStrategy: パラメータ空間から候補設定を生成する差し替え可能な戦略の共通境界],
//   処理: [派生クラスが候補の生成規則を実装する],
//   引数: [],
//   戻り値: []
// }
class TuningStrategy {
  public:
    TuningStrategy() = default;
    TuningStrategy(const TuningStrategy&) = delete;
    TuningStrategy& operator=(const TuningStrategy&) = delete;
    TuningStrategy(TuningStrategy&&) = delete;
    TuningStrategy& operator=(TuningStrategy&&) = delete;
    virtual ~TuningStrategy() = default;

    // {
    //   責務: [generate: 空間から最大count件の候補設定を、決定的な順番で生成する],
    //   処理: [派生クラスが生成規則に従って候補を作る],
    //   引数: [space: 探索空間] [count: 生成する最大件数] [seed: 乱数初期値（乱数を使わない戦略では無視してよい）],
    //   戻り値: [candidates: 生成した候補（indexは0から連番）]
    // }
    virtual std::vector<CandidateConfig> generate(const ParameterSpace& space, std::size_t count,
                                                  std::uint64_t seed) const = 0;
};

// {
//   責務: [RandomSearchStrategy: 各パラメータを範囲内で一様に抽選する基準戦略],
//   処理: [1: seedからmt19937_64を作る] [2: 候補ごとに各パラメータを範囲内の実数として抽選する],
//   引数: [],
//   戻り値: []
// }
class RandomSearchStrategy final : public TuningStrategy {
  public:
    std::vector<CandidateConfig> generate(const ParameterSpace& space, std::size_t count,
                                          std::uint64_t seed) const override;
};

// {
//   責務: [GridSearchStrategy: 各パラメータを等間隔に分割した格子点を、辞書順に並べる基準戦略],
//   処理: [1: 各パラメータのstepsから格子の総数を求める] [2: 先頭からcount件を辞書順に生成する],
//   引数: [],
//   戻り値: []
// }
class GridSearchStrategy final : public TuningStrategy {
  public:
    std::vector<CandidateConfig> generate(const ParameterSpace& space, std::size_t count,
                                          std::uint64_t seed) const override;
};

// {
//   責務: [validate_space: 探索空間の名前・範囲・分割数が有効か確認する],
//   処理: [1: 名前の空と重複を検査する] [2: 範囲の有限性と大小関係を検査する] [3: 分割数が1以上か検査する],
//   引数: [space: 検査する探索空間],
//   戻り値: [],
//   エラー: [不正ならinvalid_argument]
// }
void validate_space(const ParameterSpace& space);

// {
//   責務: [select_best: 目的関数の結果から最良の候補のindexを決める],
//   処理: [1: 有限値のみを受け付ける] [2: 値が大きい順に比べ、同点は候補indexが小さい方を選ぶ],
//   引数: [results: 目的関数の結果一覧],
//   戻り値: [best: 最良の候補index。結果が空ならnullopt],
//   エラー: [目的関数の値が非有限ならinvalid_argument]
// }
std::optional<std::size_t> select_best(std::span<const ObjectiveResult> results);

} // namespace kadoka::tuning
