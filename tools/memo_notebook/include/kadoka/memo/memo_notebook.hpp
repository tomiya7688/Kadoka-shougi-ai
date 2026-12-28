#pragma once

#include "kadoka/ai_package/path_history.hpp"
#include "kadoka/best/champion_gate.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/model_registry/model_registry.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <map>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// 誰かのメモ帳（Issue #441）の公開インターフェースです。
namespace kadoka::memo {

// CellKey の抽象化の版です。特徴の定義や区切りを変える時は増やします。
inline constexpr std::uint32_t kAbstractionVersion = 1;

/*
{
  "責務": { "CellKey": "粗いアーカイブ鍵。抽象化の版と固定順の特徴列を持つ" },
  "フィールド": {
    "abstraction_version": "抽象化の版",
    "features": "0-5: 先手と後手の駒数（敵陣側・中段・手前の3区域）, 6-7: 玉の区域, 8-9: 持ち駒の有無, 10: 進行度, 11-12: 飛車の筋の区域（戦型）, 13-14: 玉の周囲の味方駒数（守り）, 15-16: 敵陣内の駒数（攻め）"
  }
}
*/
struct CellKey {
    std::uint32_t abstraction_version{kAbstractionVersion};
    std::array<std::uint8_t, 17> features{};

    /*
    {
      "責務": { "text": "版と特徴列を、衝突を確かめられる文字列にする" },
      "戻り値": { "text": "v<版>:<特徴を . で区切った列>" }
    }
    */
    [[nodiscard]] std::string text() const;
    friend bool operator==(const CellKey&, const CellKey&) = default;
};

/*
{
  "責務": { "make_cell_key": "局面から粗いアーカイブ鍵を作る" },
  "引数": { "position": "対象の局面" },
  "戻り値": { "key": "現在の抽象化の版の CellKey" }
}
*/
[[nodiscard]] CellKey make_cell_key(const shogi::Position& position);

/*
{
  "責務": { "Replay": "初期局面から着手列を再生した結果を保持する" },
  "フィールド": { "positions": "初期局面と各着手後の局面", "exact_history_key": "経路履歴 v1 の identity()" }
}
*/
struct Replay {
    std::vector<shogi::Position> positions;
    std::string exact_history_key;
};

/*
{
  "責務": { "replay_moves": "合法手判定で一手ずつ進めて局面と履歴を復元する" },
  "引数": { "initial_sfen": "初期局面", "moves_usi": "USI の着手列" },
  "戻り値": { "replay": "局面列と完全な履歴の鍵" },
  "エラー": { "std::invalid_argument": "合法でない着手が含まれる、または SFEN が不正" }
}
*/
[[nodiscard]] Replay replay_moves(const std::string& initial_sfen, const std::vector<std::string>& moves_usi);

/*
{
  "責務": { "Source": "記録が自己生成か外部 seed かを区別する" }
}
*/
enum class Source : std::uint8_t { self_generated, external_seed };

/*
{
  "責務": { "ReachClass": "発見経路が誰の協力に依存するかを区別する" },
  "補足": ["untested は未検証であり、到達不能を意味しない"]
}
*/
enum class ReachClass : std::uint8_t { untested, cooperative, opponent_specific, robust };

/*
{
  "責務": { "Outcome": "探索側（explorer_color）から見た経路の結果" }
}
*/
enum class Outcome : std::uint8_t { unknown, win, loss, draw };

/*
{
  "責務": { "CellRecord": "archive の代表局面1件" },
  "フィールド": {
    "coarse_key": "CellKey::text()", "exact_history_key": "経路履歴の identity()",
    "initial_sfen・moves_usi": "replay で復元する経路（trajectory）", "snapshot_sfen": "訓練用の高速化に使う局面",
    "parent": "親の coarse_key", "explorer_black": "探索側が先手か", "visits": "再訪に選んだ回数",
    "return_attempts・return_successes": "実戦到達の試行と成功", "frontier_count": "未探索の合法手の概数",
    "cost": "発見までの環境ステップ数", "novelty": "発見時の 1/(1+cellの訪問数)",
    "robustness": "相手の分岐に対する到達率（未検証は 1）", "source": "自己生成か外部 seed",
    "reach_class": "相手依存の分類", "outcome": "結果", "opponent_policy_version": "相手の版（自分で両側を指した場合は空）",
    "provenance": "生成方式の説明"
  }
}
*/
struct CellRecord {
    std::string coarse_key;
    std::string exact_history_key;
    std::string initial_sfen;
    std::vector<std::string> moves_usi;
    std::string snapshot_sfen;
    std::string parent;
    bool explorer_black{true};
    std::uint64_t visits{0};
    std::uint64_t return_attempts{0};
    std::uint64_t return_successes{0};
    std::uint64_t frontier_count{0};
    std::uint64_t cost{0};
    double novelty{1.0};
    double robustness{1.0};
    Source source{Source::self_generated};
    ReachClass reach_class{ReachClass::untested};
    Outcome outcome{Outcome::unknown};
    std::string opponent_policy_version;
    std::string provenance;
};

/*
{
  "責務": { "restore_record": "記録を replay で復元し、局面と履歴を照合する" },
  "引数": { "record": "復元する記録" },
  "戻り値": { "replay": "照合に通った再生結果" },
  "エラー": { "std::runtime_error": "履歴の鍵または snapshot が再生結果と一致しない", "std::invalid_argument": "着手が合法でない" }
}
*/
[[nodiscard]] Replay restore_record(const CellRecord& record);

/*
{
  "責務": { "ArchiveLimits": "archive の容量上限" },
  "フィールド": { "max_cells": "cell 数の上限（2以上）", "max_representatives": "cell ごとの代表数の上限（1以上）" }
}
*/
struct ArchiveLimits {
    std::size_t max_cells{4096};        // 仮の値（#441）
    std::size_t max_representatives{4}; // 仮の値（#441）
};

/*
{
  "責務": { "Cell": "同じ粗い鍵を持つ代表の集まり" },
  "フィールド": { "visits": "この cell に到達した回数", "representatives": "Pareto 基準で残した代表" }
}
*/
struct Cell {
    std::uint64_t visits{0};
    std::vector<CellRecord> representatives;
};

/*
{
  "責務": { "MemoArchive": "CellRecord を保存し、粗い鍵で取り出し、容量上限で代表を置き換える" },
  "処理": [
    "同じ経路の記録は重複として扱う",
    "出所・探索側・初手が同じ代表の間で、短さ・結果・再訪成功率のすべてで劣るものは残さない",
    "上限を超えた代表は経路の多様性が最も低いものから外す",
    "cell 数の上限を超えたら、再訪価値と再生成費用の低い cell を退避する（root は残す）"
  ]
}
*/
class MemoArchive {
  public:
    /*
    {
      "責務": { "MemoArchive": "容量上限を指定して空の archive を作る" },
      "引数": { "limits": "容量上限" },
      "エラー": { "std::invalid_argument": "上限が下限未満" }
    }
    */
    explicit MemoArchive(ArchiveLimits limits = {});

