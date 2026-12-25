#pragma once

#include "kadoka/engine.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::ant_colony {

/*
{
  "責務": { "ColonyGenome": "アリの巣の遺伝子（巣全体で共有する数値の集まり）を保持する" },
  "フィールド": {
    "speed": "1 tick の移動量（世界単位。世界は [0,1]×[0,1]）",
    "turn_rate": "1 tick の最大旋回量（rad）",
    "sensing_radius": "餌と匂いを感じる半径（世界単位）",
    "food_attraction": "餌を感じたときに餌の方向へ向く割合 [0,1]",
    "pheromone_deposit": "1 tick に通ったセルへ置くフェロモン量 [0,1]",
    "pheromone_evaporation": "1 tick ごとのフェロモンの蒸発率 [0,1]",
    "pheromone_sensitivity": "フェロモンの勾配へ向く割合 [0,1]",
    "exploration": "毎 tick の探索用ランダム旋回の振幅（rad）"
  },
  "補足": [
    "既定値は Issue #324 の実装 v1 の暫定値（#324）。数値は固定の規則として扱い、学習で変えるのは世代交代の明示的な操作だけにする",
    "範囲外の値は clamp_genome で範囲内へ丸める"
  ]
}
*/
struct ColonyGenome {
    double speed{0.010};
    double turn_rate{0.30};
    double sensing_radius{0.25};
    double food_attraction{0.8};
    double pheromone_deposit{0.05};
    double pheromone_evaporation{0.02};
    double pheromone_sensitivity{0.5};
    double exploration{0.2};
};

/*
{
  "責務": { "AntColonyConfig": "アリの巣の予算・個体数・計数方法・遺伝子の設定を保持する" },
  "フィールド": {
    "seed": "ランダム旋回と初期向きに使う乱数の種。同じ入力と seed なら同じ手を返す",
    "ticks": "node_limit が無いときの最大 tick 数（暫定値、#324）",
    "ant_count": "1 巣のアリの数（暫定値、#324）",
    "count_radius": "餌に集まったとみなす半径（世界単位、暫定値、#324）",
    "score_scale_cp": "集まった割合を score_cp へ写す除数（暫定値、#324）",
    "genome": "巣の遺伝子"
  }
}
*/
struct AntColonyConfig {
    std::uint64_t seed{1};
    std::uint32_t ticks{1200};
    std::uint32_t ant_count{64};
    double count_radius{0.02};
    std::int32_t score_scale_cp{1000};
    ColonyGenome genome{};
};

/*
{
  "責務": { "FoodSite": "合法手1つに対応する餌の配置を保持する（food_id と手の全単射の1要素）" },
  "フィールド": {
    "food_id": "餌の番号。合法手の列挙順の添字と一致する",
    "move": "この餌が表す合法手",
    "x": "世界座標の x（0 以上 1 以下）",
    "y": "世界座標の y（0 以上 1 以下）"
  },
  "補足": ["位置は移動先の升の中心を基準にし、同じ移動先の手は小さな輪に並べて重ならないようにする（#324）"]
}
*/
struct FoodSite {
    std::size_t food_id{0};
    Move move{};
    double x{0.0};
    double y{0.0};
};

/*
{
  "責務": { "AntColonyOutcome": "1 回の探索の結果と、餌ごとの集計値（検証と説明に使う）を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果",
    "food_counts": "餌ごとに、最後の tick で最も近い餌として数えられたアリ数。food_id 順",
    "ticks_run": "実際に進めた tick 数",
    "stop": "停止理由（node_limit・time_limit・cancel・terminal・no_legal_moves・single_move のいずれか）"
  }
}
*/
struct AntColonyOutcome {
    SearchResult result{};
    std::vector<std::uint32_t> food_counts;
    std::uint32_t ticks_run{0};
    std::string stop;
};

/*
{
  "責務": { "clamp_genome": "遺伝子の各数値を仕様の範囲へ丸める" },
  "引数": { "genome": "丸める前の遺伝子" },
  "戻り値": { "clamped": "範囲内に収まった遺伝子" },
  "補足": ["範囲は実装の定数表（ColonyGenome の各フィールドの下限・上限）で定める"]
}
*/
[[nodiscard]] ColonyGenome clamp_genome(const ColonyGenome& genome);

/*
{
  "責務": { "serialize_genome": "遺伝子を 1 行 1 項目の key=value 形式の文字列にする（手動の調整と hash に使う）" },
  "引数": { "genome": "書き出す遺伝子" },
  "戻り値": { "text": "項目順が固定された文字列。数値は往復で同じ値に戻る桁数で書く" }
}
*/
[[nodiscard]] std::string serialize_genome(const ColonyGenome& genome);

