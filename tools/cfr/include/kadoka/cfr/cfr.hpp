#pragma once

/* {
  "責務": "不完全情報ゲーム用の tabular CFR family（CFR・CFR+・Discounted CFR）を提供する。小規模な展開型ゲーム木の上で、情報集合ごとの regret と平均戦略（average strategy）を保存しながら regret 最小化を繰り返す（#229）",
  "依存": [
    "標準ライブラリのみ"
  ],
  "注意": "多人数・一般和のゲームでは、平均戦略が均衡に収束する保証はない。2人零和の理論をそのまま適用しない。本モジュールは各プレイヤーの regret 最小化と平均戦略の保存だけを行い、均衡からの距離（exploitability）は計算しない"
} */

#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

namespace kadoka::cfr {

/* {
  "責務": "展開型ゲーム木の節の種類を表す",
  "値": {
    "Terminal": "終局。各プレイヤーの利得を持つ",
    "Chance": "確率的な出来事。子ごとの確率を持つ",
    "Player": "手番のプレイヤーが行動を選ぶ節。情報集合を持つ"
  }
} */
enum class NodeKind { Terminal, Chance, Player };

/* {
  "責務": "GameNode: 展開型ゲーム木の1節を保持する",
  "処理": [
    "種類ごとに使う欄が決まる。使わない欄は空または既定値のままにする"
  ],
  "フィールド": {
    "kind": "節の種類",
    "utility": "Terminal のみ。プレイヤーごとの利得（添字はプレイヤー番号）",
    "player": "Player のみ。行動を選ぶプレイヤー番号（0始まり）",
    "info_set": "Player のみ。情報集合の番号（0始まり、同じ番号は同じ情報集合）",
    "children": "子節の番号。行動の添字は子の添字と一致する",
    "probabilities": "Chance のみ。子ごとの確率（和は1）"
  }
} */
struct GameNode {
    NodeKind kind = NodeKind::Terminal;
    std::vector<double> utility{};
    int player = -1;
    int info_set = -1;
    std::vector<int> children{};
    std::vector<double> probabilities{};
};

/* {
  "責務": "GameTree: 小規模な展開型不完全情報ゲームの木を組み立て、構造を検査して保持する。ゲームのルールは持たず、利得・確率・情報集合を与えられた通りに扱う",
  "処理": [
    "子を先に作り、親を後から作る（子の番号は既存の節を指す）",
    "情報集合ごとに行動数と所有プレイヤーを固定し、食い違いを拒否する",
    "validate で根・親の数・到達可能性を検査する（完全記憶や同一性の検査は行わない）"
  ],
  "フィールド": {
    "num_players_": "プレイヤー数（1以上）",
    "root_": "根の節の番号（未設定は -1）",
    "nodes_": "全ての節",
    "info_owner_": "情報集合ごとの所有プレイヤー（未使用は -1）",
    "info_actions_": "情報集合ごとの行動数"
  },
  "副作用": "節と情報集合の登録を内部に保持する",
  "エラー": "範囲外の番号、確率の不正、利得の不正、行動数の食い違いは invalid_argument"
} */
class GameTree {
  public:
    /* {
      "責務": "プレイヤー数を指定して空のゲーム木を作る",
      "処理": ["1: プレイヤー数が1以上かを検査する"],
      "引数": {"num_players": "プレイヤー数（1以上）"},
      "戻り値": {},
      "副作用": "なし",
      "エラー": "1未満は invalid_argument"
    } */
    explicit GameTree(int num_players);

    /* {
      "責務": "終局の節を追加する",
      "処理": [
        "1: 利得の個数がプレイヤー数と一致するかを検査する",
        "2: 利得が有限かを検査する",
        "3: 節を末尾に追加し、その番号を返す"
      ],
      "引数": {"utility": "プレイヤーごとの利得"},
      "戻り値": {"node": "追加した節の番号"},
      "副作用": "節を追加する",
      "エラー": "個数の不一致・非有限の利得は invalid_argument"
    } */
    int add_terminal(std::vector<double> utility);

    /* {
      "責務": "確率的な出来事の節を追加する",
      "処理": [
        "1: 子と確率の個数が一致し、子が既存かを検査する",
        "2: 確率が0以上の有限値で、和が1（許容誤差 1e-9）かを検査する",
        "3: 節を末尾に追加し、その番号を返す"
      ],
      "引数": {
        "children": "子節の番号（1つ以上）",
        "probabilities": "子ごとの確率"
      },
      "戻り値": {"node": "追加した節の番号"},
      "副作用": "節を追加する",
      "エラー": "不正な確率・番号は invalid_argument"
    } */
    int add_chance(std::vector<int> children, std::vector<double> probabilities);

