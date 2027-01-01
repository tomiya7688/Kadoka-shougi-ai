#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace kadoka::shogi::underground_search {

/*
{
  "責務": { "kRulesetVersion": "評価と終端判定の版。将来の版変更で古い cache を拒否するための番号" },
  "補足": ["v0 は Core の終端判定と MaterialEvaluator を使う。cache の版管理は #416 の Persistent Search Cache の範囲"]
}
*/
inline constexpr std::uint32_t kRulesetVersion = 1;

/*
{
  "責務": { "UndergroundConfig": "地底探索の深さ・メモリ・cache 予算と評価換算の設定を保持する" },
  "フィールド": {
    "max_depth": "根から数えた探索の深さ上限（ply）。depth_limit があればより小さい方を使う（初期値は #416 の v0 仕様に合わせた提案）",
    "memory_budget_bytes": "TT と frontier の推定バイト上限。超えたら memory_limit で停止する（初期値は提案）",
    "cache_budget_bytes": "探索をまたいで保持する cache（L2）の推定バイト上限（初期値は提案）",
    "score_scale_cp": "静的評価値（cp）を [-1,1] へ写す除数。1 以上であること"
  },
  "補足": ["数値は実測後に定義する（#416 の採用条件）。現時点の値は設定化のための初期値"]
}
*/
struct UndergroundConfig {
    std::uint32_t max_depth{4};
    std::size_t memory_budget_bytes{64ULL * 1024ULL * 1024ULL};
    std::size_t cache_budget_bytes{16ULL * 1024ULL * 1024ULL};
    std::int32_t score_scale_cp{1000};
};

/*
{
  "責務": { "UndergroundArmStats": "根の 1 手について、到達した局面数・評価の合計・完全に展開した深さ・証明済みの勝ちを保持する" },
  "フィールド": {
    "move": "根の合法手",
    "reached": "この根手から到達した TT の局面数（重複は 1 件として数える）",
    "value_sum": "到達した局面の根視点の値 [-1,1] の合計",
    "depth_complete": "この根手について全局面を展開し終えた最後の層（ply）。0 は未完了",
    "proven_win": "この根手から終端の勝ちに到達したか"
  }
}
*/
struct UndergroundArmStats {
    Move move{};
    std::uint64_t reached{0};
    double value_sum{0.0};
    std::uint32_t depth_complete{0};
    bool proven_win{false};
};

/*
{
  "責務": { "UndergroundOutcome": "1 回の地底探索の結果と内訳（停止理由・展開数・重複数・cache 命中・推定メモリ）を保持する" },
  "フィールド": {
    "result": "Engine へ返す探索結果。最後に完了した層の結果を使う",
    "arms": "根の合法手ごとの内訳。合法手の列挙順と一致する。result と同じ時点の値",
    "stop": "停止理由（max_depth・node_limit・time_limit・cancel・memory_limit・terminal・no_legal_moves のいずれか）",
    "expanded": "展開した局面数（node の数）",
    "duplicates": "既に TT にあった局面を再度生成した回数（重複抑止の数）",
    "cache_hits": "L2 cache から静的評価値を得た回数",
    "hash_collisions": "同じ鍵で別局面だった回数（完全照合で区別した数）",
    "estimated_bytes": "停止時点の TT と frontier の推定バイト数",
    "completed_depth": "全局面を展開し終えた最後の層（ply）"
  }
}
*/
struct UndergroundOutcome {
    SearchResult result{};
    std::vector<UndergroundArmStats> arms;
    std::string stop;
    std::uint64_t expanded{0};
    std::uint64_t duplicates{0};
    std::uint64_t cache_hits{0};
    std::uint64_t hash_collisions{0};
    std::size_t estimated_bytes{0};
    std::uint32_t completed_depth{0};
};

