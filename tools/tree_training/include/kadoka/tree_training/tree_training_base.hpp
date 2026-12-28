#pragma once

#include "kadoka/tree/pure_tree.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"
#include "kadoka/tuning/auto_tuning.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::tree_training {

/*
{
  "責務": [
    "Outcome: 辺の着手を指した側から見た対局結果を表す"
  ],
  "補足": [
    "勝ち・負け・引き分けの3値。数値の並びは変更しない"
  ]
}
*/
enum class Outcome : std::uint8_t {
    win = 0,
    loss = 1,
    draw = 2,
};

/*
{
  "責務": [
    "EdgeVisit: 対局の1手分の訪問を、既存の辺IDと結果・評価値で表す"
  ],
  "フィールド": [
    "edge_id: 訪問した既存辺の識別子 outcome: 着手側から見た結果 value: 着手側から見た評価値（-1以上1以下の有限値）"
  ],
  "補足": [
    "辺は既に木に存在している必要がある。新しい辺や節は作らない"
  ]
}
*/
struct EdgeVisit {
    std::string edge_id{};
    Outcome outcome{Outcome::draw};
    double value{0.0};
};

/*
{
  "責務": [
    "GameRecord: 1局分の訪問列と出所・識別子を保持する"
  ],
  "フィールド": [
    "game_id: 対局の識別子 dataset_id: 由来データセットの識別子 source: 統計の出所 visits: 訪問列（空不可、同一辺の重複不可）"
  ],
  "補足": [
    "game_id と dataset_id の組で二重加算を防ぐ"
  ]
}
*/
struct GameRecord {
    std::string game_id{};
    std::string dataset_id{};
    tree::TreeSource source{tree::TreeSource::self};
    std::vector<EdgeVisit> visits{};
};

/*
{
  "責務": [
    "ApplyStatus: 対局の適用結果を表す"
  ],
  "補足": [
    "applied は統計を加算した、duplicate は既に適用済みのため何も変えなかったことを表す"
  ]
}
*/
enum class ApplyStatus : std::uint8_t {
    applied = 0,
    duplicate = 1,
};

/*
{
  "責務": [
    "LedgerEntry: 適用済みの対局の game_id と dataset_id の組を保持する"
  ],
  "フィールド": [
    "game_id: 対局の識別子 dataset_id: 由来データセットの識別子"
  ],
  "補足": [
    "索引キーは組から作るが、チェックポイントへの書き出しには元の識別子を使う"
  ]
}
*/
struct LedgerEntry {
    std::string game_id{};
    std::string dataset_id{};
};

/*
{
  "責務": [
    "TreeTrainingBase: Pure Tree の辺統計を、対局ごとに出所別へ加算する学習の基盤を提供する"
  ],
  "フィールド": [
    "tree_: 更新対象の Pure Tree",
    "ledger_: 適用済みの game_id と dataset_id の組の索引"
  ],
  "処理": [
    "1: 対局を検証し、二重適用なら何も変えない",
    "2: 検証済みの対局から新しい木を組み立て、木全体を検証する",
    "3: 検証が通った場合だけ木と索引を差し替える（失敗時は変更しない）"
  ],
  "補足": [
    "既存の Pure Tree v1 形式を変えない。節の統計は変更せず、辺の統計のみ加算する。",
    "索引とともにチェックポイントへ書き出し、復元後も二重加算を防ぐ"
  ]
}
*/
class TreeTrainingBase {
  public:
    /*
{
  "責務": [
    "TreeTrainingBase::TreeTrainingBase: 既存の Pure Tree を学習対象として受け取る"
  ],
  "処理": [
    "1: 木を検証する",
    "2: 適用済みの索引を空で開始する"
  ],
  "引数": [
    "tree: 学習対象の Pure Tree（空木も可）"
  ],
  "戻り値": [],
  "エラー": [
    "木が不正なら std::invalid_argument を送出する"
  ]
}
*/
    explicit TreeTrainingBase(tree::PureTree tree);