    /*
    {
      "責務": { "add": "記録を cell へ追加し、到達回数を数える" },
      "引数": { "record": "追加する記録" },
      "戻り値": { "kept": "代表として残れば true。重複や劣後なら false" },
      "副作用": ["上限超過時は代表や cell を退避する"]
    }
    */
    bool add(CellRecord record);

    /*
    {
      "責務": { "find": "粗い鍵の cell を返す" },
      "引数": { "coarse_key": "CellKey::text()" },
      "戻り値": { "cell": "cell、無ければ nullptr" }
    }
    */
    [[nodiscard]] Cell* find(const std::string& coarse_key);

    /*
    { "責務": { "cells": "鍵の順の cell 一覧を返す" }, "戻り値": { "cells": "読み取り専用の map" } }
    */
    [[nodiscard]] const std::map<std::string, Cell>& cells() const noexcept {
        return cells_;
    }
    /*
    { "責務": { "limits": "容量上限を返す" }, "戻り値": { "limits": "容量上限" } }
    */
    [[nodiscard]] const ArchiveLimits& limits() const noexcept {
        return limits_;
    }
    /*
    { "責務": { "evicted_cells": "退避した cell 数を返す" }, "戻り値": { "count": "累計" } }
    */
    [[nodiscard]] std::uint64_t evicted_cells() const noexcept {
        return evicted_;
    }

