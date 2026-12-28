#pragma once
#include "kadoka/tree/pure_tree.hpp"
#include "kadoka/tree/tree_training.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::tree {

/* {"責務": {"Line": "開始局面からの着手列（USI表記などの文字列）を表す"}} */
using Line = std::vector<std::string>;

/*
{
  "責務": {"TreeGame": "探索と自己対局が使うゲーム規則の境界。局面は開始局面からの着手列で指定する"},
  "処理": ["合法手・終局結果・局面識別子を返す"],
  "補足": ["着手列には履歴が含まれるため、千日手も実装側で判定できる。着手は Pure Tree が受け付ける USI の形の文字列にする"]
}
*/
class TreeGame {
  public:
    /* {"責務": {"~TreeGame": "派生型を安全に破棄する"}} */
    virtual ~TreeGame() = default;
    /* {"責務": {"legal_moves": "合法手を返す"}, "引数": {"line": "着手列"}, "戻り値": ["合法手（空なら指せない）"]} */
    [[nodiscard]] virtual std::vector<std::string> legal_moves(const Line& line) const = 0;
    /* {"責務": {"outcome": "終局なら手番側の結果を返す"}, "引数": {"line": "着手列"}, "戻り値": ["1勝ち・0引分・-1負け。未終局はnullopt"]} */
    [[nodiscard]] virtual std::optional<int> outcome(const Line& line) const = 0;
    /* {"責務": {"position_key": "局面識別子を返す"}, "引数": {"line": "着手列"}, "戻り値": ["空でない識別子"]} */
    [[nodiscard]] virtual std::string position_key(const Line& line) const = 0;
};

/*
{
  "責務": {"SourceWeights": "出所ごとの重み。TreeSource の値を添字とする"},
  "補足": ["生の出所別統計は変えず、この重みで view を作る。imported_model の既定は0"]
}
*/
using SourceWeights = std::array<double, kTreeSourceCount>;

/*
{
  "責務": {"WeightedStats": "重みを掛けた出所別統計の view を保持する"},
  "フィールド": {"visits": "重み付き訪問数", "wins": "重み付き勝数", "losses": "重み付き敗数", "draws": "重み付き引分数",
                 "mean_value": "平均評価値", "value_variance": "評価値の分散"}
}
*/
struct WeightedStats {
    double visits{0.0};
    double wins{0.0};
    double losses{0.0};
    double draws{0.0};
    double mean_value{0.0};
    double value_variance{0.0};
};

/*
{
  "責務": {"weighted_view": "出所別統計を重みで合成する。元の統計は変更しない"},
  "処理": ["出所ごとに訪問・勝敗・評価値の和・二乗和へ重みを掛けて足す", "引分は訪問から勝敗を引いて求める"],
  "引数": {"table": "出所別統計", "square_sums": "出所ごとの二乗和（なければnullptr。分散は0）", "weights": "重み"},
  "戻り値": ["合成した view"],
  "エラー": ["負または非有限の重みは std::invalid_argument"]
}
*/
[[nodiscard]] WeightedStats weighted_view(const SourceStatsTable& table,
                                          const std::array<double, kTreeSourceCount>* square_sums,
                                          const SourceWeights& weights);

/*
{
  "責務": {"SearchConfig": "願いの大樹 v1 の探索設定（チューニング対象）を保持する"},
  "フィールド": {"strategy": "uct または puct", "exploration": "探索係数", "simulations": "予算（シミュレーション数）",
                 "expansion_threshold": "葉を展開するまでの訪問数", "value_mix": "葉評価で学習・発見的評価が占める割合（残りは木の実測値）",
                 "resign_threshold": "根の価値がこの値の符号反転未満なら投了。1以上で無効",
                 "max_plies": "この手数で引分", "sample_plies": "学習時に訪問分布から抽選する手数（根の探索ノイズ）",
                 "weights": "出所の重み（view の正本）"}
}
*/
struct SearchConfig {
    std::string strategy{"uct"};
    double exploration{1.4};
    std::uint32_t simulations{64};
    std::uint32_t expansion_threshold{1};
    double value_mix{0.5};
    double resign_threshold{1.0};
    std::uint32_t max_plies{256};
    std::uint32_t sample_plies{0};
    SourceWeights weights{1.0, 1.0, 1.0, 1.0, 0.0};
};

