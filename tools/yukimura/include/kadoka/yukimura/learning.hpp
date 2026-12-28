#pragma once

// {
//   責務: [ユキムラの学習の入口（自己対局、教師の混合、学習データの元の選択、N局ごとの学習、採否、ジョブの開始・状態・停止・結果）を提供する（Issue #305）],
//   依存: [yukimura.hpp（学習・対局・判定）] [search.hpp（再評価の探索）],
//   補足: [League の棋譜は write_records の形式のファイルで受け取る。出力する側の接続は #517]
// }

#include "kadoka/yukimura/search.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::yukimura {

// 自分の対局が何局たまるごとに学習するか。仮値 #305（D-57）。
inline constexpr int kTrainTriggerGames = 200;
// 学習データの局のうち外部の棋譜が占める割合の上限（百分率、0〜99）。仮値 #305。
inline constexpr int kExternalRatioPercent = 50;
// 対局結果の教師値（勝ち +、負け −、引き分け 0）。仮値 #305。
inline constexpr int kResultScore = 1000;

// {
//   責務: [RecordSource: 棋譜の出所（自分の対局・League・乱数進行）]
// }
enum class RecordSource : std::uint8_t { own, league, random };

// {
//   責務: [GameRecord: 学習に使う1局（局面の列と勝者）を保持する],
//   フィールド: [source: 出所] [winner: 勝者（引き分けと未決は空）] [sfens: 指した順の局面]
// }
struct GameRecord {
    RecordSource source = RecordSource::own;
    std::optional<shogi::Color> winner{};
    std::vector<std::string> sfens{};
};

// {
//   責務: [DataSource: 学習データの元の選択（D-57）]
// }
enum class DataSource : std::uint8_t { league_all, own_games, auto_select, league_random_mix };

// {
//   責務: [TeacherMix: 教師値の混合の重み（合計は1以上）],
//   フィールド: [search: 深い探索の再評価] [result: 対局結果] [old_checkpoint: 旧版の静的評価]
//   補足: [指された手そのものは教師にしない。割合は仮値 #305]
// }
struct TeacherMix {
    int search = 70;         // 仮値 #305
    int result = 20;         // 仮値 #305
    int old_checkpoint = 10; // 仮値 #305
};

// {
//   責務: [JobOptions: 学習ジョブ1回の条件を保持する],
//   フィールド: [seed: 乱数の種] [self_games: start で指す自己対局の局数（0以上）] [trigger_games: 学習する局数の区切り（1以上）]
//   [match_games: 採否の対局数（2以上の偶数。kMinComparisonGames 未満では採用しない）] [opening_plies: 開始局面の手数]
//   [max_plies: 1局の手数の上限] [time_limit_ms: 1手の時間上限] [node_limit: 1手と再評価のノード上限] [relabel_depth: 再評価の深さ]
//   [sample_every: 何局面ごとに教師にするか] [initial_samples: 第0世代の教師の件数] [source: 学習データの元] [mix: 教師の混合],
//   補足: [数値の既定は仮値 #305。実測後に定める]
// }
struct JobOptions {
    std::uint32_t seed = 1;
    int self_games = kTrainTriggerGames;    // 仮値 #305
    int trigger_games = kTrainTriggerGames; // 仮値 #305
    int match_games = kMinComparisonGames;  // 仮値 #305
    int opening_plies = 8;                  // 仮値 #305
    int max_plies = 256;                    // 仮値 #305
    std::int64_t time_limit_ms = 10000;     // 仮値 #305
    std::int64_t node_limit = 2000;         // 仮値 #305
    int relabel_depth = 4;                  // 仮値 #305
    int sample_every = 4;                   // 仮値 #305
    int initial_samples = 200;              // 仮値 #305
    DataSource source = DataSource::auto_select;
    TeacherMix mix{};
};

// {
//   責務: [write_records: 棋譜を1局1行（出所・勝者・局面の列。区切りはタブ）で書く],
//   引数: [out: 書き込み先] [records: 棋譜],
//   副作用: [out に書く],
//   エラー: [書けなければ std::runtime_error]
// }
void write_records(std::ostream& out, const std::vector<GameRecord>& records);

// {
//   責務: [read_records: write_records の形式を読む],
//   引数: [in: 読み込み元],
//   戻り値: [records: 棋譜],
//   エラー: [列の不足、未知の出所・勝者、不正な局面は例外]
// }
[[nodiscard]] std::vector<GameRecord> read_records(std::istream& in);