    /*
    {
      "責務": { "serialize": "archive を版つきのバイト列にする" },
      "戻り値": { "bytes": "kadoka.memo_archive.v1" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "deserialize": "保存したバイト列から archive を復元する" },
      "引数": { "bytes": "serialize() の出力" },
      "戻り値": { "archive": "復元した archive" },
      "エラー": { "std::invalid_argument": "形式や版が違う、または壊れている" }
    }
    */
    [[nodiscard]] static MemoArchive deserialize(std::string_view bytes);

  private:
    ArchiveLimits limits_;
    std::map<std::string, Cell> cells_;
    std::string root_key_;
    std::uint64_t evicted_{0};
};

/*
{
  "責務": { "Opponent": "相手の合法な応答を返す接続口。リーグの相手（#428）はここに実装する" }
}
*/
class Opponent {
  public:
    virtual ~Opponent() = default;
    /*
    { "責務": { "version": "相手の方策の版を返す" }, "戻り値": { "version": "記録に残す識別名" } }
    */
    [[nodiscard]] virtual std::string version() const = 0;
    /*
    {
      "責務": { "reply": "合法手の中から応答を選ぶ" },
      "引数": { "position": "相手番の局面", "legal": "空でない合法手", "rng": "再現用の乱数" },
      "戻り値": { "move": "legal のいずれか" }
    }
    */
    [[nodiscard]] virtual shogi::Move reply(const shogi::Position& position, const std::vector<shogi::Move>& legal,
                                            std::mt19937_64& rng) = 0;
};

/*
{
  "責務": { "RandomOpponent": "一様ランダムに応答する相手（最も弱い強さ）" }
}
*/
class RandomOpponent final : public Opponent {
  public:
    [[nodiscard]] std::string version() const override;
    [[nodiscard]] shogi::Move reply(const shogi::Position& position, const std::vector<shogi::Move>& legal,
                                    std::mt19937_64& rng) override;
};

/*
{
  "責務": { "GreedyOpponent": "取る駒の価値と成りを優先して応答する相手（別の戦型）" }
}
*/
class GreedyOpponent final : public Opponent {
  public:
    [[nodiscard]] std::string version() const override;
    [[nodiscard]] shogi::Move reply(const shogi::Position& position, const std::vector<shogi::Move>& legal,
                                    std::mt19937_64& rng) override;
};

/*
{
  "責務": { "EngineOpponent": "既存の Engine を相手として使う接続" },
  "補足": ["engine は借用する。合法でない手を返した場合は最初の合法手にする"]
}
*/
class EngineOpponent final : public Opponent {
  public:
    /*
    {
      "責務": { "EngineOpponent": "使う Engine と探索制限を指定する" },
      "引数": { "engine": "借用する Engine", "limits": "1手の探索制限" }
    }
    */
    EngineOpponent(shogi::Engine& engine, shogi::SearchLimits limits) : engine_(engine), limits_(limits) {}
    [[nodiscard]] std::string version() const override;
    [[nodiscard]] shogi::Move reply(const shogi::Position& position, const std::vector<shogi::Move>& legal,
                                    std::mt19937_64& rng) override;