/* {"責務": {"validate_search_config": "設定の範囲を検査する"}, "引数": {"config": "設定"}, "エラー": ["不正なら std::invalid_argument"]} */
void validate_search_config(const SearchConfig& config);
/* {"責務": {"search_config_to_json": "設定を決定的なJSONにする"}, "引数": {"config": "設定"}, "戻り値": ["JSON文字列"]} */
[[nodiscard]] std::string search_config_to_json(const SearchConfig& config);
/* {"責務": {"search_config_from_json": "JSONから設定を復元して検査する"}, "引数": {"text": "JSON"}, "戻り値": ["設定"], "エラー": ["不正なら例外"]} */
[[nodiscard]] SearchConfig search_config_from_json(std::string_view text);
/* {"責務": {"search_config_hash": "設定JSONのSHA-256を返す"}, "引数": {"config": "設定"}, "戻り値": ["16進64桁"]} */
[[nodiscard]] std::string search_config_hash(const SearchConfig& config);

/*
{
  "責務": {"SearchHooks": "交換可能な葉評価・事前確率・取消の接続口"},
  "フィールド": {"evaluate": "手番側の評価値（-1〜1）。未設定なら木の実測値だけを使う",
                 "prior": "手の事前確率（PUCT用）。未設定なら一様", "cancel": "trueで探索を打ち切る"}
}
*/
struct SearchHooks {
    std::function<double(const Line&)> evaluate{};
    std::function<double(const Line&, const std::string&)> prior{};
    std::function<bool()> cancel{};
};

/* {"責務": {"MoveVisit": "根の候補手の訪問数と平均価値を保持する"}} */
struct MoveVisit {
    std::string move{};
    std::uint32_t visits{0};
    double mean_value{0.0};
};

/*
{
  "責務": {"SearchLog": "1回の探索の trace を保持する"},
  "フィールド": {"line": "根の着手列", "move": "選んだ手（指せなければ空）", "stop_reason": "budget・cancelled・terminal・no_legal_moves",
                 "seed": "seed", "config_hash": "設定hash", "root_value": "手番側の根の価値", "confidence": "最多訪問手の訪問割合",
                 "distribution": "根の訪問分布", "nodes": "探索で展開した節の数"}
}
*/
struct SearchLog {
    Line line{};
    std::string move{};
    std::string stop_reason{};
    std::uint64_t seed{0};
    std::string config_hash{};
    double root_value{0.0};
    double confidence{0.0};
    std::vector<MoveVisit> distribution{};
    std::size_t nodes{0};
};

/*
{
  "責務": {"search_tree": "蓄積した木を初期値にして UCT/PUCT 探索を行う"},
  "処理": ["根から戦略で子を選び、葉で終局値または葉評価を求めて符号を反転しながら戻す", "未知の局面は合法手を展開する",
           "最多訪問の手を選ぶ（同点は seed で混ぜた順の先頭）"],
  "引数": {"game": "規則", "tree": "蓄積木（変更しない）", "ledger": "二乗和", "line": "根の着手列", "config": "設定",
           "hooks": "接続口", "seed": "seed"},
  "戻り値": ["探索の trace"],
  "エラー": ["不正な設定・評価値は std::invalid_argument"]
}
*/
[[nodiscard]] SearchLog search_tree(const TreeGame& game, const PureTree& tree, const TrainingLedger& ledger,
                                    const Line& line, const SearchConfig& config, const SearchHooks& hooks,
                                    std::uint64_t seed);

/*
{
  "責務": {"GameRecord": "自己対局・リーグ・棋譜取込で共通の1局の記録"},
  "フィールド": {"game_id": "対局ID", "dataset_id": "データセットID", "source": "出所", "moves": "着手列",
                 "first_player_result": "先手視点の結果（1・0・-1）"}
}
*/
struct GameRecord {
    std::string game_id{};
    std::string dataset_id{};
    TreeSource source{TreeSource::self};
    Line moves{};
    int first_player_result{0};
};