/*
{
  "責務": { "position_key": "局面の盤面・持ち駒・手番から 64bit の鍵を作る（手数は含めない）" },
  "処理": [
    "盤面の81マスの駒種と色を順に混ぜる",
    "先後の持ち駒の枚数を混ぜる",
    "手番を混ぜる"
  ],
  "引数": { "position": "鍵を作る局面" },
  "戻り値": { "key": "局面の 64bit 鍵。同一局面なら同じ値になる。衝突は完全照合で区別する" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
[[nodiscard]] std::uint64_t position_key(const Position& position);

/*
{
  "責務": { "TranspositionTable": "鍵から局面の記録（TT）を引く。同じ鍵の別局面は完全照合で区別し、探索内の重複を統合する（L1）" },
  "フィールド": {
    "entries_": "局面の記録の列。添字で参照する",
    "heads_": "鍵から、同じ鍵を持つ記録の連結リストの先頭添字を引く",
    "collisions_": "同じ鍵で別局面だった回数",
    "root_refs_": "根手の参照の総数（推定バイト用）"
  },
  "補足": ["記録は挿入後に消さない。探索 1 回の間だけ生きる"]
}
*/
class TranspositionTable {
  public:
    /*
    {
      "責務": { "Entry": "1 局面の記録。深さ・展開済み・終端・根視点の値・到達した根手を保持する" },
      "フィールド": {
        "position": "局面の複製（完全照合に使う）",
        "key": "局面の鍵",
        "depth": "根から数えた深さ（ply）",
        "next": "同じ鍵の次の記録の添字。無ければ連結の終端",
        "expanded": "子局面を生成済みか",
        "terminal": "Core の終端判定で終わっているか",
        "value": "根視点の値 [-1,1]。終端は勝ち +1・負け -1・引分 0",
        "roots": "この局面へ到達した根手の添字（重複なし）"
      }
    }
    */
    struct Entry {
        Position position;
        std::uint64_t key{0};
        std::uint32_t depth{0};
        std::uint32_t next{0};
        bool expanded{false};
        bool terminal{false};
        double value{0.0};
        std::vector<std::uint32_t> roots;
    };

    /*
    {
      "責務": { "Insertion": "find_or_insert の結果（添字と新規挿入かどうか）を返す" },
      "フィールド": {
        "index": "局面の記録の添字",
        "inserted": "今回新しく挿入したなら true"
      }
    }
    */
    struct Insertion {
        std::uint32_t index{0};
        bool inserted{false};
    };

    /*
    {
      "責務": { "find_or_insert": "局面を鍵で引き、無ければ depth の記録を作る" },
      "処理": [
        "鍵の連結を順に辿り、盤面・持ち駒・手番が一致する記録があれば、その添字を返す",
        "連結が空でなく一致しなければ衝突として数える",
        "新しい記録を連結の先頭へ挿入する"
      ],
      "引数": {
        "key": "局面の鍵",
        "position": "照合と複製に使う局面",
        "depth": "新規挿入時の深さ（ply）"
      },
      "戻り値": { "insertion": "記録の添字と新規挿入かどうか" },
      "副作用": { "entries_": "新規の場合は記録を追加する" }
    }
    */
    [[nodiscard]] Insertion find_or_insert(std::uint64_t key, const Position& position, std::uint32_t depth);

    /*
    {
      "責務": { "add_root": "記録へ根手の添字を追加する（既にあれば何もしない）" },
      "引数": {
        "index": "記録の添字",
        "root": "到達した根手の添字"
      },
      "副作用": { "roots": "根手の添字を追加し、参照数を増やす" }
    }
    */
    void add_root(std::uint32_t index, std::uint32_t root);

    /*
    {
      "責務": { "entry": "添字の記録を可変参照で返す" },
      "引数": { "index": "記録の添字（size 未満であること）" },
      "戻り値": { "entry": "記録への参照。挿入で無効になるため、挿入の後は取り直す" }
    }
    */
    [[nodiscard]] Entry& entry(std::uint32_t index);