    /* {
      "責務": "手番のプレイヤーの節（情報集合つき）を追加する",
      "処理": [
        "1: プレイヤー番号の範囲と子の存在を検査する",
        "2: 情報集合の所有者と行動数が既存の登録と一致するかを検査し、未登録なら登録する",
        "3: 節を末尾に追加し、その番号を返す"
      ],
      "引数": {
        "player": "行動を選ぶプレイヤー番号（0始まり）",
        "info_set": "情報集合の番号（0以上）",
        "children": "行動ごとの子節の番号。添字が行動の番号になる（1つ以上）"
      },
      "戻り値": {"node": "追加した節の番号"},
      "副作用": "節と情報集合の登録を追加する",
      "エラー": "所有者・行動数の食い違いは invalid_argument"
    } */
    int add_player_node(int player, int info_set, std::vector<int> children);

    /* {
      "責務": "ゲーム木の根を設定する",
      "処理": ["1: 番号が既存の節かを検査する", "2: 根として記録する"],
      "引数": {"node": "根の節の番号"},
      "戻り値": {},
      "副作用": "根を置き換える",
      "エラー": "範囲外の番号は invalid_argument"
    } */
    void set_root(int node);

    /* {
      "責務": "木の構造を検査する（根の設定、親の数、全節の到達可能性）",
      "処理": [
        "1: 根が設定され、他の節の子になっていないかを検査する",
        "2: 根以外の全節の親がちょうど1つかを検査する",
        "3: 根から全節に到達できるかを検査する"
      ],
      "引数": {},
      "戻り値": {},
      "副作用": "なし",
      "エラー": "不正な構造は invalid_argument"
    } */
    void validate() const;

    /* {
      "責務": "番号で節を取り出す",
      "処理": ["1: 番号が範囲内かを検査する", "2: 節への参照を返す"],
      "引数": {"id": "節の番号"},
      "戻り値": {"node": "節への参照"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    const GameNode& node(int id) const;

    /* {
      "責務": "根の番号を返す",
      "処理": ["1: 根が未設定なら -1 を返す"],
      "引数": {},
      "戻り値": {"root": "根の番号"},
      "副作用": "なし",
      "エラー": "なし"
    } */
    int root() const;

    /* {
      "責務": "プレイヤー数を返す",
      "処理": ["1: 保持している値を返す"],
      "引数": {},
      "戻り値": {"num_players": "プレイヤー数"},
      "副作用": "なし",
      "エラー": "なし"
    } */
    int num_players() const;

    /* {
      "責務": "情報集合の数（最大の番号 + 1）を返す",
      "処理": ["1: 登録された情報集合の数を返す"],
      "引数": {},
      "戻り値": {"count": "情報集合の数"},
      "副作用": "なし",
      "エラー": "なし"
    } */
    int num_info_sets() const;