    /*
{
  "責務": [
    "TreeTrainingBase::apply: 1局分の訪問を辺統計へ出所別に加算する"
  ],
  "処理": [
    "1: 識別子・出所・訪問列を検証する",
    "2: 同じ game_id と dataset_id の組が適用済みなら duplicate を返す",
    "3: 各訪問の辺を探し、訪問回数・勝敗分・平均評価値・出所別統計を加算した新しい木を組み立てる",
    "4: 新しい木を検証し、成功した場合だけ木と索引を差し替える"
  ],
  "引数": [
    "game: 適用する1局分の記録"
  ],
  "戻り値": [
    "ApplyStatus: 加算した場合は applied、二重適用の場合は duplicate"
  ],
  "副作用": [
    "成功時のみ木と適用済み索引が変わる"
  ],
  "エラー": [
    "識別子が空、出所が不正、訪問列が空または辺が重複、評価値が範囲外、未知の辺の場合は std::invalid_argument を送出し、状態は変えない"
  ]
}
*/
    ApplyStatus apply(const GameRecord& game);

    /*
{
  "責務": [
    "TreeTrainingBase::contains: 指定の game_id と dataset_id の組が適用済みかを返す"
  ],
  "処理": [
    "1: 組の索引キーを作る",
    "2: 索引に存在するかを返す"
  ],
  "引数": [
    "game_id: 対局の識別子 dataset_id: データセットの識別子"
  ],
  "戻り値": [
    "1: 適用済みなら true"
  ]
}
*/
    [[nodiscard]] bool contains(std::string_view game_id, std::string_view dataset_id) const;

    /*
{
  "責務": [
    "TreeTrainingBase::tree: 現在の Pure Tree を読み取り専用で参照する"
  ],
  "処理": [
    "1: 現在の木を返す"
  ],
  "引数": [],
  "戻り値": [
    "1: 現在の Pure Tree"
  ]
}
*/
    [[nodiscard]] const tree::PureTree& tree() const noexcept {
        return tree_;
    }

    /*
{
  "責務": [
    "TreeTrainingBase::applied_count: 適用済みの対局数を返す"
  ],
  "処理": [
    "1: 索引の件数を返す"
  ],
  "引数": [],
  "戻り値": [
    "1: 適用済みの対局数"
  ]
}
*/
    [[nodiscard]] std::size_t applied_count() const noexcept {
        return ledger_.size();
    }

    /*
{
  "責務": [
    "TreeTrainingBase::write_checkpoint: 現在の木と適用済みの索引をテキストとして出力ストリームへ書く"
  ],
  "処理": [
    "1: ヘッダ行と適用済みの件数を書く",
    "2: 索引を game_id と dataset_id の順に、識別子を長さ付きで書く（索引キー順で決定的）",
    "3: tree 行の後に Pure Tree の形式で木を書く（木は最後に置く）"
  ],
  "引数": [
    "output: 書き込み先"
  ],
  "戻り値": [],
  "副作用": [
    "出力ストリームへ書き込む。木と索引は変えない"
  ]
}
*/
    void write_checkpoint(std::ostream& output) const;

    /*
{
  "責務": [
    "TreeTrainingBase::read_checkpoint: write_checkpoint の出力から木と適用済みの索引を復元する"
  ],
  "処理": [
    "1: ヘッダと件数を読み、件数の分だけ識別子を長さ付きで読む",
    "2: 同じ組の重複と空の識別子を拒否する",
    "3: 木を読み、TreeTrainingBase として検証する"
  ],
  "引数": [
    "input: 読み込み元（チェックポイントの全体）"
  ],
  "戻り値": [
    "1: 復元した学習基盤"
  ],
  "エラー": [
    "形式が不正・件数や長さが合わない・組が重複・木が不正なら std::invalid_argument を送出する"
  ]
}
*/
    [[nodiscard]] static TreeTrainingBase read_checkpoint(std::istream& input);

  private:
    tree::PureTree tree_;
    std::map<std::string, LedgerEntry> ledger_{};
};

/*
{
  "責務": [
    "SourceWeights: 出所ごとの重みを保持し、生統計を壊さずに view を作るための係数とする"
  ],
  "フィールド": [
    "weights: TreeSource の添字で並べた重み（0以上の有限値）"
  ],
  "補足": [
    "既定は全出所 1.0。生統計は変更しない"
  ]
}
*/
struct SourceWeights {
    std::array<double, tree::kTreeSourceCount> weights{1.0, 1.0, 1.0, 1.0, 1.0};
};

