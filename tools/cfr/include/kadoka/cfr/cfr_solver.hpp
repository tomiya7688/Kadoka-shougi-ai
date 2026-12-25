#pragma once

/*
{
  "責務": "不完全情報ゲーム木の上で CFR・CFR+・DCFR を反復し、累積 regret と平均戦略を保持・保存する（Issue #229）",
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "ゲーム木は呼び出し側が GameTree として与える。盤面・合法手の生成は含まない",
    "平均戦略が Nash 均衡へ近づく保証は2人ゼロ和に限る。多人数・一般和の麻雀では、各プレイヤーの regret を独立に更新するだけで、均衡への収束は保証しない",
    "run は乱数を使わない。同じ木・同じ設定・同じ反復回数なら結果は bit 単位で一致する",
    "run_external_sampling と run_outcome_sampling は呼び出し側の std::mt19937_64 を使う。乱数の状態は保存形式に含めない（呼び出し側が所有する）"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::cfr {

/* 保存形式（serialize の出力）のバージョン。形式を変えたら上げる。 */
inline constexpr std::uint32_t kCheckpointSchemaVersion = 1;

/*
{
  "責務": { "GameNodeKind": "ゲーム木の節の種類を表す" },
  "値": {
    "Chance": "確率で子を1つ選ぶ偶然の節（配られた札など）",
    "Decision": "手番のプレイヤーが子（行動）を1つ選ぶ節",
    "Terminal": "終局の節。各プレイヤーの効用を持つ"
  }
}
*/
enum class GameNodeKind { Chance, Decision, Terminal };

/*
{
  "責務": { "GameNode": "ゲーム木の1節を保持する" },
  "フィールド": {
    "kind": "節の種類",
    "player": "Decision の手番プレイヤー（0 始まり）。他の種類では使わない",
    "info_set": "Decision の情報集合の名前。手番から区別できない節は同じ名前にする。空は不可",
    "children": "子節の番号。Decision は行動の番号順、Chance は probabilities と同じ順",
    "probabilities": "Chance で各子を選ぶ確率。子の数と同じ長さで、合計は 1（誤差 1e-9 まで）",
    "utilities": "Terminal で各プレイヤーの効用。プレイヤー数と同じ長さで有限値"
  },
  "補足": [
    "Decision と Chance は子を1つ以上持つこと。Terminal は子を持たないこと",
    "子の番号は親の番号より大きいこと。根を除く各節は親を1つだけ持つこと（木の構造を保証する）"
  ]
}
*/
struct GameNode {
    GameNodeKind kind = GameNodeKind::Terminal;
    std::size_t player = 0;
    std::string info_set;
    std::vector<std::size_t> children;
    std::vector<double> probabilities;
    std::vector<double> utilities;
};

/*
{
  "責務": { "GameTree": "プレイヤー数と節の列を保持する。先頭の節が根" },
  "フィールド": {
    "player_count": "プレイヤー数。2 以上",
    "nodes": "節の列。先頭（番号 0）が根"
  }
}
*/
struct GameTree {
    std::size_t player_count = 0;
    std::vector<GameNode> nodes;
};

/*
{
  "責務": { "CfrVariant": "更新の種類を表す" },
  "値": {
    "Vanilla": "標準の CFR。累積 regret は減衰せず、平均戦略は各反復を同じ重みで足す",
    "Plus": "CFR+。累積 regret を 0 以上に切り上げ、平均戦略は反復番号 t で重み付けする",
    "Discounted": "DCFR。正と負の累積 regret を反復番号の冪で減衰し、平均戦略は t の gamma 乗で重み付けする"
  }
}
*/
enum class CfrVariant { Vanilla, Plus, Discounted };