    /* {
      "責務": "情報集合の行動数を返す",
      "処理": ["1: 番号が範囲内かを検査する", "2: 登録された行動数を返す（未使用は 0）"],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"count": "行動数"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    int num_actions(int info_set) const;

    /* {
      "責務": "情報集合を所有するプレイヤーを返す",
      "処理": ["1: 番号が範囲内かを検査する", "2: 所有プレイヤーを返す（未使用は -1）"],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"player": "所有プレイヤー番号"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    int owner(int info_set) const;

  private:
    int num_players_;
    int root_ = -1;
    std::vector<GameNode> nodes_{};
    std::vector<int> info_owner_{};
    std::vector<int> info_actions_{};
};

/* {
  "責務": "CFR の変種を表す",
  "値": {
    "Cfr": "通常の CFR。regret に下限をつけず、平均戦略は一様に重みをつける",
    "CfrPlus": "CFR+。累積 regret を0で下から抑え、平均戦略は反復番号で重みをつける",
    "Dcfr": "Discounted CFR。反復ごとに正と負の regret と平均戦略を割り引く"
  }
} */
enum class Variant { Cfr, CfrPlus, Dcfr };

/* {
  "責務": "Discounted CFR の割引指数を保持する（Brown & Sandholm の既定値は alpha=1.5, beta=0.5, gamma=2）",
  "フィールド": {
    "alpha": "正の regret の割引指数。反復 t の係数は t^alpha / (t^alpha + 1)",
    "beta": "負の regret の割引指数。反復 t の係数は t^beta / (t^beta + 1)",
    "gamma": "平均戦略の割引指数。反復 t の係数は (t / (t + 1))^gamma"
  }
} */
struct DcfrParams {
    double alpha = 1.5;
    double beta = 0.5;
    double gamma = 2.0;
};

/* {
  "責務": "CFR 系の解法の設定を保持する",
  "フィールド": {
    "variant": "CFR の変種",
    "dcfr": "Dcfr のときだけ使う割引指数"
  }
} */
struct CfrOptions {
    Variant variant = Variant::Cfr;
    DcfrParams dcfr{};
};

/* {
  "責務": "CfrSolver: 1つのゲーム木について、CFR 系の regret 最小化を反復し、情報集合ごとの regret と平均戦略を保存する",
  "処理": [
    "反復ごとに、各プレイヤーについて木を1回たどり、そのプレイヤーの情報集合の regret を更新する",
    "現在の戦略は regret matching（正の regret の比例配分、全て0なら一様）で作る",
    "平均戦略は到達確率つきの戦略の和を正規化して得る"
  ],
  "フィールド": {
    "tree_": "解く対象のゲーム木（構築時にコピーし、検査済み）",
    "options_": "CFR 系の設定",
    "iterations_": "これまでの反復数",
    "regret_": "情報集合ごとの累積 regret",
    "strategy_sum_": "情報集合ごとの平均戦略の重み付き和",
    "pending_": "1回のたどりで集めた regret の増分（たどりの後に適用する）"
  },
  "副作用": "run は内部の regret と平均戦略の和を更新する",
  "注意": "プレイヤーごとの更新は順に行う（交互更新）。多人数・一般和では均衡への収束を保証しない"
} */
class CfrSolver {
  public:
    /* {
      "責務": "ゲーム木と設定を受け取り、解法を準備する",
      "処理": [
        "1: ゲーム木の構造を検査する",
        "2: 割引指数が有限かつ0以上かを検査する",
        "3: 情報集合ごとに regret・平均戦略・増分の領域を0で確保する"
      ],
      "引数": {
        "tree": "解く対象のゲーム木（コピーされる）",
        "options": "CFR 系の設定"
      },
      "戻り値": {},
      "副作用": "木をコピーして保持する",
      "エラー": "木の不正・不正な割引指数は invalid_argument"
    } */
    explicit CfrSolver(const GameTree& tree, CfrOptions options = {});

    /* {
      "責務": "指定した回数だけ反復する",
      "処理": [
        "1: 回数が0以上かを検査する",
        "2: 各反復で、Dcfr なら割引を適用する",
        "3: 各プレイヤーについて木をたどり、増分を集めて regret を適用する（CfrPlus は0で下から抑える）",
        "4: 反復数を1増やす"
      ],
      "引数": {"iterations": "反復回数（0以上）"},
      "戻り値": {},
      "副作用": "regret と平均戦略の和を更新する。反復数は累積する",
      "エラー": "負の回数は invalid_argument"
    } */
    void run(int iterations);

    /* {
      "責務": "これまでの反復数を返す",
      "処理": ["1: 保持している値を返す"],
      "引数": {},
      "戻り値": {"iterations": "反復数"},
      "副作用": "なし",
      "エラー": "なし"
    } */
    int iterations() const;