  private:
    shogi::Engine& engine_;
    shogi::SearchLimits limits_;
};

/*
{
  "責務": { "Variant": "同じ予算で比べる構成。full 以外は ablation" }
}
*/
enum class Variant : std::uint8_t { full, random_search, novelty_only, no_archive, no_return, no_robustification };

/*
{
  "責務": { "variant_name": "構成の固定名を返す" },
  "引数": { "variant": "構成" },
  "戻り値": { "name": "小文字の名前" }
}
*/
[[nodiscard]] std::string_view variant_name(Variant variant) noexcept;

/*
{
  "責務": { "RunnerConfig": "探索循環の設定" },
  "フィールド": {
    "initial_sfen": "開始局面（空は平手）", "seed": "乱数の種", "explore_depth": "1回の探索の手数",
    "max_path": "経路の手数の上限", "exploration_bias": "取り・成りを優先する確率", "variant": "構成",
    "limits": "archive の容量"
  }
}
*/
struct RunnerConfig {
    std::string initial_sfen;
    std::uint64_t seed{1};
    unsigned explore_depth{8};    // 仮の値（#441）
    unsigned max_path{200};       // 仮の値（#441）
    double exploration_bias{0.3}; // 仮の値（#441）
    Variant variant{Variant::full};
    ArchiveLimits limits{};

    /*
    { "責務": { "hash": "checkpoint の互換性を確かめる設定 hash" }, "戻り値": { "hash": "sha256: 接頭辞つき" } }
    */
    [[nodiscard]] std::string hash() const;
};

/*
{
  "責務": { "RunnerStats": "探索の記録" },
  "フィールド": {
    "iterations": "循環の回数", "env_steps": "進めた着手数（費用）", "visited": "到達した局面の延べ数",
    "new_cells": "未踏 cell の発見数", "duplicates": "代表にならなかった到達数",
    "restore_attempts・restore_successes": "replay 復元の試行と成功"
  }
}
*/
struct RunnerStats {
    std::uint64_t iterations{0};
    std::uint64_t env_steps{0};
    std::uint64_t visited{0};
    std::uint64_t new_cells{0};
    std::uint64_t duplicates{0};
    std::uint64_t restore_attempts{0};
    std::uint64_t restore_successes{0};
};

/*
{
  "責務": { "MemoRunner": "archive、return、explore、update の循環を回す訓練側の実行器" },
  "補足": ["opponent が null の場合は両側を自分で指し、共同到達経路（cooperative）として記録する"]
}
*/
class MemoRunner {
  public:
    /*
    {
      "責務": { "MemoRunner": "設定と相手を指定し、開始局面を root として登録する" },
      "引数": { "config": "設定", "opponent": "借用する相手。null は共同探索" }
    }
    */
    explicit MemoRunner(RunnerConfig config, Opponent* opponent = nullptr);

    /*
    {
      "責務": { "run": "環境ステップの予算を使い切るまで循環する" },
      "引数": { "step_budget": "追加で使う着手数" },
      "副作用": ["archive と統計と乱数状態を更新する"]
    }
    */
    void run(std::uint64_t step_budget);

    /*
    {
      "責務": { "add_seed": "外部の棋譜を seed として登録する" },
      "引数": { "moves_usi": "開始局面からの着手", "provenance": "出典と世代" },
      "戻り値": { "count": "代表として残った記録数" },
      "エラー": { "std::invalid_argument": "合法でない着手" }
    }
    */
    std::size_t add_seed(const std::vector<std::string>& moves_usi, const std::string& provenance);

    /*
    { "責務": { "archive": "archive を返す" }, "戻り値": { "archive": "記録の集まり" } }
    */
    [[nodiscard]] MemoArchive& archive() noexcept {
        return archive_;
    }
    /*
    { "責務": { "stats": "統計を返す" }, "戻り値": { "stats": "累計" } }
    */
    [[nodiscard]] const RunnerStats& stats() const noexcept {
        return stats_;
    }
    /*
    { "責務": { "config": "設定を返す" }, "戻り値": { "config": "設定" } }
    */
    [[nodiscard]] const RunnerConfig& config() const noexcept {
        return config_;
    }

    /*
    {
      "責務": { "save_checkpoint": "archive・乱数・統計と方策を checkpoint として保存する" },
      "引数": { "path": "新規ファイル", "policy_bytes": "MemoPolicy::serialize() の出力（空でもよい）" },
      "エラー": { "std::filesystem::filesystem_error": "既存ファイルや書き込みの失敗" }
    }
    */
    void save_checkpoint(const std::filesystem::path& path, const std::string& policy_bytes = {}) const;

