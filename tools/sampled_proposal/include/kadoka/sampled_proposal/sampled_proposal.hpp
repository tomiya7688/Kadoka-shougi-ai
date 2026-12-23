#pragma once

/* {
  "責務": "Sampled MuZero 型の候補手提案（Action Proposal）を、合法手の全列挙なしで行う純粋な部品を提供する（Issue #222）",
  "依存": "標準ライブラリのみ。手の型には依存せず、候補は 0 から N-1 の行動番号で扱う。Core 局面への接続は ProposalSource の実装側で行う"
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <vector>

namespace kadoka::sampled_proposal {

/* {
  "責務": "ProposalConfig: 候補提案の設定値を束ねる。すべて呼び出し側が明示的に決める（既定値は置かない）",
  "フィールド": {
    "base_k": "通常時に候補を引く回数（1 以上）",
    "max_k": "不確かさが高い時も含め、引く回数の上限（base_k 以上）",
    "expand_step": "不確かさが閾値を超えた時に base_k へ足す回数（0 以上）",
    "uncertainty_threshold": "候補集合を拡張する不確かさの閾値（有限の実数）。閾値より大きい時に拡張する",
    "uniform_mix": "提案分布の一様混合率 ε（0 以上 1 以下）。提案分布は (1-ε)π + ε/N",
    "audit_rate": "提案の外から 1 手を監査として選ぶ確率（0 以上 1 以下）"
  }
} */
struct ProposalConfig {
    std::size_t base_k = 0;
    std::size_t max_k = 0;
    std::size_t expand_step = 0;
    double uncertainty_threshold = 0.0;
    double uniform_mix = 0.0;
    double audit_rate = 0.0;
};

/* {
  "責務": "Proposal: 1 回の候補提案の結果を表す",
  "フィールド": {
    "actions": "提案された行動番号の一覧（重複なし。最初に引かれた順）",
    "draws": "実際に引いた回数（重複を含む。k_used と同じ）",
    "k_used": "不確かさから決めた引く回数",
    "audit_action": "提案の外から監査として選んだ行動番号。監査しなかった時、または監査の候補が無い時は nullopt",
    "sampling_probability": "各行動を提案分布 β から 1 回引く確率（長さ N）。重要度の補正に使う"
  },
  "副作用": "なし",
  "エラー": "なし"
} */
struct Proposal {
    std::vector<std::size_t> actions;
    std::size_t draws = 0;
    std::size_t k_used = 0;
    std::optional<std::size_t> audit_action;
    std::vector<double> sampling_probability;
};

/* {
  "責務": "ProposalSource: 方策の事前確率と不確かさを供給する口。学習済みの方策や Core 局面への接続はここを実装して差し込む（未実装）",
  "処理": "priors は合法手の並びに対応する方策の確率を返し、uncertainty は現局面の不確かさを返す",
  "フィールド": "なし（抽象メソッドのみ）",
  "副作用": "実装ごとに異なる",
  "エラー": "実装ごとに異なる"
} */
class ProposalSource {
  public:
    /* {
      "責務": "~ProposalSource: 派生クラスを基底ポインタ経由で安全に破棄する",
      "副作用": "なし"
    } */
    virtual ~ProposalSource() = default;

    /* {
      "責務": "priors: 合法手ごとの方策の事前確率を返す",
      "処理": "非負で有限な値を、合計が正になるように返す（正規化は呼び出し側で行う）",
      "戻り値": "行動番号の順に並んだ事前確率",
      "副作用": "実装ごとに異なる",
      "エラー": "実装ごとに異なる"
    } */
    [[nodiscard]] virtual std::vector<double> priors() const = 0;

    /* {
      "責務": "uncertainty: 現局面の不確かさを返す",
      "戻り値": "有限の実数。大きいほど候補集合を広げる",
      "副作用": "実装ごとに異なる",
      "エラー": "実装ごとに異なる"
    } */
    [[nodiscard]] virtual double uncertainty() const = 0;
};

/* {
  "責務": "normalize_priors: 事前確率を検査し、合計 1 の提案分布の元にする",
  "処理": [
    "1: 空でないこと、各値が有限で非負なことを確かめる",
    "2: 合計が正であることを確かめる",
    "3: 合計で割って正規化する"
  ],
  "引数": { "raw": "非負の事前確率（行動番号順）" },
  "戻り値": "合計 1 の確率。",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 空、非有限、負、または合計が 0 の場合"
} */
std::vector<double> normalize_priors(std::span<const double> raw);

/* {
  "責務": "validate_config: 設定値の範囲を確かめる",
  "処理": [
    "1: base_k が 1 以上で、max_k が base_k 以上であることを確かめる",
    "2: uniform_mix と audit_rate が 0 以上 1 以下であることを確かめる",
    "3: uncertainty_threshold が有限であることを確かめる"
  ],
  "引数": { "config": "検査する設定値" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 範囲外の値がある場合"
} */
void validate_config(const ProposalConfig& config);

/* {
  "責務": "expanded_k: 不確かさに応じて、今回引く回数を決める",
  "処理": [
    "1: 不確かさが閾値以下なら base_k を返す",
    "2: 閾値を超えるなら base_k + expand_step を返し、max_k で頭打ちにする"
  ],
  "引数": { "config": "設定値（検査済みであること）", "uncertainty": "現局面の有限の不確かさ" },
  "戻り値": "引く回数（base_k 以上、max_k 以下）",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 不確かさが有限でない場合"
} */
std::size_t expanded_k(const ProposalConfig& config, double uncertainty);

