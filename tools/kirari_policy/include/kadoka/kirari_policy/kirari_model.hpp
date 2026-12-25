#pragma once

#include "kadoka/kirari_policy/kirari_policy.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::kirari {

// 重みファイルの書式の版番号。読込時にこの値と一致しなければ拒否する（#469）
inline constexpr std::uint32_t kKirariModelFormatVersion = 1;

/*
{
  "責務": { "KirariModelFile": "版の名前と重みを 1 組にして、ファイルの単位として保持する" },
  "フィールド": {
    "model_version": "モデル版の名前。空白を含まず、1 文字以上 64 文字以下",
    "weights": "保存する重み"
  },
  "補足": ["書式は テキスト（1 行 1 項目、数値は 17 桁で書き、往復で同じ値に戻る）"]
}
*/
struct KirariModelFile {
    std::string model_version;
    KirariWeights weights;
};

/*
{
  "責務": { "KirariModelLoad": "読込の結果。成功したか、失敗して fallback したかと、その理由を保持する" },
  "フィールド": {
    "network": "読込に成功した重み、または失敗時に設定から作った未学習の重み（fallback）",
    "loaded": "読込に成功した時 true",
    "model_version": "読込に成功した時の版名。fallback の時は空",
    "reason": "fallback の理由。読込に成功した時は空"
  },
  "補足": ["fallback の時も network は設定から作られ、推論を続けられる（#469）"]
}
*/
struct KirariModelLoad {
    KirariPolicyNetwork network;
    bool loaded{false};
    std::string model_version;
    std::string reason;
};

/*
{
  "責務": { "KirariModelEvent": "版の管理で起きた出来事を 1 件の記録として保持する" },
  "フィールド": {
    "action": "publish（版の追加）、rollback（直前の版へ戻した）、rollback_refused（戻せなかった）のいずれか",
    "model_version": "出来事の対象の版名。戻せなかった時は現在の版名",
    "detail": "補足の文字列。例: 直前の版へ戻した理由や、戻せなかった理由"
  }
}
*/
struct KirariModelEvent {
    std::string action;
    std::string model_version;
    std::string detail;
};

/*
{
  "責務": { "serialize_model": "版の名前と重みを、テキストの書式にして返す" },
  "処理": [
    "版の名前が空白を含まず、長さが範囲内かを確かめる",
    "H・隠れ層の幅・入力幅が互いに整合し、配列の長さが一致するかを確かめる",
    "すべての値が有限であることを確かめ、17 桁の数値で 1 行ずつ書く"
  ],
  "引数": { "model": "保存する版と重み" },
  "戻り値": { "text": "ファイルの内容" },
  "エラー": { "std::invalid_argument": "版の名前、形、値のいずれかが不正" }
}
*/
[[nodiscard]] std::string serialize_model(const KirariModelFile& model);

/*
{
  "責務": { "parse_model": "テキストの書式から版の名前と重みを読み取る" },
  "処理": [
    "書式の版番号、キーワードの順、件数を 1 つずつ確かめる",
    "H から定まる入力幅と、配列の件数が一致するかを確かめる",
    "数値が有限であり、余分な文字が無いことを確かめる"
  ],
  "引数": { "text": "ファイルの内容" },
  "戻り値": { "model": "読み取った版と重み" },
  "エラー": { "std::runtime_error": "書式、件数、数値、版の名前が不正" }
}
*/
[[nodiscard]] KirariModelFile parse_model(const std::string& text);

/*
{
  "責務": { "save_model_file": "版の名前と重みを指定のファイルへ保存する" },
  "処理": [
    "内容を serialize_model で作り、同じ場所の一時ファイルへ書く",
    "書き終えた一時ファイルを指定の名前へ置き換える（途中で壊れた中身を残さない）"
  ],
  "引数": {
    "path": "保存先のファイル名",
    "model": "保存する版と重み"
  },
  "副作用": { "ファイル": "保存先のファイルを作るか置き換える" },
  "エラー": { "std::invalid_argument": "版または重みが不正", "std::runtime_error": "書き込みや置き換えに失敗" }
}
*/
void save_model_file(const std::string& path, const KirariModelFile& model);