/*
{
  "責務": [
    "EdgeView: 出所の重みを掛けて合算した辺の読み取り専用の view を表す"
  ],
  "フィールド": [
    "weighted_visits: 重み付き訪問数 weighted_value_sum: 重み付き評価値の合計 mean_value: 重み付き平均評価値（訪問0なら0）"
  ],
  "補足": [
    "生統計の再計算ではなく、読み取り時にだけ作る"
  ]
}
*/
struct EdgeView {
    double weighted_visits{0.0};
    double weighted_value_sum{0.0};
    double mean_value{0.0};
};

/*
{
  "責務": [
    "make_edge_view: 辺の出所別統計へ出所の重みを掛けて合算した view を作る"
  ],
  "処理": [
    "1: 重みが0以上の有限値であることを検証する",
    "2: 出所ごとの訪問数と評価値の合計に重みを掛けて足す",
    "3: 重み付き訪問数が正なら平均を計算する"
  ],
  "引数": [
    "edge: 参照する辺 weights: 出所別の重み"
  ],
  "戻り値": [
    "1: 重み付き view"
  ],
  "エラー": [
    "重みが負または非有限なら std::invalid_argument を送出する"
  ]
}
*/
EdgeView make_edge_view(const tree::PureTreeEdge& edge, const SourceWeights& weights);

/*
{
  "責務": [
    "WeightUpdateConfig: 出所の重みをリーグ結果で更新するときの調整値を保持する"
  ],
  "フィールド": [
    "learning_rate: 1回の更新で利得に掛ける係数（0以上の有限値）",
    "min_weight: 重みの下限（0以上の有限値）",
    "max_weight: 重みの上限（min_weight 以上の有限値）"
  ],
  "補足": [
    "既定値は持たない。リーグ対局の結果から調整する入口であり、固定の推測値で決めない"
  ]
}
*/
struct WeightUpdateConfig {
    double learning_rate{0.0};
    double min_weight{0.0};
    double max_weight{0.0};
};

/*
{
  "責務": [
    "update_source_weights: リーグ対局から得た出所ごとの利得で、出所の重みを1回分更新する"
  ],
  "処理": [
    "1: 設定と利得を検証する",
    "2: 利得がある出所だけ、重みへ exp(learning_rate × 利得) を掛ける",
    "3: 下限と上限の範囲に収める。利得がない出所の重みは変えない"
  ],
  "引数": [
    "current: 現在の重み gains: 出所ごとの利得（-1以上1以下の有限値。データがない出所は nullopt） config: 調整値"
  ],
  "戻り値": [
    "1: 更新後の重み"
  ],
  "副作用": [
    "なし。入力の重みは変えない"
  ],
  "エラー": [
    "調整値・利得・現在の重みが範囲外または非有限なら std::invalid_argument を送出する"
  ]
}
*/
SourceWeights update_source_weights(const SourceWeights& current,
                                    const std::array<std::optional<double>, tree::kTreeSourceCount>& gains,
                                    const WeightUpdateConfig& config);

/*
{
  "責務": [
    "run_weight_tuning: リーグ対局の回ごとの利得を順に与えて、出所の重みを繰り返し自動調整する"
  ],
  "処理": [
    "1: 調整値を検証する（回数が0でも初期値の履歴は返す）",
    "2: 各回の利得で update_source_weights を1回ずつ適用する",
    "3: 初期値を先頭に、各回の更新後の重みを順に履歴へ積む"
  ],
  "引数": [
    "initial: 初期の重み rounds: 回ごとの出所別利得（順番どおりに適用する） config: 調整値"
  ],
  "戻り値": [
    "1: 履歴。先頭は初期の重み、続けて各回の更新後の重み（長さは rounds.size() + 1）"
  ],
  "副作用": [
    "なし。入力は変えない"
  ],
  "エラー": [
    "いずれかの回の利得・調整値・重みが不正なら std::invalid_argument を送出する"
  ]
}
*/
std::vector<SourceWeights>
run_weight_tuning(const SourceWeights& initial,
                  const std::vector<std::array<std::optional<double>, tree::kTreeSourceCount>>& rounds,
                  const WeightUpdateConfig& config);

/*
{
  "責務": [
    "WeightTuningRanges: 出所の重みの自動調整で探索する3つの調整値の範囲を持つ"
  ],
  "フィールド": [
    "learning_rate: 学習率の探索範囲（名前は make_weight_tuning_space が learning_rate に揃える）",
    "min_weight: 重みの下限の探索範囲（名前は min_weight に揃える）",
    "max_weight: 重みの上限の探索範囲（名前は max_weight に揃える）"
  ],
  "補足": [
    "既定値は持たない。範囲と分割数は呼び出し側が設定または実測で決める"
  ]
}
*/
struct WeightTuningRanges {
    tuning::ParameterSpec learning_rate;
    tuning::ParameterSpec min_weight;
    tuning::ParameterSpec max_weight;
};