/*
{
  "責務": { "CfrConfig": "更新の種類と DCFR の係数を保持する" },
  "フィールド": {
    "variant": "更新の種類。既定は Discounted",
    "alpha": "DCFR の正の regret の減衰指数（0 以上。既定 1.5）",
    "beta": "DCFR の負の regret の減衰指数（0 以下。既定 0）",
    "gamma": "DCFR の平均戦略の重み指数（0 以上。既定 2）"
  },
  "補足": [
    "既定値は Brown と Sandholm の論文（arXiv:1809.04040）の推奨値 DCFR(3/2, 0, 2) で、論文の値をそのまま使う",
    "alpha・beta・gamma は variant が Discounted のときだけ使う"
  ]
}
*/
struct CfrConfig {
    CfrVariant variant = CfrVariant::Discounted;
    double alpha = 1.5;
    double beta = 0.0;
    double gamma = 2.0;
};

/*
{
  "責務": { "CfrSolver": "ゲーム木の情報集合ごとに累積 regret と戦略の和を保持し、反復で更新する" },
  "処理": [
    "反復ごとに、情報集合の現在の戦略を regret から regret matching で作る",
    "プレイヤーごとに木を1回たどり、自分の情報集合の瞬間 regret と戦略の寄与を集める",
    "反復の終わりに、variant に応じて累積 regret と戦略の和を更新する"
  ],
  "フィールド": {
    "tree_": "検査済みのゲーム木",
    "config_": "更新の種類と係数",
    "iteration_": "完了した反復数 t（1 から数える）",
    "info_sets_": "情報集合ごとの名前・手番・行動数・累積 regret・戦略の和",
    "index_by_name_": "情報集合の名前から info_sets_ の番号への対応",
    "node_info_set_": "節ごとの情報集合番号（Decision 以外は kNoInfoSet 相当の値）",
    "sigma_": "反復の初めに作った現在の戦略（情報集合ごと）",
    "pending_regret_・pending_strategy_": "反復中に集める瞬間 regret と戦略の寄与。反復の終わりに使って空にする"
  },
  "補足": [
    "情報集合の全ての節の寄与を合計して1回だけ更新する（同時更新）",
    "木のたどりは根から葉への再帰で、深さの分だけ再帰する"
  ]
}
*/
class CfrSolver {
  public:
    /*
    {
      "責務": { "CfrSolver": "木と設定を検査し、情報集合ごとの regret と戦略の和を0で作る" },
      "処理": [
        "設定の範囲（alpha・beta・gamma）を検査する",
        "木の構造（子の番号・親の数・確率の合計・効用の長さ）を検査する",
        "同じ名前の情報集合は手番と行動数が一致することを検査し、番号を付ける"
      ],
      "引数": { "tree": "検査するゲーム木", "config": "更新の種類と係数" },
      "エラー": { "std::invalid_argument": "木の構造・確率・効用・情報集合の不整合、または設定が範囲外" }
    }
    */
    explicit CfrSolver(GameTree tree, CfrConfig config = {});

    /*
    {
      "責務": { "run": "反復を指定回数だけ進め、regret と戦略の和を更新する" },
      "処理": [
        "反復ごとに t を1増やし、現在の戦略を regret から作る",
        "各プレイヤーについて木を1回たどり、瞬間 regret と戦略の寄与を集める",
        "variant に応じて累積 regret を更新し、戦略の和へ反復の重みを掛けて加える"
      ],
      "引数": { "iterations": "進める反復の回数" },
      "副作用": { "状態": "iteration_・info_sets_ の regret と戦略の和が更新される" }
    }
    */
    void run(std::size_t iterations);

    /*
    {
      "責務": { "run_external_sampling": "外部サンプリングの MCCFR で反復を指定回数だけ進める（手番以外の行動と機会の節は乱数で1つ選ぶ）" },
      "処理": [
        "反復ごとに t を1増やし、現在の戦略を regret から作る（run と同じ）",
        "プレイヤーごとに1回の標本の木をたどる。自分の手番は全行動をたどり、相手と機会の節は乱数で1つ選ぶ",
        "自分の手番では瞬間 regret（v(a) − v）と、到達確率と標本の確率で割った戦略の寄与を集める",
        "反復の終わりに run と同じ式で累積 regret と戦略の和を更新する"
      ],
      "引数": {
        "iterations": "進める反復の回数",
        "rng": "標本の選択に使う乱数生成器。呼び出し側が所有し、シードも呼び出し側が決める。状態は進む"
      },
      "副作用": { "状態": "iteration_・info_sets_ の regret と戦略の和が更新される。rng の状態が進む" },
      "補足": [
        "標本の確率は [0,1) の一様乱数を mt19937_64 の出力から作る（標準ライブラリの分布クラスは実装依存のため使わない）",
        "1反復の期待値は run と一致する（不偏）。戦略の寄与は、自分の到達確率を標本の確率 q（機会と相手の確率の積）で割って補正する",
        "相手と機会の節は標本で1つ選ぶため、regret の瞬間値は補正なしで v(a) − v を使う（q が π_{-i} と一致するため）",
        "3人以上の一般和での収束は保証しない（CFR と同じ）"
      ]
    }
    */
    void run_external_sampling(std::size_t iterations, std::mt19937_64& rng);