/*
{
  "責務": { "load_model_or_fallback": "保存済みの重みを読み込む。失敗した時は設定から作った未学習の重みへ fallback し、理由を記録する" },
  "処理": [
    "ファイルを開いて parse_model で読み、H・隠れ層の幅が設定と一致するかを確かめる",
    "一致すれば重みを取り込んで loaded = true にする",
    "どこかで失敗したら、設定から作った未学習の重みを使い、理由を reason に書く"
  ],
  "引数": {
    "path": "読込元のファイル名",
    "config": "設定。H と隠れ層の幅を読込結果と照らす"
  },
  "戻り値": { "load": "読込の結果（network は必ず使える状態）" },
  "エラー": { "std::invalid_argument": "設定が範囲外の時のみ（KirariPolicyNetwork と同じ）" },
  "補足": ["読込の失敗（ファイルが無い、書式の誤り、設定との不一致）は例外にせず fallback にする"]
}
*/
[[nodiscard]] KirariModelLoad load_model_or_fallback(const std::string& path, const KirariPolicyConfig& config);

/*
{
  "責務": { "KirariModelVersions": "モデル版を複数保持し、現在の版と直前の版への戻し（ロールバック）と出来事の記録を管理する" },
  "処理": [
    "publish で版を追加し、それを現在の版にする",
    "rollback で現在の版を取り消し、直前に使っていた版へ戻す",
    "すべての版の追加・戻し・戻せなかった試みを events に残す"
  ],
  "フィールド": {
    "entries_": "追加された版と重みの一覧（追加順）",
    "active_stack_": "現在の版までの使用順の添字（末尾が現在）",
    "events_": "出来事の記録（追加順）"
  },
  "補足": [
    "版の一覧は対局をまたいで保持するためのものではない。保存は save_model_file が行う（#469）",
    "推論中は現在の版を変えない。版の切り替えは対局外で呼ぶこと（#469）"
  ]
}
*/
class KirariModelVersions {
  public:
    /*
    {
      "責務": { "publish": "新しい版を追加し、現在の版にする" },
      "処理": ["同じ名前の版が無いことを確かめ、重みの複製と共に追加して使用順の末尾に積む"],
      "引数": {
        "model_version": "版の名前。空白を含まず 1 文字以上 64 文字以下",
        "weights": "その版の重み"
      },
      "副作用": { "版": "追加され、現在の版になる。出来事 publish を記録する" },
      "エラー": { "std::invalid_argument": "版の名前が不正、または同じ名前の版が既にある" }
    }
    */
    void publish(const std::string& model_version, const KirariWeights& weights);

    /*
    {
      "責務": { "rollback": "現在の版を取り消し、直前に使っていた版へ戻す" },
      "処理": [
        "使用順に直前の版があるかを確かめる",
        "あれば現在の版を外し、直前の版を現在にする。出来事 rollback を記録する",
        "無ければ何も変えず、出来事 rollback_refused を記録する"
      ],
      "戻り値": { "rolled_back": "戻せた時 true" },
      "副作用": { "現在の版": "戻せた時だけ変わる。出来事を 1 件記録する" }
    }
    */
    bool rollback();

    /*
    {
      "責務": { "active_version": "現在の版の名前を返す" },
      "戻り値": { "model_version": "現在の版の名前" },
      "エラー": { "std::logic_error": "版が 1 つも無い" }
    }
    */
    [[nodiscard]] const std::string& active_version() const;

    /*
    {
      "責務": { "active_weights": "現在の版の重みを返す" },
      "戻り値": { "weights": "現在の版の重みへの参照" },
      "エラー": { "std::logic_error": "版が 1 つも無い" }
    }
    */
    [[nodiscard]] const KirariWeights& active_weights() const;

    /*
    {
      "責務": { "events": "出来事の記録を追加順に返す" },
      "戻り値": { "events": "出来事の記録の一覧" }
    }
    */
    [[nodiscard]] const std::vector<KirariModelEvent>& events() const noexcept;

  private:
    struct Entry {
        std::string model_version;
        KirariWeights weights;
    };

    std::vector<Entry> entries_;
    std::vector<std::size_t> active_stack_;
    std::vector<KirariModelEvent> events_;
};

} // namespace kadoka::shogi::kirari
