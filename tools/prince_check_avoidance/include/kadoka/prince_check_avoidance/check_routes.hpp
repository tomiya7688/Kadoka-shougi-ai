#pragma once

/* { "責務": { "check_routes": "相手の合法手のうち王手になる経路（王手イベント）の列挙・分類・CheckabilityMap を提供する（王子様 #410）" }, "依存": [ "kadoka_shogi_core（合法手・王手判定・USI 変換）" ] } */

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::prince_check {

/* { "責務": { "CheckKind": "王手イベントの分類（canonical な王手判定の結果を、着手の形から分ける）" }, "値": { "Direct": "盤上の駒の通常手による王手", "Drop": "持駒を打つ王手", "Promotion": "成りによる王手" }, "補足": [ "発見王手・遠隔王手の区別は未実装（攻撃線の解析に依存する。#410 の残り）" ] } */
enum class CheckKind : std::uint8_t {
    Direct,
    Drop,
    Promotion,
};

/* { "責務": { "CheckRoute": "相手の1手が王手になる経路（指し手・分類・着地点・詰みと接触の印）を表す" }, "フィールド": { "move": "王手になる合法手", "usi": "指し手の USI 表記", "kind": "王手イベントの分類", "to": "着地点", "mate": "王手の後に相手（非手番側）の合法手が1つも無い場合 true（MateCheck）", "contact": "着地点が相手玉の周囲8マスのいずれかである場合 true（ContactCheck）" }, "補足": [ "mate と contact は kind とは独立の印である（1手が Drop かつ mate になりうる）" ] } */
struct CheckRoute {
    shogi::Move move{};
    std::string usi{};
    CheckKind kind{CheckKind::Direct};
    shogi::Square to{};
    bool mate{false};
    bool contact{false};
};

/* { "責務": { "CheckScan": "手番側の合法手を1回走査した結果（王手経路と合法手数）を表す" }, "フィールド": { "routes": "王手になる合法手の一覧", "legal_count": "手番側の合法手の総数（確率の分母に使う）" } } */
struct CheckScan {
    std::vector<CheckRoute> routes{};
    std::size_t legal_count{0};
};

/* { "責務": { "CheckabilityMap": "着地点ごとに、そこへの合法な王手手の数を保持する（盤面の 81 マス）" }, "フィールド": { "counts": "マス index（(段-1)*9+(筋-1)）ごとの王手手の数" } } */
struct CheckabilityMap {
    std::array<std::uint16_t, 81> counts{};
};

/* { "責務": { "square_index": "マスを 0 から 80 の index へ変換する" }, "処理": [ "index = (段-1)*9 + (筋-1) を返す" ], "引数": { "square": "変換するマス（有効な座標であること）" }, "戻り値": { "index": "0 から 80 の添字" }, "副作用": {}, "エラー": { "invalid_argument": "マスが盤外の場合" } } */
[[nodiscard]] std::size_t square_index(shogi::Square square);

/* { "責務": { "square_to_usi": "マスを USI の表記（例 5i）へ変換する" }, "処理": [ "筋は数字、段は a から i の文字にする" ], "引数": { "square": "変換するマス" }, "戻り値": { "text": "USI の表記" }, "副作用": {}, "エラー": { "invalid_argument": "マスが盤外の場合" } } */
[[nodiscard]] std::string square_to_usi(shogi::Square square);

/* { "責務": { "with_side_to_move": "局面の盤面と持駒を変えずに手番だけを指定の色にした局面を作る（ヌルムーブの近似に使う）" }, "処理": [ "SFEN を手番の欄だけ差し替えて再構成する" ], "引数": { "position": "元の局面", "color": "新しい手番の色" }, "戻り値": { "position": "手番を変えた局面" }, "副作用": {}, "エラー": { "invalid_argument": "SFEN の再構成に失敗した場合" } } */
[[nodiscard]] shogi::Position with_side_to_move(const shogi::Position& position, shogi::Color color);

/* { "責務": { "scan_checks": "手番側の合法手を走査し、相手（非手番側）に王手を掛ける手を列挙する（canonical な王手判定のみを使う）" }, "処理": [ "手番側の合法手を generate_legal_moves で得る", "各手を after_move で進め、is_in_check で非手番側への王手かを判定する", "王手の手を CheckRoute にし、分類と USI を付ける", "王手の後に相手の合法手が無ければ mate を、着地点が相手玉の周囲8マスなら contact を立てる" ], "引数": { "position": "手番側が指す局面" }, "戻り値": { "scan": "王手経路と合法手数" }, "副作用": {}, "エラー": { "invalid_argument": "合法手の適用に失敗した場合（通常は起きない）" } } */
[[nodiscard]] CheckScan scan_checks(const shogi::Position& position);

/* { "責務": { "build_checkability_map": "王手経路の着地点ごとの数を CheckabilityMap にまとめる" }, "処理": [ "各経路の着地点の index の数を1増やす" ], "引数": { "routes": "王手経路の一覧" }, "戻り値": { "map": "着地点ごとの王手手の数" }, "副作用": {}, "エラー": {} } */
[[nodiscard]] CheckabilityMap build_checkability_map(std::span<const CheckRoute> routes);

/* { "責務": { "EvasionMove": "王手されている側の合法手のうち、王手を解消する1手を表す" }, "フィールド": { "move": "王手を解消する合法手", "usi": "指し手の USI 表記", "king_move": "移動元が玉の位置なら true（玉の移動による解消）" }, "補足": [ "合駒と駒取りの区別は相手の攻撃線の解析が必要なため未実装（#410 の残り）", "king_move は玉の移動かどうかだけを表し、合駒・駒取りとは区別しない" ] } */
struct EvasionMove {
    shogi::Move move{};
    std::string usi{};
    bool king_move{false};
};

/* { "責務": { "list_evasions": "手番側が王手されているとき、王手を解消する合法手を列挙する（王手されていなければ空）" }, "処理": [ "is_in_check で手番側が王手されているかを判定し、されていなければ空を返す", "generate_legal_moves の合法手（自玉を王手に晒さない手）をすべて解消手とする", "移動元が玉の位置と一致するかで king_move を決める" ], "引数": { "position": "手番側が王手されているかもしれない局面" }, "戻り値": { "evasions": "王手を解消する合法手の一覧" }, "副作用": {}, "エラー": {} } */
[[nodiscard]] std::vector<EvasionMove> list_evasions(const shogi::Position& position);

} // namespace kadoka::prince_check
