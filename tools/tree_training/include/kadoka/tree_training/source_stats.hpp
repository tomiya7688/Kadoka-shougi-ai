#pragma once

// {
//   責務: [データ源別の木統計（source別統計 v1）を、生統計を壊さずに保持し、重みつきの見え方（view）を作る],
//   依存: [標準ライブラリのみ]
// }

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::tree_training {

// {
//   責務: [DataSource: 木統計の由来（データ源）を表す。#197 の 5 種を固定する],
//   処理: [1: self / league / external / human_kifu / imported_model の順に添字を割り当てる]
// }
enum class DataSource : std::uint8_t {
    Self = 0,
    League = 1,
    External = 2,
    HumanKifu = 3,
    ImportedModel = 4,
};

// {
//   責務: [kDataSourceCount: データ源の種類数を与える],
//   補足: [#197 の source 一覧と同じ数。Recipe 側の source_weights の対応は #14 の文書で定める]
// }
inline constexpr std::size_t kDataSourceCount = 5;

// {
//   責務: [to_string: データ源の表示名（保存形式の文字列）を返す],
//   処理: [1: 列挙値に対応する固定文字列を返す],
//   引数: [source: データ源],
//   戻り値: [name: 固定の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string_view to_string(DataSource source) noexcept;

// {
//   責務: [data_source_from_string: 保存形式の文字列からデータ源を読む],
//   処理: [1: 既知の5種と完全一致するかを調べる] [2: 一致すれば列挙値を返す],
//   引数: [text: データ源の文字列],
//   戻り値: [source: 一致したデータ源。未知なら nullopt],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::optional<DataSource> data_source_from_string(std::string_view text) noexcept;

// {
//   責務: [is_valid_identifier: 保存形式の1語として使える識別子かを確かめる],
//   処理: [1: 空でないことを確かめる] [2: 英数字と _ : . - だけからなるかを調べる],
//   引数: [value: 検証する文字列],
//   戻り値: [valid: 使えるなら真],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] bool is_valid_identifier(std::string_view value) noexcept;

// {
//   責務: [SourceOutcomeStats: 1つの木要素（ノードまたは辺）・1つのデータ源についての生の勝敗カウントを保持する],
//   処理: [1: 勝ち・負け・引き分けの回数を数える] [2: 平均と分散は生カウントから計算する],
//   フィールド: [visits: 訪問回数（勝ち+負け+引き分け）] [wins: 勝数] [losses: 敗数] [draws: 引分数]
//   補足: [価値は勝ち=+1、負け=-1、引き分け=0 で、カウントから合計と二乗和を再現できるため整数で保持する]
// }
struct SourceOutcomeStats {
    std::uint64_t visits{0};
    std::uint64_t wins{0};
    std::uint64_t losses{0};
    std::uint64_t draws{0};

    // {
    //   責務: [mean_value: 平均価値（勝ち=+1、負け=-1、引き分け=0）を返す],
    //   処理: [1: 訪問0なら0を返す] [2: (勝ち-負け)/訪問 を返す],
    //   引数: [なし],
    //   戻り値: [mean: [-1,1] の平均価値],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double mean_value() const noexcept;

    // {
    //   責務: [value_variance: 価値の母分散を返す],
    //   処理: [1: 訪問0なら0を返す] [2: 二乗平均から平均の二乗を引き、負の誤差は0に丸める],
    //   引数: [なし],
    //   戻り値: [variance: 0以上の分散],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double value_variance() const noexcept;
};

// {
//   責務: [SourceWeights: データ源ごとの重み（Recipe の source_weights に相当）を保持する],
//   フィールド: [weights: データ源の添字ごとの重み（0以上の有限値）]
// }
using SourceWeights = std::array<double, kDataSourceCount>;

// {
//   責務: [all_sources_weight: 全データ源を重み1で数える重みを返す],
//   処理: [1: 全要素を1にした配列を返す],
//   引数: [なし],
//   戻り値: [weights: 全要素1の重み],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] SourceWeights all_sources_weight() noexcept;

// {
//   責務: [WeightedView: 重みつきの見え方（view）の結果を保持する。生統計は変更しない],
//   フィールド: [visits: 生の訪問回数の合計（重みをかけない）] [mean_value: 重み平均の価値] [value_variance: 重み平均の分散] [weight_total: 重みつき訪問の合計]
// }
struct WeightedView {
    std::uint64_t visits{0};
    double mean_value{0.0};
    double value_variance{0.0};
    double weight_total{0.0};
};

// {
//   責務: [SourceStatsTable: 木要素ごとのデータ源別統計と、二重加算防止用の適用済み記録を保持する],
//   処理: [1: 生統計を要素・データ源ごとに加算する] [2: game_id と dataset_id の組を一度だけ適用する] [3: 重みつきの見え方を作る] [4: 保存形式で読み書きする],
//   フィールド: [stats_: 要素キーごとのデータ源別の生統計] [applied_: 適用済みの dataset_id と game_id の組]
//   補足: [要素キーはノード・辺の識別子。生統計は合算せず、重みは view の作成時にだけ掛ける]
// }
class SourceStatsTable {
  public:
    // {
    //   責務: [SourceStatsTable: 空の表を作る],
    //   戻り値: [table: 空の表],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    SourceStatsTable() = default;

    // {
    //   責務: [add_outcome: 木要素の1訪問分の勝敗を、データ源の生統計へ加算する],
    //   処理: [1: 要素キーを検証する] [2: 要素とデータ源の統計へ勝敗を1つ加える],
    //   引数: [entry_key: 要素キー（ノード・辺の識別子）] [source: データ源] [outcome_value: 勝ち=+1、負け=-1、引き分け=0],
    //   戻り値: [なし],
    //   副作用: [統計が変わる],
    //   エラー: [要素キーが不正、または outcome_value が -1,0,1 以外なら invalid_argument]
    // }
    void add_outcome(std::string_view entry_key, DataSource source, int outcome_value);

    // {
    //   責務: [mark_game_applied: game_id と dataset_id の組を適用済みにする。二重加算を防ぐ],
    //   処理: [1: 識別子を検証する] [2: 未適用なら記録して true を返す] [3: 適用済みなら何もせず false を返す],
    //   引数: [dataset_id: データセット識別子] [game_id: 対局識別子],
    //   戻り値: [applied: 今回初めて適用されたら真],
    //   副作用: [未適用なら適用済み記録が増える],
    //   エラー: [識別子が不正なら invalid_argument]
    // }
    [[nodiscard]] bool mark_game_applied(std::string_view dataset_id, std::string_view game_id);

    // {
    //   責務: [raw: 要素キーの、データ源別の生統計を返す],
    //   処理: [1: 要素キーの統計を探す] [2: 無ければ全データ源0の統計を返す],
    //   引数: [entry_key: 要素キー],
    //   戻り値: [stats: データ源ごとの生統計（添字はデータ源）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::array<SourceOutcomeStats, kDataSourceCount> raw(std::string_view entry_key) const;

    // {
    //   責務: [weighted_view: 要素キーについて、重みつきの見え方を作る。生統計は変えない],
    //   処理: [1: 重みを検証する] [2: 各データ源の訪問と平均に重みをかけて合計する] [3: 重み平均の価値と分散を作る],
    //   引数: [entry_key: 要素キー] [weights: データ源の重み（0以上の有限値）],
    //   戻り値: [view: 重みつきの見え方。重みの合計が0なら平均と分散は0],
    //   副作用: [なし],
    //   エラー: [重みが負または非有限なら invalid_argument]
    // }
    [[nodiscard]] WeightedView weighted_view(std::string_view entry_key, const SourceWeights& weights) const;

    // {
    //   責務: [entry_keys: 統計を持つ要素キーを昇順で返す],
    //   処理: [1: 内部の順序つき集合の鍵を返す],
    //   引数: [なし],
    //   戻り値: [keys: 要素キーの一覧],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<std::string> entry_keys() const;

    // {
    //   責務: [applied_games: 適用済みの (dataset_id, game_id) を昇順で返す],
    //   処理: [1: 適用済み記録を返す],
    //   引数: [なし],
    //   戻り値: [games: 適用済みの組の一覧],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::set<std::pair<std::string, std::string>>& applied_games() const noexcept;

    // {
    //   責務: [to_text: 表を保存形式（KADOKA_SOURCE_STATS 1）の全文にする],
    //   処理: [1: ヘッダを書く] [2: 適用済みの組を書く] [3: 要素とデータ源ごとの生統計を昇順で書く],
    //   引数: [なし],
    //   戻り値: [text: 保存形式の全文],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string to_text() const;

    // {
    //   責務: [from_text: 保存形式の文字列から表を復元する],
    //   処理: [1: ヘッダと版を確認する] [2: 各行を検証して取り込む] [3: 不正な行があれば拒否する],
    //   引数: [data: 保存形式の全文],
    //   戻り値: [table: 復元した表],
    //   副作用: [なし],
    //   エラー: [ヘッダ・行の形式・値が不正なら invalid_argument]
    // }
    [[nodiscard]] static SourceStatsTable from_text(std::string_view data);

  private:
    struct Entry {
        std::array<SourceOutcomeStats, kDataSourceCount> per_source{};
    };

    std::map<std::string, Entry, std::less<>> stats_{};
    std::set<std::pair<std::string, std::string>> applied_{};
};

} // namespace kadoka::tree_training
