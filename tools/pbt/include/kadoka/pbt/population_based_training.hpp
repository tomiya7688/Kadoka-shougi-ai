#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::pbt {

/* {
  "責務": "HyperparameterSpec: 学習設定1項目の名前と探索範囲を表す",
  "フィールド": "name: 項目名（空でなく、空間内で一意）。min: 下限（0以上）。max: 上限（min以上で有限）",
  "補足": "摂動は値への乗算で行うため、負の範囲は拒否する"
} */
struct HyperparameterSpec {
    std::string name;
    double min = 0.0;
    double max = 0.0;
};

/* {
  "責務": "HyperparameterValue: 個体が持つ学習設定の1項目とその値を表す",
  "フィールド": "name: 項目名。value: 値（有限値で、範囲内）"
} */
struct HyperparameterValue {
    std::string name;
    double value = 0.0;
};

/* {
  "責務": "Member: 個体群の1個体について、学習設定・重みの参照・直近の評価値・世代数を表す",
  "フィールド": "index: 個体番号（0始まり）。hyperparameters: 学習設定（空間と同じ順）。checkpoint_ref: 重みを保存したチェックポイントの参照（空は未作成）。score: 直近の評価値（有限値で、大きいほど良い。nulloptは未評価）。generation: 経過した世代数",
  "補足": "重みの実体は持たず参照だけを扱う。学習本体は未実装（依存: 学習基盤）"
} */
struct Member {
    std::size_t index = 0;
    std::vector<HyperparameterValue> hyperparameters;
    std::string checkpoint_ref;
    std::optional<double> score;
    std::size_t generation = 0;
};

/* {
  "責務": "ExploitDecision: 1組の打ち切りと複製を表す。成績の悪い個体（loser）を成績の良い個体（winner）から継承させる",
  "フィールド": "loser: 打ち切る個体の添字（population内の位置）。winner: 複製元の個体の添字"
} */
struct ExploitDecision {
    std::size_t loser = 0;
    std::size_t winner = 0;
};

/* {
  "責務": "GenerationStep: 1世代の exploit と explore の結果を表す",
  "フィールド": "population: 次の世代の個体群（入力と同じ並び）。decisions: 行った打ち切りと複製の一覧（成績の良い組から順）"
} */
struct GenerationStep {
    std::vector<Member> population;
    std::vector<ExploitDecision> decisions;
};

/* {
  "責務": "validate_space: 学習設定の探索空間が有効か確認する",
  "処理": "1: 空でないことを確認する 2: 名前の空と重複を検査する 3: 範囲が有限で0以上、下限が上限以下かを検査する 4: 範囲の幅が有限かを検査する",
  "引数": "space: 検査する探索空間",
  "戻り値": "なし",
  "エラー": "不正ならinvalid_argument"
} */
void validate_space(std::span<const HyperparameterSpec> space);

/* {
  "責務": "initial_population: 探索空間から個体群を一様な乱数で作る（重みと評価値は未設定）",
  "処理": "1: 空間を検証する 2: 既存の乱数探索（RandomSearchStrategy）で学習設定を抽選する 3: 個体番号と学習設定を詰める",
  "引数": "space: 探索空間 size: 個体数（1以上） seed: 乱数の初期値",
  "戻り値": "population: 個体群（checkpoint_refは空、scoreは未評価、generationは0）",
  "エラー": "空間が不正またはsizeが0ならinvalid_argument"
} */
std::vector<Member> initial_population(std::span<const HyperparameterSpec> space, std::size_t size, std::uint64_t seed);

/* {
  "責務": "select_exploit_pairs: 評価の下位個体と上位個体を組にし、打ち切りと複製の対象を決める",
  "処理": "1: 割合が0以上0.5以下の有限値か確認する 2: 全個体の評価値が有限で設定済みか確認する 3: 評価の高い順に並べ、同点は並び順が先の個体を上位にする 4: 割合に従う件数だけ、下位と上位を先頭・末尾から組にする",
  "引数": "population: 評価済みの個体群 truncation_ratio: 打ち切る割合（0以上0.5以下）",
  "戻り値": "decisions: 組の一覧（評価の良い組から順。件数は floor(個体数 × 割合)）",
  "エラー": "割合が範囲外、または未評価・非有限の評価値があればinvalid_argument",
  "補足": "個体数が少なく件数が0なら空の一覧を返す"
} */
std::vector<ExploitDecision> select_exploit_pairs(std::span<const Member> population, double truncation_ratio);

/* {
  "責務": "explore: 学習設定の各値を0.8倍か1.2倍へ摂動し、範囲内へ収める",
  "処理": "1: 空間と値の名前・順序・範囲を検証する 2: seedから乱数を作る 3: 項目ごとに乱数の最上位ビットで0.8倍か1.2倍を選ぶ 4: 範囲の上限と下限で切り詰める",
  "引数": "values: 摂動の元になる学習設定（空間と同じ順） space: 探索空間 seed: 摂動に使う乱数の初期値",
  "戻り値": "perturbed: 摂動後の学習設定（空間と同じ順）",
  "エラー": "値が空間と合わない、または範囲外・非有限ならinvalid_argument",
  "補足": "値が0の項目は摂動しても0のまま"
} */
std::vector<HyperparameterValue> explore(std::span<const HyperparameterValue> values,
                                         std::span<const HyperparameterSpec> space, std::uint64_t seed);

/* {
  "責務": "run_generation: 評価済みの個体群に対して1世代分の打ち切り・複製・摂動を行う（学習本体は含まない）",
  "処理": "1: 空間と個体を検証する（評価済み・重み参照あり） 2: select_exploit_pairsで組を決める 3: 全個体の世代数を1増やす 4: 下位個体へ上位個体の重み参照と摂動後の学習設定を写し、評価を未設定にする",
  "引数": "population: 評価済みの個体群 space: 探索空間 truncation_ratio: 打ち切る割合（0以上0.5以下） seed: 世代内の摂動に使う乱数の初期値",
  "戻り値": "step: 次の世代の個体群と打ち切り・複製の一覧",
  "副作用": "なし（入力の個体群は変更しない）",
  "エラー": "個体群が空、未評価、重み参照が空、または不正な入力があればinvalid_argument",
  "補足": "重みのファイル複製は学習基盤の役目で、ここでは参照だけを写す（依存: 学習基盤）"
} */
GenerationStep run_generation(std::span<const Member> population, std::span<const HyperparameterSpec> space,
                              double truncation_ratio, std::uint64_t seed);

/* {
  "責務": "derive_seed: 基になる乱数の初期値と添字から、別の乱数の初期値を決定的に作る",
  "処理": "1: 添字を64ビットの混合関数で混ぜる 2: 基の値と混ぜて再度混ぜる",
  "引数": "base: 基になる乱数の初期値 salt: 派生させる添字",
  "戻り値": "seed: 派生した乱数の初期値"
} */
std::uint64_t derive_seed(std::uint64_t base, std::uint64_t salt);

} // namespace kadoka::pbt