    /*
    {
      "責務": { "load_checkpoint": "同じ設定の checkpoint から実行器の状態を戻す" },
      "引数": { "path": "保存したファイル" },
      "戻り値": { "policy_bytes": "保存時の方策" },
      "エラー": { "std::runtime_error": "破損、設定 hash や抽象化の版の不一致" }
    }
    */
    std::string load_checkpoint(const std::filesystem::path& path);

  private:
    struct Node {
        std::vector<std::string> moves;
        std::string parent;
        bool explorer_black{true};
    };
    [[nodiscard]] Node select();
    void explore(const Node& start);

    RunnerConfig config_;
    Opponent* opponent_;
    MemoArchive archive_;
    RunnerStats stats_;
    std::mt19937_64 rng_;
    Node cursor_;
};

/*
{
  "責務": { "ReachReport": "初期局面から相手の応答を含めて経路を再現した測定結果" },
  "フィールド": {
    "trials・successes": "試行と cell への到達", "deviated・recovered": "相手が経路を外れた試行と、その後の到達",
    "wilson_low・wilson_high": "到達率の95%区間（未試行は0と1）"
  }
}
*/
struct ReachReport {
    std::uint64_t trials{0};
    std::uint64_t successes{0};
    std::uint64_t deviated{0};
    std::uint64_t recovered{0};
    double wilson_low{0.0};
    double wilson_high{1.0};
};

/*
{
  "責務": { "measure_reach": "相手の分岐を含めて、記録の cell への実戦到達率を測る" },
  "処理": [
    "初期局面から探索側は経路の手を指し、相手は reply で応答する",
    "相手が外れた後、または経路の手が指せない時は、目標 cell に近づく合法手を選ぶ",
    "目標の粗い cell に達すれば成功"
  ],
  "引数": { "record": "対象の記録", "opponent": "相手", "trials": "試行回数", "seed": "乱数の種" },
  "戻り値": { "report": "到達と回復の集計" }
}
*/
[[nodiscard]] ReachReport measure_reach(const CellRecord& record, Opponent& opponent, unsigned trials,
                                        std::uint64_t seed);

/*
{
  "責務": { "robustify": "全記録を複数の相手で検証し、到達率と相手依存の分類を書き戻す" },
  "引数": {
    "archive": "対象", "opponents": "借用する相手（空にしない）", "trials": "相手ごとの試行回数",
    "seed": "乱数の種", "robust_threshold": "頑健とする相手ごとの到達率の下限"
  },
  "戻り値": { "reports": "相手の版ごとの合計" },
  "副作用": ["return_attempts、return_successes、robustness、reach_class を更新する"],
  "エラー": { "std::invalid_argument": "相手が無い、または試行が0" }
}
*/
std::map<std::string, ReachReport> robustify(MemoArchive& archive, const std::vector<Opponent*>& opponents,
                                             unsigned trials, std::uint64_t seed,
                                             double robust_threshold = 0.5); // 仮の値（#441）

/*
{
  "責務": { "MemoPolicy": "実戦で固定して使う方策。局面（手数を除く）ごとの着手の重みを持つ" },
  "補足": ["実戦では archive を参照しない"]
}
*/
class MemoPolicy {
  public:
    /*
    {
      "責務": { "clone_from": "発見経路の探索側の着手を重みつきで模倣する（behavior cloning）" },
      "処理": ["敗れた経路は使わない", "重みは結果の値と robustness の積"],
      "引数": { "archive": "発見経路", "include_external": "外部 seed も使うか" },
      "戻り値": { "policy": "蒸留した方策" }
    }
    */
    [[nodiscard]] static MemoPolicy clone_from(const MemoArchive& archive, bool include_external = false);

    /*
    {
      "責務": { "choose": "合法手から重みが最大の手を選ぶ。未知の局面は駒の価値で選ぶ" },
      "引数": { "position": "現在の局面" },
      "戻り値": { "move": "選んだ手。合法手が無ければ空の Move" },
      "補足": ["同じ局面には常に同じ手を返す"]
    }
    */
    [[nodiscard]] shogi::Move choose(const shogi::Position& position) const;

