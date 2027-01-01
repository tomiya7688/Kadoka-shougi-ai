#pragma once

// {
//   責務: [涙のハートゴーレムの後悔最小化の共通部品（regret matching、Vanilla / CFR+ / DCFR の更新則、情報集合ごとの表、artifact の保存形式、手動調整シート）を提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::tears_golem {

// {
//   責務: [RegretVariant: 後悔の累積と平均戦略の重みの付け方を選ぶ更新則],
//   処理: [1: kVanilla は割引なしの通常の CFR] [2: kCfrPlus は後悔を0未満に切り上げ、平均戦略を反復番号で重み付けする] [3: kDiscounted は Discounted CFR（DCFR）の割引を使う]
// }
enum class RegretVariant {
    kVanilla,
    kCfrPlus,
    kDiscounted,
};

// {
//   責務: [CfrConfig: 更新則と DCFR の割引指数を保持する。既定値は DCFR 論文（Brown & Sandholm 2019）の推奨値であり、学習で自動変更しない],
//   フィールド: [variant: 更新則] [dcfr_alpha: 正の後悔の割引指数（0以上の有限値）] [dcfr_beta: 負の後悔の割引指数（0以上の有限値）] [dcfr_gamma: 平均戦略の割引指数（0以上の有限値）]
// }
struct CfrConfig {
    RegretVariant variant = RegretVariant::kVanilla;
    double dcfr_alpha = 1.5;
    double dcfr_beta = 0.0;
    double dcfr_gamma = 2.0;
};

// {
//   責務: [variant_name: 更新則の保存名を返す（artifact と調整シートで使う）],
//   処理: [1: kVanilla は vanilla、kCfrPlus は cfr_plus、kDiscounted は discounted を返す],
//   引数: [variant: 更新則],
//   戻り値: [name: 保存名],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string_view variant_name(RegretVariant variant) noexcept;

// {
//   責務: [parse_variant: 保存名から更新則を復元する],
//   処理: [1: vanilla / cfr_plus / discounted のどれかを照合する] [2: 無ければ例外],
//   引数: [name: 保存名],
//   戻り値: [variant: 更新則],
//   副作用: [なし],
//   エラー: [未知の保存名なら std::invalid_argument]
// }
[[nodiscard]] RegretVariant parse_variant(std::string_view name);

// {
//   責務: [validate_cfr_config: 設定値が有限かつ範囲内か検査する],
//   処理: [1: DCFR の3つの指数が有限かつ0以上か確かめる],
//   引数: [config: 検査する設定],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [範囲外または非有限なら std::invalid_argument]
// }
void validate_cfr_config(const CfrConfig& config);

// {
//   責務: [regret_matching: 後悔の列から行動確率を作る（正の後悔に比例し、全て0以下なら一様）],
//   処理: [1: 0より大きい後悔の総和を求める] [2: 総和が正なら後悔に比例した確率にする] [3: 総和が0なら一様な確率にする],
//   引数: [regrets: 行動ごとの累積後悔],
//   戻り値: [probabilities: 行動確率（合計1）。空入力なら空],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<double> regret_matching(std::span<const double> regrets);

// {
//   責務: [dcfr_positive_factor: DCFR で正の後悔に掛ける割引係数 t^alpha / (t^alpha + 1) を返す],
//   処理: [1: 反復番号 t の alpha 乗を求める] [2: t^alpha / (t^alpha + 1) を返す],
//   引数: [iteration: 1始まりの反復番号] [alpha: 正の後悔の割引指数],
//   戻り値: [factor: 割引係数],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double dcfr_positive_factor(std::uint64_t iteration, double alpha) noexcept;

// {
//   責務: [dcfr_negative_factor: DCFR で負の後悔に掛ける割引係数 t^beta / (t^beta + 1) を返す],
//   処理: [1: 反復番号 t の beta 乗を求める] [2: t^beta / (t^beta + 1) を返す],
//   引数: [iteration: 1始まりの反復番号] [beta: 負の後悔の割引指数],
//   戻り値: [factor: 割引係数],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double dcfr_negative_factor(std::uint64_t iteration, double beta) noexcept;

// {
//   責務: [dcfr_strategy_factor: DCFR で平均戦略の累積に掛ける割引係数 (t / (t + 1))^gamma を返す],
//   処理: [1: t / (t + 1) を求める] [2: gamma 乗する],
//   引数: [iteration: 1始まりの反復番号] [gamma: 平均戦略の割引指数],
//   戻り値: [factor: 割引係数],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] double dcfr_strategy_factor(std::uint64_t iteration, double gamma) noexcept;

// {
//   責務: [InfoSetEntry: 1つの情報集合の累積後悔と平均戦略の分子を保持する],
//   フィールド: [regret_sum: 行動ごとの累積後悔] [strategy_sum: 行動ごとの平均戦略の累積（重み付き）]
// }
struct InfoSetEntry {
    std::vector<double> regret_sum{};
    std::vector<double> strategy_sum{};
};