    /*
    {
      "責務": { "run_outcome_sampling": "結果サンプリングの MCCFR で反復を指定回数だけ進める（全ての節で行動を1つ選び、終端までの1本の経路だけをたどる）" },
      "処理": [
        "反復ごとに t を1増やし、現在の戦略を regret から作る（run と同じ）",
        "プレイヤーごとに終端までの経路を1本たどる。自分の手番は ε の一様分布と現在の戦略の混合で、相手と機会の節は元の確率で選ぶ",
        "自分の手番では、選んだ確率で補正した瞬間 regret と、到達確率を標本の確率で割った戦略の寄与を集める",
        "反復の終わりに run と同じ式で累積 regret と戦略の和を更新する"
      ],
      "引数": {
        "iterations": "進める反復の回数",
        "epsilon": "自分の手番で一様分布を混ぜる割合。0 より大きく 1 以下。呼び出し側が決め、既定値は持たない",
        "rng": "標本の選択に使う乱数生成器。呼び出し側が所有し、シードも呼び出し側が決める。状態は進む"
      },
      "副作用": { "状態": "iteration_・info_sets_ の regret と戦略の和が更新される。rng の状態が進む" },
      "エラー": { "std::invalid_argument": "epsilon が範囲外（状態と rng は変えない）" },
      "補足": [
        "epsilon を0にすると、現在の戦略の確率が0の行動を一度も試せないため拒否する",
        "3人以上の一般和での収束は保証しない（CFR と同じ）"
      ]
    }
    */
    void run_outcome_sampling(std::size_t iterations, double epsilon, std::mt19937_64& rng);

    /*
    {
      "責務": { "iterations": "完了した反復数を返す" },
      "戻り値": { "count": "完了した反復数 t" }
    }
    */
    [[nodiscard]] std::uint64_t iterations() const noexcept;

    /*
    {
      "責務": { "info_set_count": "情報集合の数を返す" },
      "戻り値": { "count": "木にある情報集合の数" }
    }
    */
    [[nodiscard]] std::size_t info_set_count() const noexcept;

    /*
    {
      "責務": { "average_strategy": "情報集合の平均戦略（戦略の和の正規化）を返す" },
      "処理": ["名前から情報集合を探す", "戦略の和を合計で割る。合計が0なら一様分布にする"],
      "引数": { "info_set": "情報集合の名前" },
      "戻り値": { "strategy": "行動ごとの確率。合計は1" },
      "エラー": { "std::invalid_argument": "名前の情報集合が木に無い" }
    }
    */
    [[nodiscard]] std::vector<double> average_strategy(const std::string& info_set) const;

    /*
    {
      "責務": { "current_strategy": "情報集合の現在の戦略（累積 regret の regret matching）を返す" },
      "引数": { "info_set": "情報集合の名前" },
      "戻り値": { "strategy": "行動ごとの確率。合計は1" },
      "エラー": { "std::invalid_argument": "名前の情報集合が木に無い" }
    }
    */
    [[nodiscard]] std::vector<double> current_strategy(const std::string& info_set) const;

    /*
    {
      "責務": { "regret_sums": "情報集合の累積 regret を行動ごとに返す" },
      "引数": { "info_set": "情報集合の名前" },
      "戻り値": { "regret": "行動ごとの累積 regret。CFR+ では0以上" },
      "エラー": { "std::invalid_argument": "名前の情報集合が木に無い" }
    }
    */
    [[nodiscard]] std::vector<double> regret_sums(const std::string& info_set) const;