/*
{
  "責務": {"TreeTrainingBaseModel": "対局と探索ログを生成し、木を更新する機械的なベースモデル（公式対局モデルではない）"},
  "フィールド": {"seed": "seed", "config": "探索設定", "tree": "蓄積木", "ledger": "加算履歴", "games_played": "自己対局の通し番号"}
}
*/
struct TreeTrainingBaseModel {
    std::uint64_t seed{1};
    SearchConfig config{};
    PureTree tree{PureTree::empty()};
    TrainingLedger ledger{};
    std::uint64_t games_played{0};

    /*
    {
      "責務": {"ingest": "対局を木へ加える。途中で失敗した場合は状態を変えない"},
      "処理": ["重複を飛ばし、手順の節と辺を木へ追加して出所別に加算する"],
      "引数": {"game": "規則", "records": "対局"},
      "戻り値": ["加算した対局数"],
      "エラー": ["非合法手・不正な結果は std::invalid_argument"]
    }
    */
    std::size_t ingest(const TreeGame& game, const std::vector<GameRecord>& records);

    /*
    {
      "責務": {"self_play": "自己対局を指定数だけ行い、木へ加える"},
      "処理": ["seed と通し番号から手ごとの seed を作る", "sample_plies までは訪問分布から抽選し、以降は最多訪問手を指す", "投了と最大手数を適用する"],
      "引数": {"game": "規則", "count": "対局数", "dataset_id": "データセットID", "hooks": "接続口", "logs": "探索ログの出力先（nullptr可）"},
      "戻り値": ["生成した対局"],
      "副作用": ["tree・ledger・games_played を更新する。cancel された対局は捨てる"]
    }
    */
    std::vector<GameRecord> self_play(const TreeGame& game, std::size_t count, const std::string& dataset_id,
                                      const SearchHooks& hooks, std::vector<SearchLog>* logs = nullptr);
};

/*
{
  "責務": {"save_checkpoint": "状態を一時ディレクトリへ書いて置き換える"},
  "引数": {"directory": "保存先", "model": "状態"},
  "エラー": ["書込み失敗は例外"]
}
*/
void save_checkpoint(const std::filesystem::path& directory, const TreeTrainingBaseModel& model);
/* {"責務": {"load_checkpoint": "状態を復元する"}, "引数": {"directory": "保存先"}, "戻り値": ["状態"], "エラー": ["欠落・破損は例外"]} */
[[nodiscard]] TreeTrainingBaseModel load_checkpoint(const std::filesystem::path& directory);

/* {"責務": {"source_stats_to_json": "加算履歴と二乗和（source_stats.dat）を直列化する"}, "引数": {"ledger": "履歴"}, "戻り値": ["JSON"]} */
[[nodiscard]] std::string source_stats_to_json(const TrainingLedger& ledger);
/* {"責務": {"source_stats_from_json": "source_stats.dat を復元する"}, "引数": {"text": "JSON"}, "戻り値": ["履歴"], "エラー": ["破損は例外"]} */
[[nodiscard]] TrainingLedger source_stats_from_json(std::string_view text);

/*
{
  "責務": {"DatasetExport": "探索ログを Dataset Pool へ出すときの指定"},
  "フィールド": {"dataset_id": "ID", "directory": "ログ出力先", "created_at": "UTC日時（YYYY-MM-DDTHH:MM:SSZ）",
                 "license": "ライセンス", "role": "training か benchmark 等"}
}
*/
struct DatasetExport {
    std::string dataset_id{};
    std::filesystem::path directory{};
    std::string created_at{};
    std::string license{};
    bool evaluation_only{false};
};

/*
{
  "責務": {"export_search_logs": "探索ログを JSONL に書き、Dataset Registry へ登録する"},
  "引数": {"logs": "探索ログ", "config": "使った設定", "target": "出力指定", "registry_directory": "Registry の場所"},
  "戻り値": ["新規登録ならtrue。同じIDが登録済みならfalseで何も書き換えない"],
  "エラー": ["不正な指定・書込み失敗は例外"]
}
*/
bool export_search_logs(const std::vector<SearchLog>& logs, const SearchConfig& config, const DatasetExport& target,
                        const std::filesystem::path& registry_directory);

} /* namespace kadoka::shogi::tree */