    /*
    {
      "責務": { "entry": "添字の記録を読み取り専用で返す" },
      "引数": { "index": "記録の添字（size 未満であること）" },
      "戻り値": { "entry": "記録への読み取り専用の参照" }
    }
    */
    [[nodiscard]] const Entry& entry(std::uint32_t index) const;

    /*
    {
      "責務": { "size": "記録の総数を返す" },
      "戻り値": { "size": "記録の数" }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

    /*
    {
      "責務": { "bytes": "記録・連結・根手の参照の推定バイト数を返す" },
      "戻り値": { "bytes": "推定バイト数（実際のヒープ割当の正確な値ではない）" }
    }
    */
    [[nodiscard]] std::size_t bytes() const noexcept;

    /*
    {
      "責務": { "collisions": "同じ鍵で別局面だった回数を返す" },
      "戻り値": { "collisions": "衝突の回数" }
    }
    */
    [[nodiscard]] std::uint64_t collisions() const noexcept;

  private:
    std::vector<Entry> entries_;
    std::unordered_map<std::uint64_t, std::uint32_t> heads_;
    std::uint64_t collisions_{0};
    std::size_t root_refs_{0};
};

/*
{
  "責務": { "SearchCache": "探索をまたいで静的評価値を保持し、再利用率の低いものから追い出す（L2 の persistent cache の v0）" },
  "フィールド": {
    "records_": "局面の鍵から評価の記録を引く。記録は局面の複製を持ち、完全照合する",
    "budget_bytes_": "推定バイトの上限",
    "bytes_": "現在の推定バイト数",
    "generation_": "探索の世代番号。begin_generation で進む",
    "collisions_": "同じ鍵で別局面だった回数"
  },
  "補足": [
    "保持するのは手番側視点の静的評価値だけ。終端判定は毎回 Core で行う",
    "snapshot の文字列化と読込は to_snapshot / load_snapshot で行う（版の不一致は拒否）。ファイルへの保存は save_snapshot_file / load_snapshot_file で原子的に行う。L3（圧縮した長期 cache）は #416 の残りの項目で未実装"
  ]
}
*/
class SearchCache {
  public:
    /*
    {
      "責務": { "SearchCache": "推定バイトの上限を受けて空の cache を作る" },
      "引数": { "budget_bytes": "推定バイトの上限" },
      "副作用": { "budget_bytes_": "上限を保持する" }
    }
    */
    explicit SearchCache(std::size_t budget_bytes);

    /*
    {
      "責務": { "begin_generation": "新しい探索の世代へ進める（追い出しの新しさに使う）" },
      "副作用": { "generation_": "1 増やす" }
    }
    */
    void begin_generation() noexcept;

    /*
    {
      "責務": { "find": "局面の静的評価値（手番側視点の cp）を cache から引く" },
      "処理": [
        "鍵で記録を引く",
        "局面が一致しなければ衝突として数えて空を返す",
        "一致すれば命中回数と最終使用の世代を更新して評価値を返す"
      ],
      "引数": {
        "key": "局面の鍵",
        "position": "照合に使う局面"
      },
      "戻り値": { "mover_cp": "手番側視点の評価値（cp）。無ければ空" },
      "副作用": { "records_": "命中の記録を更新する" }
    }
    */
    [[nodiscard]] std::optional<std::int32_t> find(std::uint64_t key, const Position& position);

    /*
    {
      "責務": { "store": "局面の静的評価値を記録し、上限を超えたら再利用スコアの低い記録から追い出す" },
      "処理": [
        "1 件の推定バイトが上限を超えるなら何もせず戻る",
        "同じ鍵の記録があれば置き換える",
        "上限を超える間、再利用スコア（命中数 * 1 / 経過世代 / バイト）が最小の記録を追い出す。同点は鍵の小さい方"
      ],
      "引数": {
        "key": "局面の鍵",
        "position": "複製して保持する局面",
        "mover_cp": "手番側視点の評価値（cp）"
      },
      "副作用": { "records_": "記録を追加・置換・追い出しする" }
    }
    */
    void store(std::uint64_t key, const Position& position, std::int32_t mover_cp);