    /*
    {
      "責務": { "average_expected_utility": "平均戦略の組で木をたどった各プレイヤーの期待効用を返す" },
      "処理": ["根から葉へ再帰し、機会の節は確率で、手番の節は平均戦略で重み付けして合計する"],
      "戻り値": { "utility": "プレイヤーごとの期待効用（プレイヤー数と同じ長さ）" },
      "補足": ["2人ゼロ和では、先手の値が0に近づくことが均衡の目安になる。一般和では目安にならない"]
    }
    */
    [[nodiscard]] std::vector<double> average_expected_utility() const;

    /*
    {
      "責務": { "serialize": "累積 regret・戦略の和・反復数を文字列の保存形式へ書き出す" },
      "処理": [
        "先頭行に保存形式のバージョン、次の行に設定、反復数、情報集合の数を書く",
        "情報集合ごとに名前（長さつき）・手番・行動数・regret・戦略の和を書く"
      ],
      "戻り値": { "text": "保存形式の文字列。数値は round-trip できる桁数で書く" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "deserialize": "serialize の出力を読み、同じ木・同じ設定の状態へ戻す" },
      "処理": [
        "バージョン・設定・情報集合の名前・手番・行動数が現在の木と一致するか確かめる",
        "全て読めてから状態を置き換える（途中で失敗した場合は状態を変えない）"
      ],
      "引数": { "text": "serialize が書いた文字列" },
      "副作用": { "状態": "成功した場合のみ iteration_・regret・戦略の和を置き換える" },
      "エラー": { "std::invalid_argument": "形式・設定・木の情報集合が一致しない、または数値が壊れている" }
    }
    */
    void deserialize(const std::string& text);

  private:
    /*
    {
      "責務": { "InfoSet": "情報集合1つ分の名前・手番・行動数・累積 regret・戦略の和を保持する" },
      "フィールド": {
        "name": "情報集合の名前",
        "player": "手番のプレイヤー",
        "actions": "行動数",
        "regret": "行動ごとの累積 regret",
        "strategy_sum": "行動ごとの戦略の和（反復の重み付き）"
      }
    }
    */
    struct InfoSet {
        std::string name;
        std::size_t player = 0;
        std::size_t actions = 0;
        std::vector<double> regret;
        std::vector<double> strategy_sum;
    };

    /*
    {
      "責務": { "walk": "節から木をたどり、traverser から見た期待効用を返し、traverser の情報集合の寄与を集める" },
      "処理": [
        "終端は traverser の効用を返す",
        "機会の節は確率で子を重み付けして合計する。reach の機会の枠に確率を掛けて渡す",
        "手番の節は現在の戦略で子を重み付けし、手番が traverser なら regret と戦略の寄与を集める"
      ],
      "引数": {
        "node_index": "たどる節の番号",
        "traverser": "今回 regret を更新するプレイヤー",
        "reach": "各プレイヤーと機会の到達確率（機会の枠は末尾）。たどる間に掛けて戻す"
      },
      "戻り値": { "value": "traverser から見た、この節以下の期待効用（現在の戦略）" },
      "補足": ["寄与は pending_regret_・pending_strategy_ に加算する。木の状態は変えない"]
    }
    */
    double walk(std::size_t node_index, std::size_t traverser, std::vector<double>& reach);

    /*
    {
      "責務": { "begin_iteration": "反復の初めに、現在の戦略を regret から作り、寄与の集計を0にする" },
      "副作用": { "状態": "sigma_・pending_regret_・pending_strategy_ を更新する" }
    }
    */
    void begin_iteration();

    /*
    {
      "責務": { "apply_pending": "反復の終わりに、集めた寄与で累積 regret と戦略の和を variant に応じて更新する" },
      "処理": ["run と同じ式で、regret の減衰・瞬間 regret の加算と、戦略の和への重み付けの加算を行う"],
      "引数": { "t": "今回の反復番号（1から数える）" },
      "副作用": { "状態": "info_sets_ の regret と strategy_sum を更新する" }
    }
    */
    void apply_pending(double t);