/*
{
  "責務": { "parse_genome": "serialize_genome の形式を読み、遺伝子を作る（手で書いた値の読込に使う）" },
  "引数": { "text": "key=value の行の並び。全項目が必要" },
  "戻り値": { "genome": "範囲内に丸めた遺伝子" },
  "エラー": { "std::invalid_argument": "未知の項目、欠けた項目、数値として読めない値がある場合" }
}
*/
[[nodiscard]] ColonyGenome parse_genome(const std::string& text);

/*
{
  "責務": { "genome_hash": "遺伝子の正規化された文字列から 64bit の FNV-1a hash を作る（系統の記録に使う）" },
  "引数": { "genome": "hash を作る遺伝子" },
  "戻り値": { "hash": "16 進 16 桁の文字列" }
}
*/
[[nodiscard]] std::string genome_hash(const ColonyGenome& genome);

/*
{
  "責務": { "layout_foods": "合法手の列を餌の配置へ写す（food_id と手は 1 対 1）" },
  "処理": [
    "合法手の列挙順に food_id を振る",
    "移動先の升の中心を基準に、同じ移動先の n 番目の手を半径 0.03 の輪に並べる（0 番目は中心）",
    "座標は [0.01, 0.99] の範囲へ丸める"
  ],
  "引数": { "moves": "Core が列挙した合法手の列" },
  "戻り値": { "sites": "food_id 順の餌の配置" },
  "補足": ["手の良し悪しは符号化しない。移動先の位置だけを使う（Issue #324 の原則）"]
}
*/
[[nodiscard]] std::vector<FoodSite> layout_foods(const std::vector<Move>& moves);

/*
{
  "責務": { "select_food": "餌ごとの集計から最も多くのアリが集まった餌の food_id を選ぶ" },
  "処理": ["最大の件数を持つ最初の添字を返す（同点は添字が小さい方、food_id 順の決定的な規則）"],
  "引数": { "food_counts": "餌ごとのアリ数。food_id 順" },
  "戻り値": { "food_id": "選ばれた餌の番号。空なら 0" }
}
*/
[[nodiscard]] std::size_t select_food(const std::vector<std::uint32_t>& food_counts);

/*
{
  "責務": { "run_ant_colony": "合法手を餌に写し、物理世界で固定 tick だけアリを動かし、最も多く集まった餌の手を選ぶ探索本体" },
  "処理": [
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "合法手が 1 つなら物理を動かさずに返す",
    "アリを巣（中央）から seed 付きの向きで出し、各 tick で感覚、旋回、移動、反射、フェロモン付与を行う",
    "各 tick の前に中断旗と時間上限を確かめ、立っていれば、完了した最後の tick の集計で止める",
    "最後の tick で各アリを最も近い餌へ 1 回だけ割り当て、count_radius 内の餌だけ数える",
    "select_food で選び、餌の手を返す。tick が 0 回なら全件数 0 として先頭の手を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "time_limit は時間上限、node_limit は最大 tick 数（無ければ config.ticks）。depth_limit は使わない",
    "config": "予算、個体数、遺伝子、乱数の設定",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果、餌ごとの件数、停止理由" },
  "副作用": { "なし": "局面は変更しない。乱数と物理状態は呼び出しごとに seed から作り直す" },
  "エラー": { "std::invalid_argument": "config の ant_count・ticks が 1 未満、count_radius が正でない、score_scale_cp が 1 未満" },
  "補足": ["浮動小数の計算は同じ実行環境では再現するが、別の数学ライブラリ間の完全一致は保証しない"]
}
*/
[[nodiscard]] AntColonyOutcome run_ant_colony(const Position& position, const SearchLimits& limits,
                                              const AntColonyConfig& config, const std::atomic<bool>& cancel);

/*
{
  "責務": { "SeedRobustness": "同じ局面と設定を複数の seed で実行したときの選択の一致度と、勝ち餌の件数の散らばりを保持する" },
  "フィールド": {
    "seed_count": "実行した seed の数",
    "majority_food_id": "最も多くの seed で選ばれた餌の番号。同数なら food_id が小さい方",
    "majority_count": "majority_food_id を選んだ seed の数",
    "agreement": "majority_count を seed_count で割った値 [0,1]",
    "winning_count_mean": "各 seed で選ばれた餌のアリ数の平均",
    "winning_count_variance": "各 seed で選ばれた餌のアリ数の母分散"
  },
  "補足": ["seed を変えたときに選択が偶然に揃っていないかを測る。閾値は未定（#324 の未解決事項）"]
}
*/
struct SeedRobustness {
    std::size_t seed_count{0};
    std::size_t majority_food_id{0};
    std::size_t majority_count{0};
    double agreement{0.0};
    double winning_count_mean{0.0};
    double winning_count_variance{0.0};
};