// {
//   責務: [play_self_game: 乱数の開始局面から同じ重みどうしで1局指し、棋譜を返す],
//   引数: [network: 重み] [options: 開始手数・手数上限・時間とノードの上限] [game_seed: 開始局面の種] [cancel: 取消の旗（nullptr 可）],
//   戻り値: [record: 出所が own の棋譜（千日手と手数上限は引き分け）],
//   エラー: [条件が 0 以下なら std::invalid_argument]
// }
[[nodiscard]] GameRecord play_self_game(const Network& network, const JobOptions& options, std::uint32_t game_seed,
                                        const std::atomic<bool>* cancel = nullptr);

// {
//   責務: [select_records: 学習データの元に応じて棋譜を選ぶ],
//   処理: [1: auto は自分の対局が trigger_games 未満なら league_random_mix、以降は own_games]
//   [2: league_all は League の全局と自分の対局] [3: league_random_mix は League の局と同じ数（League が無ければ trigger_games）の乱数進行の局]
//   [4: 自分の対局が trigger_games 以上なら、League の局を kExternalRatioPercent 以内に新しい順で切り詰める],
//   引数: [own: 自分の対局] [league: League の局] [source: 選択] [trigger_games: 区切りの局数] [seed: 乱数進行の種] [plies: 乱数進行の手数],
//   戻り値: [records: 学習に使う棋譜]
// }
[[nodiscard]] std::vector<GameRecord> select_records(const std::vector<GameRecord>& own,
                                                     const std::vector<GameRecord>& league, DataSource source,
                                                     int trigger_games, std::uint32_t seed, int plies);

// {
//   責務: [make_mixed_samples: 棋譜の局面を深い探索で再評価し、対局結果と旧版の評価を混ぜて教師データを作る],
//   処理: [1: sample_every 局面ごとに取り出し、合法手の無い局面は捨てる] [2: relabel_depth の探索値を求める]
//   [3: 対局結果（乱数進行の局は使わない）と旧版の静的評価を重みで平均する] [4: ±3000 に丸める],
//   引数: [records: 棋譜] [old_network: 旧版の重み] [options: 条件] [cancel: 取消の旗（nullptr 可）],
//   戻り値: [samples: 教師データ],
//   エラー: [混合の重みが負か合計0、sample_every が0以下なら std::invalid_argument]
// }
[[nodiscard]] std::vector<TrainingSample> make_mixed_samples(const std::vector<GameRecord>& records,
                                                             const Network& old_network, const JobOptions& options,
                                                             const std::atomic<bool>* cancel = nullptr);

// {
//   責務: [should_adopt: 判定が「新版が良い」の時だけ採用する],
//   引数: [judgement: 比較の判定],
//   戻り値: [adopt: 採用するなら true]
// }
[[nodiscard]] bool should_adopt(const ComparisonJudgement& judgement);

// {
//   責務: [start_job: 作業場所で第0世代の用意、自己対局、区切りに達した時の学習・対局・採否を行う],
//   処理: [1: champion.nnue が無ければ乱数の重みを代替の教師で学習して作る] [2: self_games 局を指して own.games に足す]
//   [3: trigger_job を行う] [4: stop ファイルがあれば局の区切りで止める] [5: status.txt を更新する],
//   引数: [directory: 作業場所] [options: 条件],
//   戻り値: [state: 終了時の状態（"idle" か "stopped"）],
//   副作用: [作業場所にファイルを書く。開始時に stop ファイルを消す],
//   エラー: [読み書きの失敗は例外（status.txt は "failed"）]
// }
std::string start_job(const std::filesystem::path& directory, const JobOptions& options);

// {
//   責務: [trigger_job: 未学習の自分の対局が区切りに達していれば、学習して旧版と対局させ、採否を記録する],
//   処理: [1: 局数を調べる] [2: 学習データを選んで新版を作る] [3: 2局ずつ対局し stop を調べる] [4: 判定して history.tsv に書き、採用なら champion.nnue を置き換える],
//   引数: [directory: 作業場所] [options: 条件],
//   戻り値: [trained: 学習と判定まで行ったら true（区切り未満、champion が無い、停止した時は false）],
//   副作用: [作業場所にファイルを書く]
// }
bool trigger_job(const std::filesystem::path& directory, const JobOptions& options);

// {
//   責務: [request_stop: 実行中のジョブに停止を頼む],
//   引数: [directory: 作業場所],
//   副作用: [stop ファイルを作る]
// }
void request_stop(const std::filesystem::path& directory);

// {
//   責務: [job_status: 作業場所の状態を返す],
//   引数: [directory: 作業場所],
//   戻り値: [state: status.txt の内容（無ければ "none"）]
// }
[[nodiscard]] std::string job_status(const std::filesystem::path& directory);

// {
//   責務: [job_result: 世代ごとの結果の記録を返す],
//   引数: [directory: 作業場所],
//   戻り値: [history: history.tsv の内容（無ければ空）]
// }
[[nodiscard]] std::string job_result(const std::filesystem::path& directory);

} // namespace kadoka::yukimura