    /*
    {
      "責務": { "finetune": "相手との対局結果で、使った手の重みを増減する（自己対局 fine-tuning）" },
      "引数": { "opponent": "相手", "games": "対局数（先後を交互）", "seed": "乱数の種", "max_plies": "打ち切り手数" },
      "副作用": ["重みを更新する。0 未満にはしない"]
    }
    */
    void finetune(Opponent& opponent, unsigned games, std::uint64_t seed, unsigned max_plies = 256);

    /*
    { "責務": { "size": "重みを持つ局面の数" }, "戻り値": { "size": "局面数" } }
    */
    [[nodiscard]] std::size_t size() const noexcept {
        return weights_.size();
    }
    /*
    { "責務": { "serialize": "方策を版つきのバイト列にする" }, "戻り値": { "bytes": "kadoka.memo_policy.v1" } }
    */
    [[nodiscard]] std::string serialize() const;
    /*
    {
      "責務": { "deserialize": "方策を復元する" },
      "引数": { "bytes": "serialize() の出力" },
      "戻り値": { "policy": "復元した方策" },
      "エラー": { "std::invalid_argument": "形式や版が違う、または壊れている" }
    }
    */
    [[nodiscard]] static MemoPolicy deserialize(std::string_view bytes);

  private:
    std::map<std::string, std::map<std::string, double>> weights_;
};

/*
{
  "責務": { "MatchTally": "方策の対局結果の集計" },
  "フィールド": { "games・wins・losses・draws": "内訳。打ち切りは引き分け" }
}
*/
struct MatchTally {
    std::uint64_t games{0};
    std::uint64_t wins{0};
    std::uint64_t losses{0};
    std::uint64_t draws{0};
};

/*
{
  "責務": { "play_match": "固定した方策と相手を、先後を交互にして対局させる" },
  "引数": { "policy": "方策", "opponent": "相手", "games": "対局数", "seed": "乱数の種", "max_plies": "打ち切り手数" },
  "戻り値": { "tally": "勝敗の集計" }
}
*/
[[nodiscard]] MatchTally play_match(const MemoPolicy& policy, Opponent& opponent, unsigned games, std::uint64_t seed,
                                    unsigned max_plies = 256);

/*
{
  "責務": { "AblationRow": "1構成の指標" },
  "フィールド": {
    "variant": "構成", "exploration_steps": "探索の費用", "evaluation_games": "実戦の評価の対局数（別に報告）",
    "cells・records・bytes": "coverage と容量", "new_cell_rate・duplicate_rate": "未踏発見率と重複率",
    "restore_success_rate": "replay 復元の成功率", "diversity": "先頭4手が異なる記録の割合",
    "transfer_rate": "初期局面からの到達率", "win_rate": "蒸留した方策の得点率（引き分け0.5）"
  }
}
*/
struct AblationRow {
    Variant variant{Variant::full};
    std::uint64_t exploration_steps{0};
    std::uint64_t evaluation_games{0};
    std::size_t cells{0};
    std::size_t records{0};
    std::size_t bytes{0};
    double new_cell_rate{0};
    double duplicate_rate{0};
    double restore_success_rate{0};
    double diversity{0};
    double transfer_rate{0};
    double win_rate{0};
};

/*
{
  "責務": { "run_ablation": "全構成を同じ探索予算・seed・抽象化の版・相手で実行して比べる" },
  "引数": {
    "config": "共通の設定（variant は無視）", "step_budget": "構成ごとの探索の予算",
    "opponent": "訓練と評価に使う相手", "trials": "到達率の試行回数", "games": "評価の対局数"
  },
  "戻り値": { "rows": "構成の順の指標" }
}
*/
[[nodiscard]] std::vector<AblationRow> run_ablation(const RunnerConfig& config, std::uint64_t step_budget,
                                                    Opponent& opponent, unsigned trials, unsigned games);

/*
{
  "責務": { "MemoEngine": "固定した方策だけで指す実戦側の Engine。盤面を巻き戻さない" }
}
*/
class MemoEngine final : public shogi::Engine {
  public:
    /*
    { "責務": { "MemoEngine": "方策を固定して作る" }, "引数": { "policy": "蒸留した方策" } }
    */
    explicit MemoEngine(MemoPolicy policy) : policy_(std::move(policy)) {}
    [[nodiscard]] std::string name() const override;
    using shogi::Engine::search;
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