/*
{
  "責務": { "measure_seed_robustness": "同じ局面と設定で seed だけを変えて探索し、選択の一致度と件数の散らばりを求める" },
  "処理": [
    "seeds の各 seed で config.seed を差し替えて run_ant_colony を 1 回ずつ実行する",
    "各 seed の選択は select_food で決め、選ばれた餌のアリ数を記録する",
    "最も多く選ばれた餌を majority_food_id とし、同数なら food_id の小さい方を採る",
    "件数の平均と母分散を求める"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限（run_ant_colony と同じ）",
    "config": "予算・個体数・遺伝子の設定。config.seed は使わず seeds で置き換える",
    "seeds": "実行する乱数の種の並び",
    "cancel": "中断旗。立っている間の各実行は途中で止まる"
  },
  "戻り値": { "robustness": "一致度と件数の散らばり" },
  "副作用": { "なし": "局面と config は変更しない" },
  "エラー": { "std::invalid_argument": "seeds が空、または config の値が範囲外" },
  "補足": ["合法手が 1 つ・終端などで餌の件数が無い場合は、選択の food_id は 0、件数は 0 として扱う"]
}
*/
[[nodiscard]] SeedRobustness measure_seed_robustness(const Position& position, const SearchLimits& limits,
                                                     const AntColonyConfig& config,
                                                     const std::vector<std::uint64_t>& seeds,
                                                     const std::atomic<bool>& cancel);

/*
{
  "責務": { "AntColonyEngine": "物理世界のアリの集団が餌に集まった数で合法手を選ぶ名前なしの Engine" },
  "処理": [
    "合法手は Core の列挙だけを使い、独自の合法手生成をしない",
    "探索本体 run_ant_colony へ局面・上限・設定・中断旗を渡し、結果だけを返す"
  ],
  "フィールド": { "config_": "個体の設定", "cancel_": "中断要求の旗（別スレッドから立てられる）" },
  "補足": ["履歴は使わない（history_aware は false）。深さ制限は使わない"]
}
*/
class AntColonyEngine final : public Engine {
  public:
    /*
    {
      "責務": { "AntColonyEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "個体の設定" },
      "エラー": { "std::invalid_argument": "config の値が範囲外" }
    }
    */
    explicit AntColonyEngine(AntColonyConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "pure_ant_colony" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "局面と上限から探索し、結果を返す" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
      "戻り値": { "result": "探索結果。info に停止理由を書く" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
      "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "旗が立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

  private:
    AntColonyConfig config_;
    std::atomic<bool> cancel_{false};
};

/*
{
  "責務": { "ColonySnapshot": "世代交代で作った巣の記録（系統・遺伝子・hash）を保持する" },
  "フィールド": {
    "generation": "世代番号",
    "parent_hashes": "親の genome_hash。初代は空",
    "genome": "この世代の遺伝子",
    "genome_hash": "genome の hash"
  }
}
*/
struct ColonySnapshot {
    unsigned generation{0};
    std::vector<std::string> parent_hashes;
    ColonyGenome genome{};
    std::string genome_hash;
};

/*
{
  "責務": { "reproduce_child": "2 つの親の遺伝子を交叉と突然変異で組み合わせ、次世代の記録を作る（明示的な世代交代の 1 回分）" },
  "処理": [
    "各項目を seed 付きで親 a か親 b のどちらかから取る（交叉）",
    "各項目に一様な乱数で strength 倍の範囲の変化を加える（突然変異）",
    "clamp_genome で範囲へ丸め、hash を付けて記録する"
  ],
  "引数": {
    "parent_a": "親 a の記録",
    "parent_b": "親 b の記録",
    "generation": "子の世代番号",
    "seed": "交叉と突然変異の乱数の種",
    "strength": "突然変異の幅（範囲幅に対する割合、0 以上 1 以下）"
  },
  "戻り値": { "child": "子の記録" },
  "エラー": { "std::invalid_argument": "strength が [0,1] の外" },
  "補足": [
    "親の選択と、リーグ結果から適応度を求める処理は呼び出し側の明示的な操作であり、対局のたびに自動で走らせない",
    "学習は本ファイルの関数を呼ぶ 1 回分の操作に限る"
  ]
}
*/
[[nodiscard]] ColonySnapshot reproduce_child(const ColonySnapshot& parent_a, const ColonySnapshot& parent_b,
                                             unsigned generation, std::uint64_t seed, double strength);

} // namespace kadoka::shogi::ant_colony