    /* {
      "責務": "情報集合の現在の戦略（regret matching）を返す",
      "処理": [
        "1: 情報集合の番号を検査する",
        "2: 正の regret の比例配分を返す（合計が0なら一様）"
      ],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"strategy": "行動ごとの確率（和は1）"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    std::vector<double> current_strategy(int info_set) const;

    /* {
      "責務": "情報集合の平均戦略を返す",
      "処理": [
        "1: 情報集合の番号を検査する",
        "2: 平均戦略の和を正規化して返す（和が0なら一様）"
      ],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"strategy": "行動ごとの確率（和は1）"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    std::vector<double> average_strategy(int info_set) const;

    /* {
      "責務": "情報集合の累積 regret を返す（保存された値をそのまま見せる）",
      "処理": ["1: 情報集合の番号を検査する", "2: 参照を返す"],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"regret": "行動ごとの累積 regret"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    const std::vector<double>& regret(int info_set) const;

    /* {
      "責務": "情報集合の平均戦略の重み付き和を返す（保存された値をそのまま見せる）",
      "処理": ["1: 情報集合の番号を検査する", "2: 参照を返す"],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"strategy_sum": "行動ごとの重み付き和"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    const std::vector<double>& strategy_sum(int info_set) const;

    /* {
      "責務": "平均戦略の組で、指定したプレイヤーの期待利得を返す",
      "処理": [
        "1: プレイヤー番号を検査する",
        "2: 木を根からたどり、情報集合ごとの平均戦略で確率的に行動して期待利得を計算する"
      ],
      "引数": {"player": "プレイヤー番号"},
      "戻り値": {"value": "期待利得"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    double average_value(int player) const;

  private:
    /* {
      "責務": "1回のたどりで、指定したプレイヤーの counterfactual な値を計算し、増分と平均戦略の和を集める",
      "処理": [
        "1: 終局は指定プレイヤーの利得を返す",
        "2: 偶然の節は確率で重み付けした子の値の和を返す",
        "3: 指定プレイヤーの手番では、行動ごとの値から節の値と regret の増分（対戦相手の到達確率で重み付け）を求め、平均戦略の和を更新する",
        "4: 他のプレイヤーの手番では、現在の戦略で重み付けした値を返す"
      ],
      "引数": {
        "node_id": "たどる節の番号",
        "player": "更新対象のプレイヤー番号",
        "reach": "プレイヤーごとの到達確率（末尾の要素は偶然の到達確率）",
        "avg_weight": "この反復で平均戦略に加える重み"
      },
      "戻り値": {"value": "指定プレイヤーの期待利得"},
      "副作用": "pending_ と strategy_sum_ を更新する",
      "エラー": "木の不整合は範囲外例外"
    } */
    double walk(int node_id, int player, const std::vector<double>& reach, double avg_weight);

    /* {
      "責務": "平均戦略の組で、節以下の指定プレイヤーの期待利得を計算する",
      "処理": ["1: 終局は利得を返す", "2: 偶然の節と手番の節は確率で重み付けした子の値の和を返す"],
      "引数": {"node_id": "節の番号", "player": "プレイヤー番号"},
      "戻り値": {"value": "期待利得"},
      "副作用": "なし",
      "エラー": "なし"
    } */
    double average_walk(int node_id, int player) const;

    /* {
      "責務": "1回のたどりで集めた増分を、指定プレイヤーの情報集合の regret に適用する",
      "処理": [
        "1: 指定プレイヤーが所有する情報集合を順に見る",
        "2: 各行動の regret に増分を足す（CfrPlus は結果を0以上に抑える）"
      ],
      "引数": {"player": "プレイヤー番号"},
      "戻り値": {},
      "副作用": "regret_ を更新する",
      "エラー": "なし"
    } */
    void apply_pending(int player);

    /* {
      "責務": "Dcfr の割引を反復 t に対して適用する",
      "処理": [
        "1: 正の regret に t^alpha / (t^alpha + 1) を掛ける",
        "2: 負の regret に t^beta / (t^beta + 1) を掛ける",
        "3: 平均戦略の和に (t / (t + 1))^gamma を掛ける"
      ],
      "引数": {"t": "反復番号（1始まり）"},
      "戻り値": {},
      "副作用": "regret_ と strategy_sum_ を更新する",
      "エラー": "なし"
    } */
    void discount(int t);