/*
{
  "責務": [
    "make_weight_tuning_space: 出所の重みの調整値の範囲から、auto_tuning の探索空間を作る"
  ],
  "処理": [
    "1: 各範囲の名前を learning_rate・min_weight・max_weight に揃える",
    "2: tuning::validate_space で名前・範囲・分割数を検査する",
    "3: 学習率、下限、上限の順で探索空間にまとめる"
  ],
  "引数": [
    "ranges: 3つの調整値の範囲"
  ],
  "戻り値": [
    "1: 探索空間（TuningStrategy へ渡せる形）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "範囲が不正なら std::invalid_argument を送出する"
  ]
}
*/
[[nodiscard]] tuning::ParameterSpace make_weight_tuning_space(const WeightTuningRanges& ranges);

/*
{
  "責務": [
    "to_weight_update_config: 探索で得た候補設定を、出所の重みの調整値へ変換する"
  ],
  "処理": [
    "1: 候補の値が learning_rate・min_weight・max_weight をそれぞれ1回ずつ持つか確認する",
    "2: 学習率が0以上の有限値、下限が0以上の有限値、上限が下限以上の有限値か確認する",
    "3: WeightUpdateConfig にまとめる"
  ],
  "引数": [
    "candidate: TuningStrategy が生成した候補設定"
  ],
  "戻り値": [
    "1: 出所の重みの調整値"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "名前の欠落・重複・未知の名前、または範囲外の値なら std::invalid_argument を送出する"
  ]
}
*/
[[nodiscard]] WeightUpdateConfig to_weight_update_config(const tuning::CandidateConfig& candidate);

/*
{
  "責務": [
    "make_child_stats: 辺の出所の重み付き view を、探索戦略が読む子統計へ変換する"
  ],
  "処理": [
    "1: make_edge_view で重み付き訪問数と平均評価値を求める",
    "2: 重み付き訪問数を四捨五入して整数の訪問回数にする（0なら評価値の合計も0）",
    "3: 平均評価値を訪問回数で掛けて評価値の合計にする（平均を保つ）",
    "4: 事前確率を設定する"
  ],
  "引数": [
    "edge: 参照する辺 weights: 出所別の重み prior: 事前確率（0以上の有限値。PUCTで使う）"
  ],
  "戻り値": [
    "1: 探索戦略へ渡す子統計"
  ],
  "副作用": [
    "なし。辺の統計は変えない"
  ],
  "エラー": [
    "重みまたは事前確率が負・非有限なら std::invalid_argument を送出する"
  ]
}
*/
tree_strategy::ChildStats make_child_stats(const tree::PureTreeEdge& edge, const SourceWeights& weights, double prior);

/*
{
  "責務": [
    "save_checkpoint: 学習基盤のチェックポイントをファイルへ保存する"
  ],
  "処理": [
    "1: 同じ場所の一時ファイルへ書き出す",
    "2: 一時ファイルを目的のパスへ置き換える（途中で失敗しても既存のファイルを壊さない）"
  ],
  "引数": [
    "path: 保存先 base: 保存する学習基盤"
  ],
  "戻り値": [],
  "副作用": [
    "ファイルを作成・置換する"
  ],
  "エラー": [
    "書き込みや置換に失敗したら std::runtime_error を送出する"
  ]
}
*/
void save_checkpoint(const std::filesystem::path& path, const TreeTrainingBase& base);

/*
{
  "責務": [
    "load_checkpoint: save_checkpoint で保存したファイルから学習基盤を復元する"
  ],
  "処理": [
    "1: ファイルを開く",
    "2: TreeTrainingBase::read_checkpoint で復元する"
  ],
  "引数": [
    "path: 読み込み元"
  ],
  "戻り値": [
    "1: 復元した学習基盤"
  ],
  "エラー": [
    "開けない場合は std::runtime_error、形式が不正なら std::invalid_argument を送出する"
  ]
}
*/
[[nodiscard]] TreeTrainingBase load_checkpoint(const std::filesystem::path& path);

} // namespace kadoka::shogi::tree_training