    /*
    {
      "責務": { "bytes": "現在の推定バイト数を返す" },
      "戻り値": { "bytes": "推定バイト数" }
    }
    */
    [[nodiscard]] std::size_t bytes() const noexcept;

    /*
    {
      "責務": { "size": "保持している記録数を返す" },
      "戻り値": { "size": "記録数" }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

    /*
    {
      "責務": { "collisions": "同じ鍵で別局面だった回数を返す" },
      "戻り値": { "collisions": "衝突の回数" }
    }
    */
    [[nodiscard]] std::uint64_t collisions() const noexcept;

    /*
    {
      "責務": { "to_snapshot": "記録と世代を、版つきの文字列 snapshot へ書き出す" },
      "処理": [
        "1 行目に形式名、2 行目に評価版 kRulesetVersion、3 行目に世代を書く",
        "記録を鍵の昇順に、鍵（16 桁の 16 進）・評価値・命中数・最終使用世代・SFEN の順で 1 行ずつ書く"
      ],
      "戻り値": { "snapshot": "書き出した文字列。同じ内容なら同じ文字列になる" }
    }
    */
    [[nodiscard]] std::string to_snapshot() const;

    /*
    {
      "責務": { "load_snapshot": "to_snapshot の文字列から記録と世代を読み込み、現在の内容を置き換える" },
      "処理": [
        "形式名と評価版を確かめ、評価版が kRulesetVersion と違えば古い cache として拒否する",
        "各行を解析し、局面の SFEN を復元する。解析に失敗した行、同じ鍵の重複があれば拒否する",
        "全行が正しい場合だけ内容を置き換え、上限を超える間は追い出す",
        "途中で失敗した場合は内容を変えない"
      ],
      "引数": { "text": "to_snapshot が書いた文字列" },
      "副作用": { "records_": "読み込んだ記録で置き換える", "bytes_": "読み込んだ記録の推定バイト数にする", "generation_": "snapshot の世代にする" },
      "エラー": { "std::invalid_argument": "形式名・評価版・行の形式・SFEN・鍵の重複のいずれかが不正" },
      "補足": ["鍵と局面の対応は検査しない。find は従来どおり局面の完全照合で衝突を除く"]
    }
    */
    void load_snapshot(std::string_view text);

    /*
    {
      "責務": { "save_snapshot_file": "snapshot を一時ファイルへ書き、成功した時だけ正式な名前へ置き換える（原子的な保存）" },
      "処理": [
        "to_snapshot の文字列を path に .tmp を付けた一時ファイルへ書く",
        "書き込みと閉じるに成功したら、一時ファイルを path へ改名して置き換える",
        "途中で失敗したら一時ファイルを消し、既存の path には触れない"
      ],
      "引数": { "path": "保存先のファイル" },
      "副作用": { "path": "成功時は snapshot の内容に置き換わる。一時ファイルは成功・失敗のどちらでも残らない" },
      "エラー": { "std::runtime_error": "一時ファイルの作成・書き込み・改名のいずれかに失敗した" }
    }
    */
    void save_snapshot_file(const std::filesystem::path& path) const;

    /*
    {
      "責務": { "load_snapshot_file": "save_snapshot_file が書いたファイルを読み、load_snapshot で内容を置き換える" },
      "処理": [
        "path のファイル全体を読む",
        "読んだ文字列を load_snapshot へ渡す（版の拒否・行の検査は load_snapshot と同じ）"
      ],
      "引数": { "path": "読み込むファイル" },
      "副作用": { "records_": "load_snapshot と同じく、成功時は読み込んだ記録で置き換える" },
      "エラー": {
        "std::runtime_error": "ファイルを開けない、または読み込みに失敗した",
        "std::invalid_argument": "内容が load_snapshot の検査で不正。失敗時は内容を変えない"
      }
    }
    */
    void load_snapshot_file(const std::filesystem::path& path);

