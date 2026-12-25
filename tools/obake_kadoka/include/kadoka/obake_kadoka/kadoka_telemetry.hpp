#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::obake_kadoka {

// {
//   責務: [KadokaAttempt: 1 回の提案と Core の判定（受理か拒否か）を保持する]
//   フィールド: [
//     turn: 手番の番号（1 から数える）,
//     attempt: 同一手番内の試行番号（1 から数える）,
//     usi: 提案した手の USI,
//     accepted: Core が受理したかどうか
//   ]
//   補足: 拒否された提案は canonical state に入らない。受理された提案だけが対局の手になる
// }
struct KadokaAttempt {
    std::uint32_t turn = 0;
    std::uint32_t attempt = 0;
    std::string usi;
    bool accepted = false;
};

// {
//   責務: [KadokaProvenance: データの出どころ（生成側・版・設定・seed）を保持する]
//   フィールド: [
//     generator: 生成側の名前（league の登録 ID と同じ kKadokaRegistryId）,
//     engine_version: 版の文字列（段階を含む）,
//     config_hash: 設定の hash（league の search_config_hash と同じ値）,
//     seed: 対局の seed
//   ]
//   補足: 値は呼び出し側が決める。Kadoka の手を教師正解として扱わないため、この情報は出どころの記録にだけ使う
// }
struct KadokaProvenance {
    std::string generator;
    std::string engine_version;
    std::string config_hash;
    std::uint64_t seed = 0;
};

// {
//   責務: [KadokaSplitResult: 試行の列を、legal 対局データと rejected telemetry の二つに分けた結果を保持する]
//   フィールド: [
//     legal_moves: 受理された手だけの USI 列（元の順番を保つ）,
//     rejected: 拒否された試行の列（sidecar 用。元の順番を保つ）
//   ]
//   補足: legal_moves に拒否された手は含まれない
// }
struct KadokaSplitResult {
    std::vector<std::string> legal_moves;
    std::vector<KadokaAttempt> rejected;
};

// {
//   責務: [validate_provenance: 出どころの記録が必要な項目を満たすかを検査する]
//   処理: [
//     1 generator、engine_version、config_hash が空でないことを確かめる,
//     2 seed は検査しない（0 も有効な値とする）
//   ]
//   引数: [
//     provenance: 検査する出どころの記録
//   ]
//   戻り値: [ 問題が無ければ空文字列、あれば最初の問題の説明 ]
//   副作用: なし
//   エラー: なし（問題は戻り値の文字列で返す）
// }
[[nodiscard]] std::string validate_provenance(const KadokaProvenance& provenance);

// {
//   責務: [split_attempts: 試行の列を、受理された手（legal 対局データ）と拒否（rejected telemetry）に分ける]
//   処理: [
//     1 accepted の試行の USI を legal_moves へ元の順番で入れる,
//     2 accepted でない試行を rejected へ元の順番で入れる
//   ]
//   引数: [
//     attempts: 時系列順の試行の列
//   ]
//   戻り値: [ 分けた結果 ]
//   副作用: なし
//   エラー: なし
//   補足: 同じ入力なら同じ結果になる。拒否の手を legal 対局データへ混ぜないことがこの関数の不変条件
// }
[[nodiscard]] KadokaSplitResult split_attempts(const std::vector<KadokaAttempt>& attempts);

// {
//   責務: [provenance_line: 出どころの記録を sidecar の先頭行（タブ区切りの key=value）にする]
//   処理: [
//     1 "#provenance" で始める,
//     2 generator、engine_version、config_hash、seed の順に key=value を並べる
//   ]
//   引数: [
//     provenance: 出どころの記録（検査は呼び出し側で validate_provenance により行う）
//   ]
//   戻り値: [ 1 行の文字列（改行は含まない） ]
//   副作用: なし
//   エラー: なし
// }
[[nodiscard]] std::string provenance_line(const KadokaProvenance& provenance);

// {
//   責務: [rejected_line: 拒否された試行 1 件を sidecar の 1 行（タブ区切りの key=value）にする]
//   処理: [
//     1 turn、attempt、usi、accepted（0 か 1）の順に key=value を並べる
//   ]
//   引数: [
//     attempt: 記録する試行（主に拒否された試行を渡す）
//   ]
//   戻り値: [ 1 行の文字列（改行は含まない） ]
//   副作用: なし
//   エラー: なし
//   補足: accepted の値は引数のまま書く。拒否の試行だけを渡すなら accepted=0 になる
// }
[[nodiscard]] std::string rejected_line(const KadokaAttempt& attempt);

} // namespace kadoka::obake_kadoka
