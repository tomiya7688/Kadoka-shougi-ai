#pragma once

// {
//   責務: [ML評価と手書き評価などの複数の評価値を、候補手1つ分のスコアへ統合する交換可能なFusionを提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::score_fusion {

// {
//   責務: [FusionInput: 1つの評価成分（ML・手書き等）の値と、統合時の重みと信頼度を保持する],
//   フィールド: [value: 評価値（有限値。無ければ欠損として扱う）] [scale: 正規化のための尺度（正の有限値。value/scaleで正規化する）]
//              [weight: 成分の重み（0以上の有限値）] [confidence: 信頼度（0以上1以下の有限値。重みに掛ける）]
// }
struct FusionInput {
    std::optional<double> value;
    double scale = 1.0;      // 仮の値（#73）: 尺度の既定値。決め方は未定のため、呼び出し側が指定する
    double weight = 1.0;     // 仮の値（#73）: 重みの既定値。固定値か学習・実測かは未定
    double confidence = 1.0; // 仮の値（#73）: 信頼度の既定値。出どころは未定
};

// {
//   責務: [ScoreFusion: 複数の成分の評価を1つのスコアへ統合する共通インターフェース],
//   処理: [1: 成分を検証する] [2: 欠損を除いて統合する] [3: 統合できなければnullopt]
// }
class ScoreFusion {
  public:
    // {
    //   責務: [~ScoreFusion: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~ScoreFusion() = default;

    // {
    //   責務: [name: 統合方式の表示名を返す],
    //   戻り値: [name: 方式の名前]
    // }
    [[nodiscard]] virtual std::string name() const = 0;

    // {
    //   責務: [fuse: 成分の評価を1つのスコアへ統合する],
    //   引数: [inputs: 成分の評価の列（欠損を含んでよい）],
    //   戻り値: [score: 統合したスコア。使える成分が無ければ nullopt],
    //   エラー: [尺度・重み・信頼度・評価値が不正ならinvalid_argument]
    // }
    [[nodiscard]] virtual std::optional<double> fuse(std::span<const FusionInput> inputs) const = 0;
};

// {
//   責務: [WeightedFusion: 正規化した評価の、重みと信頼度を掛けた加重平均を返す（参照実装）],
//   処理: [1: 欠損の成分を外す] [2: 各成分の値を尺度で割る] [3: 有効重み（重み×信頼度）で加重平均する],
//   フィールド: [なし（状態を持たない）]
// }
class WeightedFusion final : public ScoreFusion {
  public:
    // {
    //   責務: [name: 統合方式の表示名を返す],
    //   戻り値: [name: "weighted"]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [fuse: 欠損を除いた有効重みの加重平均を返す],
    //   処理: [1: 各成分を検証する] [2: 欠損を外す] [3: 有効重みの合計が0なら nullopt を返す] [4: 加重平均を返す],
    //   引数: [inputs: 成分の評価の列],
    //   戻り値: [score: 加重平均。使える成分が無ければ nullopt],
    //   エラー: [尺度・重み・信頼度・評価値が不正ならinvalid_argument]
    // }
    [[nodiscard]] std::optional<double> fuse(std::span<const FusionInput> inputs) const override;
};

/*
{
  "責務": { "FusionRecord": "1候補の統合結果と、どの成分を使い・欠損で外したかの記録を保持する" },
  "フィールド": {
    "score": "統合スコア。使える成分が無ければ nullopt",
    "used_count": "統合に使った成分数（欠損でない成分の数）",
    "missing_count": "欠損で外した成分数",
    "effective_weight_sum": "使った成分の有効重み（重み×信頼度）の合計"
  },
  "処理": ["統合結果を持つ", "使った成分と欠損の数を持つ", "有効重みの合計を持つ"]
}
*/
struct FusionRecord {
    std::optional<double> score;
    std::size_t used_count = 0;
    std::size_t missing_count = 0;
    double effective_weight_sum = 0.0;
};

/*
{
  "責務": { "fuse_recorded": "任意の統合方式で統合し、成分の使用と欠損の記録を同じ結果にまとめる" },
  "処理": [
    "統合方式で成分を統合し、不正な成分はここで拒否する",
    "欠損でない成分を数え、有効重みの合計を求める",
    "欠損の成分を数える"
  ],
  "引数": {
    "fusion": "統合方式（ScoreFusion の実装）",
    "inputs": "成分の評価の列（欠損を含んでよい）"
  },
  "戻り値": { "record": "統合スコアと使用・欠損の記録" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "尺度・重み・信頼度・評価値が不正なとき（統合方式の規則に従う）" }
}
*/
[[nodiscard]] FusionRecord fuse_recorded(const ScoreFusion& fusion, std::span<const FusionInput> inputs);

/*
{
  "責務": { "ComponentScorer": "呼び出し側が候補1手から成分1つ分の評価を作るために差し込む関数型。評価器の実体はここに含めない" },
  "引数": { "candidate": "評価する候補手（Candidate 型）" },
  "戻り値": { "input": "成分の評価。評価器が無い、または値が無いときは value を nullopt にする" }
}
*/
template <typename Candidate> using ComponentScorer = std::function<FusionInput(const Candidate& candidate)>;

/*
{
  "責務": { "fuse_candidates": "候補手ごとに、差し込まれた成分の評価を集めて統合し、候補手ごとの記録を返す" },
  "処理": [
    "候補手を順に取り出す",
    "各 ComponentScorer で成分の評価を作る",
    "成分の評価を fuse_recorded で統合し、記録に加える"
  ],
  "引数": {
    "fusion": "統合方式（ScoreFusion の実装）",
    "candidates": "評価する候補手の列",
    "scorers": "成分ごとの評価関数の列（空の関数を含んではならない）"
  },
  "戻り値": { "records": "候補手と同じ順の統合結果と記録の列" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "空の ComponentScorer が含まれるとき、または成分が不正なとき" }
}
*/
template <typename Candidate>
[[nodiscard]] std::vector<FusionRecord> fuse_candidates(const ScoreFusion& fusion,
                                                        std::span<const Candidate> candidates,
                                                        std::span<const ComponentScorer<Candidate>> scorers) {
    for (const auto& scorer : scorers) {
        if (!scorer)
            throw std::invalid_argument("component scorer must not be empty");
    }
    std::vector<FusionRecord> records;
    records.reserve(candidates.size());
    std::vector<FusionInput> inputs;
    inputs.reserve(scorers.size());
    for (const auto& candidate : candidates) {
        inputs.clear();
        for (const auto& scorer : scorers)
            inputs.push_back(scorer(candidate));
        records.push_back(fuse_recorded(fusion, inputs));
    }
    return records;
}

} // namespace kadoka::score_fusion