  private:
    /*
    {
      "責務": { "Record": "1 局面の静的評価値の記録を保持する" },
      "フィールド": {
        "position": "複製した局面（完全照合に使う）",
        "mover_cp": "手番側視点の評価値（cp）",
        "hits": "命中回数",
        "last_used": "最後に使った世代"
      }
    }
    */
    struct Record {
        Position position;
        std::int32_t mover_cp{0};
        std::uint64_t hits{0};
        std::uint64_t last_used{0};
    };

    /*
    {
      "責務": { "evict_to_budget": "上限を超える間、再利用スコアが最小の記録を追い出す" },
      "処理": ["再利用スコア（命中数 + 1）/ 経過世代の最小を選ぶ", "同点は鍵の小さい方を選ぶ"],
      "副作用": { "records_": "記録を削除し、bytes_ を減らす" }
    }
    */
    void evict_to_budget();

    std::unordered_map<std::uint64_t, Record> records_;
    std::size_t budget_bytes_{0};
    std::size_t bytes_{0};
    std::uint64_t generation_{0};
    std::uint64_t collisions_{0};
};

/*
{
  "責務": { "interleave_by_root": "層の展開候補を、先頭の根手ごとに round-robin で並べる（根手ごとの展開配分・#416 の幅優先の順序規則）" },
  "処理": [
    "各記録を先頭の根手の待ち行列へ入れる（記録の根手は空でないこと）",
    "根手の添字の順に 1 件ずつ取り出し、全て空になるまで繰り返す"
  ],
  "引数": {
    "table": "局面の記録の表",
    "layer": "同じ深さの記録の添字（順序は入力の順を保つ）",
    "arm_count": "根手の数。根手の添字は 0 以上 arm_count 未満であること"
  },
  "戻り値": { "order": "展開する順の記録の添字。layer と同じ要素を同じ個数だけ含む" },
  "副作用": "なし",
  "エラー": { "未定義動作": "根手の添字が arm_count 以上、または記録の根手が空の場合は呼び出し側の前提違反とする" },
  "補足": ["同じ根手の中では入力の順を保つ。根手の間では 1 件ずつ交互に並べるため、深い根手だけが先に展開されない"]
}
*/
[[nodiscard]] std::vector<std::uint32_t>
interleave_by_root(const TranspositionTable& table, const std::vector<std::uint32_t>& layer, std::size_t arm_count);

/*
{
  "責務": { "merge_root_support": "既存の根手の参照へ、新しく到達した根手を重複なしで併合する（TT の再利用の純粋関数）" },
  "処理": [
    "既存の参照を、並びを保ったまま先頭から写す",
    "新しい根手の参照を順に見て、既存にも先に追加した分にも無いものだけを末尾へ足す"
  ],
  "引数": {
    "existing": "既存の根手の参照（重複なしであること）",
    "incoming": "今回到達した根手の参照（重複を含んでよい）"
  },
  "戻り値": { "merged": "併合後の根手の参照。existing の並びを保ち、追加分は incoming の出現順" },
  "副作用": "なし",
  "補足": [
    "TranspositionTable::add_root と同じ重複の規則。add_root の結果は、同じ順に add_root を呼んだ時の roots と一致する",
    "同一局面への再到達は、この併合で根手の参照を増やすだけで、子局面の再展開は行わない（#416 の Hash 再利用）"
  ]
}
*/
[[nodiscard]] std::vector<std::uint32_t> merge_root_support(const std::vector<std::uint32_t>& existing,
                                                            const std::vector<std::uint32_t>& incoming);