    /* {
      "責務": "情報集合の番号が範囲内かを検査する",
      "処理": ["1: 範囲外なら out_of_range を送出する"],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    void check_info_set(int info_set) const;

    GameTree tree_;
    CfrOptions options_;
    int iterations_ = 0;
    std::vector<std::vector<double>> regret_{};
    std::vector<std::vector<double>> strategy_sum_{};
    std::vector<std::vector<double>> pending_{};
};

/* {
  "責務": "確率の列から、一様な乱数 u で1つの添字を選ぶ。累積確率が u を初めて超える添字を返す（サンプリングの純粋関数。#229 の接続口として、外部のゲーム・Strategy から行動選択に使う）",
  "処理": [
    "1: 列が空、確率が負か有限でない、または u が0以上1未満でなければ invalid_argument を送出する",
    "2: 確率を先頭から累積し、累積が u を初めて超えた添字を返す",
    "3: 丸め誤差で超えなければ、確率が正の最後の添字を返す。全て0なら invalid_argument"
  ],
  "引数": {
    "probabilities": "添字ごとの確率（0以上の有限値、和は1付近）",
    "u": "0以上1未満の一様乱数"
  },
  "戻り値": {"index": "選ばれた添字"},
  "副作用": "なし",
  "エラー": "空の列、負または非有限の確率、範囲外の u、全て0の確率は invalid_argument"
} */
std::size_t sample_index(const std::vector<double>& probabilities, double u);

/* {
  "責務": "ExternalSamplingSolver: 外部サンプリング（external sampling）の Monte Carlo CFR。各反復で各プレイヤーについて、そのプレイヤーの手番は全行動を試し、偶然と対戦相手の手番は現在の戦略に従って1つ選んで木をたどる。情報集合ごとの regret と平均戦略を保存する（#229 の MCCFR）",
  "処理": [
    "反復ごとに、各プレイヤーについて1回の部分木のサンプリングをたどり、そのプレイヤーの情報集合の regret を更新する",
    "regret の増分は、対戦相手と偶然の確率をサンプリングが表すため、重みなしで加える",
    "平均戦略は、そのプレイヤーの手番で自分の到達確率 pi_i で重み付けして加える（対戦相手の手番では加えない）",
    "乱数は内部の 64 ビット Mersenne Twister から取り、一様乱数は整数から直接作る（標準ライブラリ間で同じ結果になるように）"
  ],
  "フィールド": {
    "tree_": "解く対象のゲーム木（構築時にコピーし、検査済み）",
    "iterations_": "これまでの反復数",
    "rng_": "サンプリング用の乱数生成器（シードで初期化する）",
    "regret_": "情報集合ごとの累積 regret",
    "strategy_sum_": "情報集合ごとの平均戦略の重み付き和",
    "pending_": "1回のたどりで集めた regret の増分（たどりの後に適用する）"
  },
  "副作用": "run は乱数の状態、regret、平均戦略の和を更新する。反復数は累積する",
  "注意": "2人以上のゲームを対象とする。平均戦略の重みはサンプリングの確率と組み合わせた近似であり、収束の証明は本書の範囲外（Kuhn poker での収束を #229 のテストで確かめる）。多人数・一般和では均衡への収束を保証しない。CFR+・DCFR の割引は本クラスでは扱わない"
} */
class ExternalSamplingSolver {
  public:
    /* {
      "責務": "ゲーム木とシードを受け取り、外部サンプリングの解法を準備する",
      "処理": [
        "1: ゲーム木の構造を検査する",
        "2: プレイヤー数が2以上かを検査する",
        "3: 情報集合ごとに regret・平均戦略・増分の領域を0で確保し、乱数をシードで初期化する"
      ],
      "引数": {
        "tree": "解く対象のゲーム木（コピーされる）",
        "seed": "乱数のシード。同じシードと同じ反復数なら結果は一致する"
      },
      "戻り値": {},
      "副作用": "木をコピーして保持する",
      "エラー": "木の不正、プレイヤー数が1以下は invalid_argument"
    } */
    ExternalSamplingSolver(const GameTree& tree, std::uint64_t seed);

    /* {
      "責務": "指定した回数だけ反復する",
      "処理": [
        "1: 回数が0以上かを検査する",
        "2: 各反復で、各プレイヤーについて部分木を1回サンプリングしてたどり、増分を regret に適用する",
        "3: 反復数を1増やす"
      ],
      "引数": {"iterations": "反復回数（0以上）"},
      "戻り値": {},
      "副作用": "乱数の状態、regret、平均戦略の和を更新する。反復数は累積する",
      "エラー": "負の回数は invalid_argument"
    } */
    void run(int iterations);

    /* {
      "責務": "これまでの反復数を返す",
      "処理": ["1: 保持している値を返す"],
      "引数": {},
      "戻り値": {"iterations": "反復数"},
      "副作用": "なし",
      "エラー": "なし"
    } */
    int iterations() const;