    /*
    {
      "責務": { "sample_walk": "外部サンプリングの標本の木を1回たどり、traverser から見た値を返し、traverser の寄与を集める" },
      "処理": [
        "終端は traverser の効用を返す",
        "機会の節は乱数で子を1つ選び、標本の確率 sampling に掛ける",
        "traverser 以外の手番は、現在の戦略で行動を1つ選び、選んだ確率を sampling に掛ける（reach は変えない）",
        "traverser の手番は全行動をたどり、regret の瞬間値と、reach・sampling で割った戦略の寄与を集める"
      ],
      "引数": {
        "node_index": "たどる節の番号",
        "traverser": "今回 regret を更新するプレイヤー",
        "reach": "traverser 自身の到達確率（traverser の行動の積）。子へは行動の確率を掛けて渡す",
        "sampling": "機会と相手の標本の確率の積（この節に至る標本の確率 q）。子へは選んだ確率を掛けて渡す",
        "rng": "標本の選択に使う乱数生成器"
      },
      "戻り値": { "value": "traverser から見た、この節以下の標本による期待効用の推定値" },
      "副作用": { "状態": "pending_regret_・pending_strategy_ に加算する。木の状態は変えない" }
    }
    */
    double sample_walk(std::size_t node_index, std::size_t traverser, double reach, double sampling,
                       std::mt19937_64& rng);

    /*
    {
      "責務": { "outcome_walk": "結果サンプリングの経路を1本たどり、traverser から見た値の推定値を返し、traverser の寄与を集める" },
      "処理": [
        "終端は traverser の効用を返す",
        "機会の節と相手の手番は元の確率で子を1つ選び、選んだ確率を sampling に掛けて、子の値をそのまま返す",
        "traverser の手番は混合分布で行動を1つ選ぶ。選んだ行動の値は子の値を選んだ確率で割り、他の行動の値は0とする",
        "瞬間 regret は自分の標本の確率 own_sampling で割り、戦略の寄与は reach を sampling で割って集める"
      ],
      "引数": {
        "node_index": "たどる節の番号",
        "traverser": "今回 regret を更新するプレイヤー",
        "epsilon": "自分の手番で一様分布を混ぜる割合",
        "reach": "traverser 自身の到達確率（現在の戦略の確率の積）",
        "own_sampling": "traverser の手番で選んだ確率の積",
        "sampling": "この節に至る標本の確率 q（機会・相手・自分の全ての選択の積）",
        "rng": "標本の選択に使う乱数生成器"
      },
      "戻り値": { "value": "traverser から見た、この節以下の現在の戦略の期待効用の推定値" },
      "副作用": { "状態": "pending_regret_・pending_strategy_ に加算する。木の状態は変えない" }
    }
    */
    double outcome_walk(std::size_t node_index, std::size_t traverser, double epsilon, double reach,
                        double own_sampling, double sampling, std::mt19937_64& rng);

    /*
    {
      "責務": { "average_walk": "平均戦略の組で節以下の期待効用を各プレイヤーについて返す" },
      "引数": { "node_index": "たどる節の番号" },
      "戻り値": { "utility": "プレイヤーごとの期待効用" }
    }
    */
    [[nodiscard]] std::vector<double> average_walk(std::size_t node_index) const;

    /*
    {
      "責務": { "find_info_set": "情報集合の名前から番号を探す" },
      "引数": { "info_set": "情報集合の名前" },
      "戻り値": { "index": "info_sets_ の番号" },
      "エラー": { "std::invalid_argument": "名前が木に無い" }
    }
    */
    [[nodiscard]] std::size_t find_info_set(const std::string& info_set) const;

    GameTree tree_;
    CfrConfig config_;
    std::uint64_t iteration_ = 0;
    std::vector<InfoSet> info_sets_;
    std::unordered_map<std::string, std::size_t> index_by_name_;
    std::vector<std::size_t> node_info_set_;
    std::vector<std::vector<double>> sigma_;
    std::vector<std::vector<double>> pending_regret_;
    std::vector<std::vector<double>> pending_strategy_;
};

} /* namespace kadoka::cfr */
