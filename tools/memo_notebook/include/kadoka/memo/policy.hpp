#pragma once

#include "kadoka/engine.hpp"

#include <iosfwd>
#include <map>
#include <string>
#include <string_view>

namespace kadoka::memo {

/* {"責務": "実戦で使う固定方策（局面ごとの着手の重み）", "フィールド": {"weights": "手数を除く局面→USI着手→重み"}} */
struct MemoPolicy {
    std::map<std::string, std::map<std::string, double>> weights;

    /* {"責務": "版付きの行形式へ変換する", "戻り値": "保存用文字列"} */
    [[nodiscard]] std::string serialize() const;

    /* {"責務": "保存文字列から復元する", "引数": {"data": "serializeの出力"}, "戻り値": "方策", "エラー": {"invalid_argument": "形式の不一致・破損"}} */
    [[nodiscard]] static MemoPolicy deserialize(std::string_view data);
};

/* {"責務": "固定方策で手を選ぶ共通Engine。archiveを参照せず盤面を巻き戻さない", "処理": ["正の重みが最大の合法手を選ぶ", "方策に無ければ駒得の1手読みで選ぶ"], "フィールド": {"policy_": "構築時に固定した方策"}} */
class MemoEngine final : public shogi::Engine {
  public:
    /* {"責務": "方策を固定して作る", "引数": {"policy": "固定方策"}} */
    explicit MemoEngine(MemoPolicy policy);

    /* {"責務": "名前を返す", "戻り値": "memo_notebook"} */
    [[nodiscard]] std::string name() const override;

    /* {"責務": "局面の手を選ぶ", "引数": {"position": "局面", "limits": "制限（1手読みのため未使用）"}, "戻り値": "着手。合法手がなければResign。infoは選択元"} */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;
    using shogi::Engine::search;

  private:
    MemoPolicy policy_;
};

/* {"責務": "usi・isready・position・go・quitに応答する最小のUSIループ", "引数": {"in": "入力", "out": "出力", "engine": "手を選ぶEngine"}, "副作用": {"out": "USI応答を書く"}} */
void run_usi(std::istream& in, std::ostream& out, shogi::Engine& engine);

} // namespace kadoka::memo
