#pragma once

#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::memo {

/* {"責務": "抽象化の版。特徴の定義を変えたら上げる"} */
inline constexpr int kAbstractionVersion = 1;

/* {"責務": "粗いアーカイブ鍵。版と固定順の特徴列を持ち、衝突監視のため特徴を畳まない", "フィールド": {"version": "抽象化の版", "features": "固定順の特徴列"}} */
struct CellKey {
    int version = kAbstractionVersion;
    std::vector<int> features;
    auto operator<=>(const CellKey&) const = default;
};

/* {"責務": "局面から粗い鍵を作る", "処理": ["手番・玉の区域・飛車の筋・駒数・成駒数・敵陣の駒数・持駒の有無・進行度を固定順に並べる"], "引数": {"position": "対象局面"}, "戻り値": "CellKey"} */
[[nodiscard]] CellKey make_cell_key(const shogi::Position& position);

/* {"責務": "手数を除いた局面の文字列を作る（方策の鍵）", "引数": {"position": "対象局面"}, "戻り値": "盤面・手番・持駒のSFEN"} */
[[nodiscard]] std::string position_key(const shogi::Position& position);

/* {"責務": "棋譜再生の結果", "フィールド": {"positions": "初期局面からの全局面", "moves": "適用した着手", "exact_history_key": "局面と全着手列の識別子"}} */
struct ReplayResult {
    std::vector<shogi::Position> positions;
    std::vector<std::string> moves;
    std::string exact_history_key;
};

/* {"責務": "初期局面から棋譜を再生して局面・履歴・手番を復元する", "引数": {"initial_sfen": "初期局面", "moves": "USI着手列"}, "戻り値": "ReplayResult", "エラー": {"invalid_argument": "非合法手、または千日手成立後の着手"}} */
[[nodiscard]] ReplayResult replay(const std::string& initial_sfen, const std::vector<std::string>& moves);

/* {"責務": "訓練専用のsnapshotを棋譜の再生結果と照合する。到達可能性の証明には使わない", "引数": {"snapshot_sfen": "保存した局面", "replayed": "再生結果"}, "戻り値": "手数を除く盤面・手番・持駒が一致すればtrue"} */
[[nodiscard]] bool verify_snapshot(const std::string& snapshot_sfen, const ReplayResult& replayed);

/* {"責務": "経路の生成方式。joint は両側を自分で決めた共同到達経路"} */
enum class PathKind { joint, against_opponent };

/* {"責務": "データの出典。外部seedは自己生成と別の区画に保存する"} */
enum class Source { self_generated, external_seed };

/* {"責務": "archive の代表1件", "フィールド": {"coarse_key": "粗い鍵", "initial_sfen": "経路の開始局面", "exact_history_key": "経路込みの鍵", "snapshot_sfen": "照合用の局面", "trajectory": "初期局面からの着手列", "parent": "再訪元の経路鍵の要約", "visits": "再訪選択回数", "return_attempts": "再訪の試行数", "return_successes": "再訪の成功数", "novelty": "発見時の新規度", "outcome": "学習側から見た結果（1勝ち・0未決/引分・-1負け）", "frontier_count": "未試行の合法手数", "cost": "到達に使った環境手数", "source": "出典", "path_kind": "生成方式", "opponent_policy_version": "相手方策の版", "provenance": "探索recipeとseed"}} */
struct CellRecord {
    CellKey coarse_key;
    std::string initial_sfen;
    std::string exact_history_key;
    std::string snapshot_sfen;
    std::vector<std::string> trajectory;
    std::uint64_t parent = 0;
    std::uint64_t visits = 0;
    std::uint64_t return_attempts = 0;
    std::uint64_t return_successes = 0;
    double novelty = 0.0;
    int outcome = 0;
    std::uint64_t frontier_count = 0;
    std::uint64_t cost = 0;
    Source source = Source::self_generated;
    PathKind path_kind = PathKind::joint;
    std::string opponent_policy_version;
    std::string provenance;
};

/* {"責務": "経路鍵を短い固定値に要約する（FNV-1a）", "引数": {"text": "入力"}, "戻り値": "64bit値"} */
[[nodiscard]] std::uint64_t fingerprint(std::string_view text) noexcept;

/* {"責務": "容量上限", "フィールド": {"max_cells": "cell数の上限", "max_representatives": "cellごとの代表数の上限"}} */
struct ArchiveLimits {
    std::size_t max_cells = 4096;        // 仮の値 (#441)
    std::size_t max_representatives = 4; // 仮の値 (#441)
};

/* {"責務": "cell（出典と粗い鍵の組）ごとにPareto代表を保持し、容量上限で退避する", "フィールド": {"limits_": "容量上限", "cells_": "cellと代表"}} */
class MemoArchive {
  public:
    using Key = std::pair<Source, CellKey>;

    /* {"責務": "空のarchiveを作る", "引数": {"limits": "容量上限"}, "エラー": {"invalid_argument": "上限が0"}} */
    explicit MemoArchive(ArchiveLimits limits = {});

    /* {"責務": "代表を追加する", "処理": ["同じ経路は無視", "支配される候補は捨て、支配する代表は除く", "代表数・cell数の超過分を退避する"], "引数": {"record": "候補"}, "戻り値": "保持されたらtrue"} */
    bool insert(CellRecord record);

    /* {"責務": "未踏度・訪問回数・未試行応答・成果で重み付けして再訪先を選び訪問回数を増やす", "引数": {"random": "乱数", "novelty_only": "新規度だけで重み付けする"}, "戻り値": "代表へのポインタ。空ならnullptr。次のinsertまで有効"} */
    [[nodiscard]] CellRecord* select(std::mt19937_64& random, bool novelty_only = false);

    /* {"責務": "cellと代表を参照する", "戻り値": "固定順のmap"} */
    [[nodiscard]] const std::map<Key, std::vector<CellRecord>>& cells() const noexcept {
        return cells_;
    }

    /* {"責務": "容量上限を参照する", "戻り値": "上限"} */
    [[nodiscard]] const ArchiveLimits& limits() const noexcept {
        return limits_;
    }

    /* {"責務": "版付きの行形式へ変換する", "戻り値": "保存用文字列"} */
    [[nodiscard]] std::string serialize() const;

    /* {"責務": "保存文字列から復元する", "引数": {"data": "serializeの出力"}, "戻り値": "archive", "エラー": {"invalid_argument": "形式や版の不一致・破損"}} */
    [[nodiscard]] static MemoArchive deserialize(std::string_view data);

  private:
    ArchiveLimits limits_;
    std::map<Key, std::vector<CellRecord>> cells_;
};

} // namespace kadoka::memo
