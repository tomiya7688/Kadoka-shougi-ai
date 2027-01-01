#pragma once

// {
//   責務: [展開候補の葉（open 集合）を、評価順序と同点順序を固定した優先キューで取り出す],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <optional>
#include <queue>
#include <vector>

namespace kadoka::pure_best_first {

/*
{
  "責務": { "OpenEntry": "open 集合の1要素（葉の添字・作成時の版・同点順序の番号）を保持する" },
  "フィールド": {
    "depth": "葉の深さ（浅いほど先に取る）",
    "seq": "作成順の番号（同じ深さの同点順。集合が一意に付与する）",
    "node": "葉の添字",
    "version": "作成時の葉の版（展開で版が変わると古い要素として捨てる）"
  }
}
*/
struct OpenEntry {
    int depth = 0;
    std::uint64_t seq = 0;
    std::size_t node = 0;
    std::uint64_t version = 0;
};

/*
{
  "責務": { "OpenEntryLater": "優先キューで、浅い深さ・若い作成番号を先頭にする比較を与える" },
  "処理": ["深さが違えば浅い方を先にする", "深さが同じなら作成順が早い方を先にする"],
  "補足": ["深さと作成番号の組は一意なので、取り出し順は入力だけで決まる（#482 実装境界 v3）"]
}
*/
struct OpenEntryLater {
    /*
    {
      "責務": { "operator()": "lhs が rhs より後に取り出されるかを判定する" },
      "引数": {
        "lhs": "比較する左の要素",
        "rhs": "比較する右の要素"
      },
      "戻り値": { "later": "lhs が後に取り出される時 true" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] bool operator()(const OpenEntry& lhs, const OpenEntry& rhs) const {
        if (lhs.depth != rhs.depth)
            return lhs.depth > rhs.depth;
        return lhs.seq > rhs.seq;
    }
};

/*
{
  "責務": { "OpenSet": "展開候補の葉を作成順の番号付きで保持し、有効な葉を評価順序どおりに取り出す" },
  "処理": [
    "push で葉を入れると、作成順の番号を一意に付ける",
    "pop_valid は先頭から取り出し、有効でない要素（展開済み・古い版）は捨てる"
  ],
  "フィールド": {
    "queue": "葉の優先キュー",
    "next_seq": "次に付与する作成順の番号"
  },
  "補足": [
    "同じ木の中の相対順序は作成順で決まるため、木ごとに集合を分けても全体の番号と同じ順になる",
    "展開済みの葉を消す処理は持たず、取り出し時に有効性で捨てる（lazy deletion）"
  ]
}
*/
class OpenSet {
  public:
    /*
    {
      "責務": { "push": "葉を集合へ入れ、作成順の番号を付ける" },
      "引数": {
        "depth": "葉の深さ",
        "node": "葉の添字",
        "version": "作成時の葉の版"
      },
      "戻り値": {},
      "副作用": "キューの要素と次の番号を増やす"
    }
    */
    void push(const int depth, const std::size_t node, const std::uint64_t version) {
        OpenEntry entry;
        entry.depth = depth;
        entry.seq = next_seq_++;
        entry.node = node;
        entry.version = version;
        queue_.push(entry);
    }

    /*
    {
      "責務": { "pop_valid": "評価順序で先頭から取り出し、有効な最初の葉の添字を返す" },
      "処理": [
        "先頭の要素を取り出す",
        "is_valid が偽（展開済み・古い版など）なら捨てて次へ進む",
        "有効な要素が見つかったら、その葉の添字を返す"
      ],
      "引数": { "is_valid": "要素が今も展開候補として有効かを返す関数" },
      "戻り値": { "node": "有効な葉の添字。無ければ空" },
      "副作用": "取り出した無効な要素と有効な要素を集合から除く"
    }
    */
    template <typename IsValid> [[nodiscard]] std::optional<std::size_t> pop_valid(IsValid is_valid) {
        while (!queue_.empty()) {
            const OpenEntry entry = queue_.top();
            queue_.pop();
            if (is_valid(entry))
                return entry.node;
        }
        return std::nullopt;
    }

    /*
    {
      "責務": { "empty": "集合に要素が無いかを判定する（無効な要素を含みうる）" },
      "戻り値": { "empty": "要素が無ければ true" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] bool empty() const {
        return queue_.empty();
    }

    /*
    {
      "責務": { "size": "集合の要素数を返す（無効な要素を含みうる）" },
      "戻り値": { "size": "要素数" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::size_t size() const {
        return queue_.size();
    }

  private:
    std::priority_queue<OpenEntry, std::vector<OpenEntry>, OpenEntryLater> queue_{};
    std::uint64_t next_seq_ = 0;
};

} // namespace kadoka::pure_best_first