/* {
  "責務": "proposal_distribution: 提案分布 β = (1-ε)π + ε/N を作る",
  "処理": "π の各値を (1-ε) 倍し、一様な ε/N を足す",
  "引数": { "priors": "正規化済みの方策 π", "uniform_mix": "一様混合率 ε（0 以上 1 以下）" },
  "戻り値": "合計 1 の提案分布 β（各要素は ε > 0 なら正）",
  "副作用": "なし",
  "エラー": "std::invalid_argument: priors が空、または ε が範囲外の場合"
} */
std::vector<double> proposal_distribution(std::span<const double> priors, double uniform_mix);

/* {
  "責務": "importance_weight: 1 回の引きに対する重要度の補正 ρ(a) = π(a) / β(a) を返す",
  "処理": "β(a) が正であることを確かめ、比を返す",
  "引数": { "pi": "方策の確率 π(a)", "beta": "提案分布の確率 β(a)" },
  "戻り値": "ρ(a) = π(a) / β(a)",
  "副作用": "なし",
  "エラー": "std::invalid_argument: β が正でない、または有限でない場合、または π が負・非有限の場合"
} */
double importance_weight(double pi, double beta);

/* {
  "責務": "coverage_mass: 候補集合が方策の確率質量をどれだけ覆うかを返す",
  "処理": "候補の行動番号（重複は 1 回だけ数える）について π の和を取る",
  "引数": { "priors": "正規化済みの方策 π", "actions": "候補の行動番号の一覧" },
  "戻り値": "0 以上 1 以下の被覆率",
  "副作用": "なし",
  "エラー": "std::out_of_range: 行動番号が範囲外の場合"
} */
double coverage_mass(std::span<const double> priors, std::span<const std::size_t> actions);

/* {
  "責務": "reduction_ratio: 全合法手に対して候補を何割減らしたかを返す",
  "処理": "1 - 候補数 / 行動数 を返す",
  "引数": { "action_count": "行動数 N（1 以上）", "proposed_count": "候補数（N 以下）" },
  "戻り値": "0 以上 1 以下の削減率",
  "副作用": "なし",
  "エラー": "std::invalid_argument: N が 0、または候補数が N を超える場合"
} */
double reduction_ratio(std::size_t action_count, std::size_t proposed_count);

/* {
  "責務": "importance_corrected_mean: 引いた行動の標本から、方策 π による期待値を重要度補正付きで推定する",
  "処理": "K 回の引き a_k について (1/K) Σ ρ(a_k) f(a_k) を返す。ρ = π / β",
  "引数": {
    "priors": "正規化済みの方策 π",
    "proposal": "提案分布 β（priors と同じ長さ）",
    "drawn": "引いた行動番号の列（重複を含む）",
    "values": "行動ごとの値 f（長さ N）"
  },
  "戻り値": "推定値。drawn が空なら 0.0",
  "副作用": "なし",
  "エラー": "std::invalid_argument: 長さの不一致、β が正でない行動を引いた場合など。std::out_of_range: 行動番号が範囲外の場合"
} */
double importance_corrected_mean(std::span<const double> priors, std::span<const double> proposal,
                                 std::span<const std::size_t> drawn, std::span<const double> values);

/* {
  "責務": "ProposalSampler: 方策の確率から候補手を決定的に引き、被覆と監査を行う",
  "処理": [
    "1: 事前確率を正規化し、提案分布 β を作る",
    "2: 不確かさから引く回数 k を決め、β から k 回引く（復元抽出）",
    "3: 引いた行動を重複なしで残す",
    "4: 確率 audit_rate で、提案の外から一様に 1 手を監査として選ぶ"
  ],
  "フィールド": {
    "config_": "設定値（生成時に検査済み）",
    "rng_": "決定的な乱数源（seed で初期化する）"
  }
} */
class ProposalSampler {
  public:
    /* {
      "責務": "ProposalSampler: 設定と seed から候補提案器を作る",
      "引数": { "config": "設定値", "seed": "乱数の seed" },
      "戻り値": "提案器",
      "副作用": "なし",
      "エラー": "std::invalid_argument: 設定値が範囲外の場合"
    } */
    ProposalSampler(ProposalConfig config, std::uint64_t seed);

    /* {
      "責務": "propose: 方策の確率と不確かさから、今回の候補集合を作る",
      "処理": [
        "1: priors を正規化し、提案分布 β を作る",
        "2: expanded_k で引く回数を決める",
        "3: β から引き、重複を除いた候補集合を作る",
        "4: audit_rate の確率で提案の外から監査手を選ぶ"
      ],
      "引数": { "priors": "行動番号順の方策の非負の確率", "uncertainty": "現局面の有限の不確かさ" },
      "戻り値": "候補提案の結果",
      "副作用": "乱数源の状態が進む",
      "エラー": "std::invalid_argument: priors または不確かさが不正な場合"
    } */
    [[nodiscard]] Proposal propose(std::span<const double> priors, double uncertainty);

  private:
    ProposalConfig config_;
    std::mt19937_64 rng_;
};

/* {
  "責務": "propose_from: ProposalSource から方策と不確かさを取り出し、提案器に渡す",
  "処理": "source.priors() と source.uncertainty() を取り、sampler.propose へ渡す",
  "引数": { "sampler": "候補提案器", "source": "方策と不確かさの供給元" },
  "戻り値": "候補提案の結果",
  "副作用": "乱数源の状態が進む",
  "エラー": "std::invalid_argument: 供給元の値が不正な場合"
} */
Proposal propose_from(ProposalSampler& sampler, const ProposalSource& source);

} // namespace kadoka::sampled_proposal