// {
//   責務: [RegretTable: 情報集合の識別子から累積後悔と平均戦略の累積を引く表],
//   処理: [1: ensure で行動数つきの項目を作る（既存なら行動数の一致を検査）] [2: find で読み取る],
//   フィールド: [entries_: 情報集合の識別子ごとの項目（std::map で安定した順序）]
// }
class RegretTable {
  public:
    // {
    //   責務: [ensure: 情報集合の項目を返す。無ければ行動数ぶんの0で作る],
    //   処理: [1: 既存項目を探す] [2: 無ければ action_count 個の0で作る] [3: 既存の行動数が違えば拒否する],
    //   引数: [key: 情報集合の識別子] [action_count: 行動数（1以上）],
    //   戻り値: [entry: 項目への参照],
    //   副作用: [表に項目を追加する],
    //   エラー: [行動数が0、または既存と不一致なら std::invalid_argument]
    // }
    InfoSetEntry& ensure(const std::string& key, std::size_t action_count);

    // {
    //   責務: [find: 情報集合の項目を読み取り専用で探す],
    //   処理: [1: 識別子で表を探す],
    //   引数: [key: 情報集合の識別子],
    //   戻り値: [entry: 見つかった項目。無ければ nullptr],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const InfoSetEntry* find(const std::string& key) const;

    // {
    //   責務: [entries: 全項目を識別子順で返す（読み取り専用）],
    //   戻り値: [entries: 識別子から項目への表],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const std::map<std::string, InfoSetEntry>& entries() const noexcept;

    // {
    //   責務: [mutable_entries: 割引など一括更新のために全項目を可変で返す],
    //   戻り値: [entries: 識別子から項目への表],
    //   副作用: [呼び出し側が項目を書き換えうる],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::map<std::string, InfoSetEntry>& mutable_entries() noexcept;

  private:
    std::map<std::string, InfoSetEntry> entries_{};
};

// {
//   責務: [ArtifactMeta: artifact に記録する付随情報（ゲームアダプタ版・更新則・反復数）],
//   フィールド: [game_adapter: ゲームアダプタの版名] [variant: 更新則] [iteration: 完了した反復数]
// }
struct ArtifactMeta {
    std::string game_adapter{};
    RegretVariant variant = RegretVariant::kVanilla;
    std::uint64_t iteration = 0;
};

// {
//   責務: [serialize_regret_artifact: 累積後悔だけを独立した regret model の文字列にする],
//   処理: [1: ヘッダと meta を書く] [2: 識別子順に累積後悔を %.17g で書く（往復で値が変わらない）],
//   引数: [table: 表] [meta: 付随情報],
//   戻り値: [text: artifact の本文],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string serialize_regret_artifact(const RegretTable& table, const ArtifactMeta& meta);

// {
//   責務: [serialize_average_artifact: 平均戦略の累積だけを独立した average strategy model の文字列にする],
//   処理: [1: ヘッダと meta を書く] [2: 識別子順に平均戦略の累積を %.17g で書く],
//   引数: [table: 表] [meta: 付随情報],
//   戻り値: [text: artifact の本文],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string serialize_average_artifact(const RegretTable& table, const ArtifactMeta& meta);

// {
//   責務: [load_regret_artifact: regret model の本文を表に読み込む（平均戦略は0）],
//   処理: [1: ヘッダと meta を検査する] [2: 各行の値が有限かつ行動数が揃うか確かめる] [3: 識別子の重複と末尾の余りを拒否する],
//   引数: [text: artifact の本文] [meta: 読み込んだ付随情報の書き出し先],
//   戻り値: [table: 累積後悔を持つ表],
//   副作用: [meta に値を書く],
//   エラー: [形式・値・版が不正なら std::invalid_argument]
// }
[[nodiscard]] RegretTable load_regret_artifact(std::string_view text, ArtifactMeta& meta);

// {
//   責務: [load_average_artifact: average strategy model の本文を表に読み込む（累積後悔は0）],
//   処理: [1: ヘッダと meta を検査する] [2: 各行の値が有限かつ0以上か確かめる] [3: 識別子の重複と末尾の余りを拒否する],
//   引数: [text: artifact の本文] [meta: 読み込んだ付随情報の書き出し先],
//   戻り値: [table: 平均戦略の累積を持つ表],
//   副作用: [meta に値を書く],
//   エラー: [形式・値・版が不正なら std::invalid_argument]
// }
[[nodiscard]] RegretTable load_average_artifact(std::string_view text, ArtifactMeta& meta);

// {
//   責務: [TuningSheet: 人が編集する手動の調整シート。学習や自動処理は値を書き換えない],
//   処理: [1: 既定値は CfrConfig と reanalysis_capacity] [2: 読み込みは明示的に parse_tuning_sheet を呼んだ時だけ行う],
//   フィールド: [cfr: 更新則と割引指数] [reanalysis_capacity: 1回の再解析で選ぶ局面数（仮の値。#309 で実測後に確定）] [evidence: 根拠のリーグ結果の参照名（任意の文字列）]
// }
struct TuningSheet {
    CfrConfig cfr{};
    std::size_t reanalysis_capacity = 16;
    std::string evidence{};
};

// {
//   責務: [parse_tuning_sheet: key=value 形式の調整シートを読む],
//   処理: [1: 行ごとに key=value を分ける] [2: 既知のキーだけを受け付け、同じキーの重複を拒否する] [3: 数値は有限値として読む] [4: 読んだ値を validate_cfr_config で検査する],
//   引数: [text: シート本文（空行と # で始まる行は無視）],
//   戻り値: [sheet: 読んだ調整シート（書かれなかった項目は既定値）],
//   副作用: [なし],
//   エラー: [未知のキー・重複・数値の不正・範囲外なら std::invalid_argument]
// }
[[nodiscard]] TuningSheet parse_tuning_sheet(std::string_view text);

} // namespace kadoka::tears_golem