/*
{
  "責務": { "run_underground_search":"根の合法手の下を層ごとに幅優先で展開し、完了した層の根視点の評価から最善手を選ぶ探索本体" },
  "処理": [
    "履歴の検証と設定の検証を行う。根が終端、または合法手が無ければ指さずに理由を返す",
    "根の子局面を TT へ登録し、静的評価値（cache 優先）を付ける",
    "層 d の局面を、根手ごとに round-robin で並べて 1 局面ずつ展開する",
    "展開の前に中断・時間・node 上限・メモリ上限を確かめ、超えたら最後に完了した層の結果を返す",
    "層が全て展開できたら、各根手の完了層を更新し、その時点の結果を保存する",
    "根視点の値の平均（証明済みの勝ちは最大）が最大の根手を選ぶ。同点は完了層が深い方、次に添字が小さい方"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は展開数の上限、depth_limit は深さの上限",
    "config": "深さ・メモリ・評価換算の設定",
    "cache": "探索をまたいで使う L2 cache（命中は静的評価の省略のみで、結果は変えない）",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、停止理由と計測値" },
  "副作用": { "cache": "静的評価値を記録し、世代を 1 進める。局面・履歴は変更しない" },
  "エラー": {
    "std::invalid_argument": "履歴が空、末尾が局面と不一致、max_depth・depth_limit が 0、または score_scale_cp が 1 未満"
  },
  "補足": [
    "決定性: node_limit のみで止めた場合は同じ入力と同じ cache 状態で同じ結果になる。time_limit は実時間に依存する",
    "千日手は BFS の経路上では判定しない（#416 の history-dependent rule は未実装）",
    "証明済みの勝ちの点数は 2.0 として扱う（固定重み）"
  ]
}
*/
[[nodiscard]] UndergroundOutcome run_underground_search(const Position& position, std::span<const Position> history,
                                                        const SearchLimits& limits, const UndergroundConfig& config,
                                                        SearchCache& cache, const std::atomic<bool>& cancel);

/*
{
  "責務": { "make_registry_participant": "地底探索の設定から、Registry へ登録する参加者情報を作る" },
  "処理": [
    "設定を固定の名前と値の map にし、設定 hash を作る（評価版を含む）",
    "family を pure_underground_search、種別を classical、層を raw にする",
    "個体 ID を参加者情報から作る"
  ],
  "引数": { "config": "地底探索の設定" },
  "戻り値": { "participant": "検証済みの参加者情報（ID を含む）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "max_depth が 0、score_scale_cp が 1 未満、または参加者情報が登録条件を満たさない時" }
}
*/
[[nodiscard]] best::Participant make_registry_participant(const UndergroundConfig& config);

/*
{
  "責務": { "UndergroundSearchEngine": "地底探索を Engine として提供し、L2 cache を探索をまたいで保持する" },
  "フィールド": {
    "config_": "深さ・メモリ・評価換算の設定",
    "cache_": "探索をまたいで使う L2 cache",
    "cancel_": "中断旗"
  },
  "補足": ["Registry 登録・Pure/Reference・GUI は #416 の残りの項目で未実装"]
}
*/
class UndergroundSearchEngine final : public Engine {
  public:
    /*
    {
      "責務": { "UndergroundSearchEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "深さ・メモリ・cache・評価換算の設定" },
      "エラー": { "std::invalid_argument": "max_depth が 0、または score_scale_cp が 1 未満" }
    }
    */
    explicit UndergroundSearchEngine(UndergroundConfig config = {});

    /*
    {
      "責務": { "name": "Engine の個体名を返す" },
      "戻り値": { "name": "pure_underground_search" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "探索の上限"
      },
      "戻り値": { "result": "探索結果。info に停止理由を書く" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理し、探索本体へ渡す" },
      "引数": { "request": "局面・上限・履歴をまとめた要求" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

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

    /*
    {
      "責務": { "cache": "探索をまたいで保持している L2 cache を読み取り専用で返す" },
      "戻り値": { "cache": "L2 cache への読み取り専用の参照" }
    }
    */
    [[nodiscard]] const SearchCache& cache() const noexcept;

  private:
    UndergroundConfig config_;
    SearchCache cache_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::underground_search