    /* {
      "責務": "情報集合の現在の戦略（regret matching）を返す",
      "処理": [
        "1: 情報集合の番号を検査する",
        "2: 正の regret の比例配分を返す（合計が0なら一様）"
      ],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"strategy": "行動ごとの確率（和は1）"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    std::vector<double> current_strategy(int info_set) const;

    /* {
      "責務": "情報集合の平均戦略を返す",
      "処理": [
        "1: 情報集合の番号を検査する",
        "2: 平均戦略の和を正規化して返す（和が0なら一様）"
      ],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"strategy": "行動ごとの確率（和は1）"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    std::vector<double> average_strategy(int info_set) const;

    /* {
      "責務": "情報集合の累積 regret を返す（保存された値をそのまま見せる）",
      "処理": ["1: 情報集合の番号を検査する", "2: 参照を返す"],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"regret": "行動ごとの累積 regret"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    const std::vector<double>& regret(int info_set) const;

    /* {
      "責務": "情報集合の平均戦略の重み付き和を返す（保存された値をそのまま見せる）",
      "処理": ["1: 情報集合の番号を検査する", "2: 参照を返す"],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {"strategy_sum": "行動ごとの重み付き和"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    const std::vector<double>& strategy_sum(int info_set) const;

    /* {
      "責務": "平均戦略の組で、指定したプレイヤーの期待利得を返す",
      "処理": [
        "1: プレイヤー番号を検査する",
        "2: 木を根からたどり、情報集合ごとの平均戦略で確率的に行動して期待利得を計算する（全行動の厳密な期待値）"
      ],
      "引数": {"player": "プレイヤー番号"},
      "戻り値": {"value": "期待利得"},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    double average_value(int player) const;

  private:
    /* {
      "責務": "1回のサンプリングしたたどりで、指定したプレイヤーの期待利得を返し、増分と平均戦略の和を集める",
      "処理": [
        "1: 終局は指定プレイヤーの利得を返す",
        "2: 偶然の節は確率に従って子を1つ選んでたどる",
        "3: 指定プレイヤーの手番では全行動をたどり、行動ごとの値から regret の増分と平均戦略の和（自分の到達確率で重み付け）を求める",
        "4: 対戦相手の手番では現在の戦略に従って行動を1つ選んでたどる"
      ],
      "引数": {
        "node_id": "たどる節の番号",
        "player": "更新対象のプレイヤー番号",
        "own_reach": "指定プレイヤー自身の到達確率（この経路で自分が選んだ行動の確率の積）"
      },
      "戻り値": {"value": "指定プレイヤーの（サンプリングされた経路での）値"},
      "副作用": "pending_ と strategy_sum_ を更新する。乱数を消費する",
      "エラー": "木の不整合は範囲外例外"
    } */
    double sampled_walk(int node_id, int player, double own_reach);

    /* {
      "責務": "平均戦略の組で、節以下の指定プレイヤーの期待利得を計算する",
      "処理": ["1: 終局は利得を返す", "2: 偶然の節と手番の節は確率で重み付けした子の値の和を返す"],
      "引数": {"node_id": "節の番号", "player": "プレイヤー番号"},
      "戻り値": {"value": "期待利得"},
      "副作用": "なし",
      "エラー": "なし"
    } */
    double average_walk(int node_id, int player) const;

    /* {
      "責務": "1回のたどりで集めた増分を、指定プレイヤーの情報集合の regret に適用する",
      "処理": [
        "1: 指定プレイヤーが所有する情報集合を順に見る",
        "2: 各行動の regret に増分を足す"
      ],
      "引数": {"player": "プレイヤー番号"},
      "戻り値": {},
      "副作用": "regret_ を更新する",
      "エラー": "なし"
    } */
    void apply_pending(int player);

    /* {
      "責務": "0以上1未満の一様乱数を、乱数生成器の整数から直接作る",
      "処理": ["1: 64 ビットの整数の上位 53 ビットを 2 の 53 乗で割る"],
      "引数": {},
      "戻り値": {"u": "0以上1未満の一様乱数"},
      "副作用": "乱数生成器の状態を1つ進める",
      "エラー": "なし"
    } */
    double uniform();

    /* {
      "責務": "情報集合の番号が範囲内かを検査する",
      "処理": ["1: 範囲外なら out_of_range を送出する"],
      "引数": {"info_set": "情報集合の番号"},
      "戻り値": {},
      "副作用": "なし",
      "エラー": "範囲外は out_of_range"
    } */
    void check_info_set(int info_set) const;

    GameTree tree_;
    int iterations_ = 0;
    std::mt19937_64 rng_;
    std::vector<std::vector<double>> regret_{};
    std::vector<std::vector<double>> strategy_sum_{};
    std::vector<std::vector<double>> pending_{};
};

} // namespace kadoka::cfr