  private:
    MemoPolicy policy_;
};

/*
{
  "責務": { "run_usi": "USI の入出力で MemoEngine を動かす" },
  "処理": [
    "usi、isready、usinewgame、position、go、quit を扱う",
    "setoption name PolicyFile value <path> で方策を読み込む",
    "不正な入力は error に書き、直前の状態を保つ"
  ],
  "引数": { "in": "USI の入力", "out": "応答", "error": "問題の報告" }
}
*/
void run_usi(std::istream& in, std::ostream& out, std::ostream& error);

/*
{
  "責務": { "register_memo_participant": "リーグの競技個体として Registry へ登録する" },
  "引数": { "registry": "登録先", "model_version": "方策の版", "config": "訓練の設定" },
  "戻り値": { "id": "登録した個体の ID" },
  "エラー": { "std::invalid_argument": "版が不正、または登録済み" }
}
*/
best::ParticipantId register_memo_participant(best::ParticipantRegistry& registry, const std::string& model_version,
                                              const RunnerConfig& config);

/*
{
  "責務": { "make_model_manifest": "方策ファイルを配布する AI Package の model manifest を作る" },
  "引数": {
    "model_version": "方策の版", "artifact_sha256": "呼び出し側が方策ファイルから計算した64桁の16進",
    "license": "方策の利用条件", "source_reference": "生成元"
  },
  "戻り値": { "manifest": "検証に通った manifest" },
  "エラー": { "std::invalid_argument": "検証に失敗する値" }
}
*/
[[nodiscard]] model_registry::ModelManifest make_model_manifest(const std::string& model_version,
                                                                const std::string& artifact_sha256,
                                                                const std::string& license,
                                                                const std::string& source_reference);

/*
{
  "責務": { "ChampionSlot": "Champion の現在の版と、戻し先の版を保持する" },
  "処理": ["昇格ゲートが promote を返した時だけ交代する", "rollback で直前の版へ戻す"],
  "補足": ["昇格ゲートは公式と候補の ID が同じ入力を拒否するため、ID に世代を含める"]
}
*/
class ChampionSlot {
  public:
    /*
    { "責務": { "ChampionSlot": "最初の Champion を指定する" }, "引数": { "initial": "版" } }
    */
    explicit ChampionSlot(best::ArtifactReference initial) : versions_{std::move(initial)} {}
    /*
    {
      "責務": { "apply": "昇格ゲートを評価し、昇格なら交代する" },
      "引数": { "input": "公式と候補の評価。champion は現在の版と一致させる" },
      "戻り値": { "kind": "ゲートの決定" },
      "エラー": { "std::invalid_argument": "入力が不正、または champion が現在の版と違う" }
    }
    */
    best::GateDecisionKind apply(const best::GateInput& input);
    /*
    { "責務": { "rollback": "直前の Champion へ戻す" }, "戻り値": { "done": "戻し先が無ければ false" } }
    */
    bool rollback();
    /*
    { "責務": { "current": "現在の Champion" }, "戻り値": { "reference": "版" } }
    */
    [[nodiscard]] const best::ArtifactReference& current() const noexcept {
        return versions_.back();
    }
    /*
    { "責務": { "history": "ゲートの決定履歴" }, "戻り値": { "history": "追記専用の履歴" } }
    */
    [[nodiscard]] const best::ChampionGateHistory& history() const noexcept {
        return history_;
    }

  private:
    std::vector<best::ArtifactReference> versions_;
    best::ChampionGateHistory history_;
};

} // namespace kadoka::memo
