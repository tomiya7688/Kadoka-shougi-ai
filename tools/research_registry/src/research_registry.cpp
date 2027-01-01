#include "kadoka/research_registry/research_registry.hpp"

#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::research_registry {

namespace {

// 項目の識別子の最大長。tools/model_registry の valid_key と同じ値。
constexpr std::size_t max_id_size = 128;

// 要約の最大バイト数。tools/model_registry の license 等の上限と同じ値。
constexpr std::size_t max_summary_bytes = 4096;

/*
{
  "責務": {
    "reaches": "起点から根拠の辺をたどって目標に到達できるかを判定する"
  },
  "処理": [
    "起点の根拠を未訪問のスタックへ積む",
    "取り出した項目が目標なら到達済みとして true を返す",
    "未訪問の根拠を積み、スタックが空になるまで繰り返す"
  ],
  "引数": {
    "entries": "項目の表",
    "start": "たどり始める識別子（起点自身は目標に数えない）",
    "target": "到達を調べる識別子"
  },
  "戻り値": {
    "reached": "起点から目標へ1本以上の根拠の辺で到達できるならtrue"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "起点は登録済みであることを呼び出し側が保証する"
  ]
}
*/
bool reaches(const std::map<std::string, Entry, std::less<>>& entries, std::string_view start,
             std::string_view target) {
    // 訪問済みの識別子。循環があっても無限に回らないようにする。
    std::set<std::string, std::less<>> visited{};
    // たどる途中の識別子
    std::vector<std::string_view> stack{start};
    while (!stack.empty()) {
        const std::string_view current = stack.back();
        stack.pop_back();
        const auto found = entries.find(current);
        if (found == entries.end()) {
            continue;
        }
        for (const std::string& next : found->second.evidence_ids) {
            if (next == target) {
                return true;
            }
            // 未訪問の根拠だけを積む
            if (visited.insert(next).second) {
                stack.push_back(next);
            }
        }
    }
    return false;
}

/*
{
  "責務": {
    "is_valid_text": "不採用の理由の1項目が利用可能か判定する"
  },
  "処理": [
    "空でないことを確かめる",
    "要約と同じ上限（4096バイト）以下か確かめる"
  ],
  "引数": {
    "text": "検査する文字列"
  },
  "戻り値": {
    "valid": "利用可能ならtrue"
  },
  "副作用": {},
  "エラー": {}
}
*/
bool is_valid_text(std::string_view text) {
    return !text.empty() && text.size() <= max_summary_bytes;
}

/*
{
  "責務": {
    "is_valid_verdict": "不採用の理由の3つのフィールドがすべて利用可能か判定する"
  },
  "処理": [
    "条件・失敗理由・再検証条件のそれぞれに is_valid_text を適用する"
  ],
  "引数": {
    "verdict": "検査する不採用の理由"
  },
  "戻り値": {
    "valid": "3つすべて利用可能ならtrue"
  },
  "副作用": {},
  "エラー": {}
}
*/
bool is_valid_verdict(const Verdict& verdict) {
    return is_valid_text(verdict.conditions) && is_valid_text(verdict.failure_reason) &&
           is_valid_text(verdict.revalidation_condition);
}

} // namespace

/*
{
  "責務": {
    "is_valid_id": "項目の識別子が利用可能な形式か判定する"
  },
  "処理": [
    "空、128文字超、連続するドット（..）を拒否する",
    "先頭は英字か数字に限る",
    "以降は英数字・.・_・- のみ許可する"
  ],
  "引数": {
    "value": "検査する識別子"
  },
  "戻り値": {
    "valid": "利用可能ならtrue"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "規則は tools/model_registry の valid_key（ファイル名にも使うID）と同じ。共通化は未実装 (#293)"
  ]
}
*/
bool is_valid_id(std::string_view value) {
    if (value.empty() || value.size() > max_id_size || value.find("..") != std::string_view::npos) {
        return false;
    }
    for (std::size_t index = 0; index < value.size(); ++index) {
        const char c = value[index];
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool digit = c >= '0' && c <= '9';
        // 先頭は英数字に限り、以降は . _ - も許す
        if (!letter && !digit && (index == 0 || (c != '.' && c != '_' && c != '-'))) {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": {
    "add": "新しい項目を登録する"
  },
  "処理": [
    "項目の識別子・種類・要約を検証する",
    "識別子の重複を拒否する",
    "根拠の識別子が自己参照・重複・未登録でないか検査する",
    "検査を通った項目を登録する"
  ],
  "引数": {
    "entry": "登録する項目"
  },
  "戻り値": {},
  "副作用": {
    "entries_": "項目を1件追加する（失敗時は変更しない）"
  },
  "エラー": {
    "std::invalid_argument": "識別子・要約が不正、識別子の重複、自己参照、重複した根拠、未登録の根拠のいずれか"
  },
  "補足": [
    "新しい項目は、まだ誰からも根拠として参照されていないため、登録時に循環は生じない"
  ]
}
*/
void ResearchRegistry::add(Entry entry) {
    if (!is_valid_id(entry.id)) {
        throw std::invalid_argument("項目の識別子が不正です: " + entry.id);
    }
    if (entry.summary.empty() || entry.summary.size() > max_summary_bytes) {
        throw std::invalid_argument("要約は1バイト以上 " + std::to_string(max_summary_bytes) +
                                    " バイト以下にしてください: " + entry.id);
    }
    if (entries_.find(entry.id) != entries_.end()) {
        throw std::invalid_argument("項目の識別子が重複しています: " + entry.id);
    }
    if (entry.status == Status::rejected && !is_valid_verdict(entry.verdict)) {
        throw std::invalid_argument("不採用の項目には条件・失敗理由・再検証条件が必要です: " + entry.id);
    }
    // 検査済みの根拠。重複の検出に使う。
    std::set<std::string, std::less<>> seen{};
    for (const std::string& reference : entry.evidence_ids) {
        if (reference == entry.id) {
            throw std::invalid_argument("自己参照は拒否します: " + entry.id);
        }
        if (!seen.insert(reference).second) {
            throw std::invalid_argument("根拠が重複しています: " + entry.id + " -> " + reference);
        }
        if (entries_.find(reference) == entries_.end()) {
            throw std::invalid_argument("未登録の根拠は参照できません: " + entry.id + " -> " + reference);
        }
    }
    // 検査をすべて通過してから登録し、途中失敗で状態が変わらないようにする。
    const std::string key = entry.id;
    entries_.emplace(key, std::move(entry));
}

/*
{
  "責務": {
    "link": "既存の項目 from に、既存の項目 to を根拠として追加する"
  },
  "処理": [
    "両方の識別子が登録済みか確認する",
    "自己参照と既に張られた根拠の重複を拒否する",
    "to から from へ根拠をたどり、到達すれば循環として拒否する",
    "検査を通った根拠を from の根拠の列の末尾に追加する"
  ],
  "引数": {
    "from_id": "根拠を追加される項目の識別子",
    "to_id": "根拠として参照する項目の識別子"
  },
  "戻り値": {},
  "副作用": {
    "entries_": "from の evidence_ids に to を1件追加する（失敗時は変更しない）"
  },
  "エラー": {
    "std::out_of_range": "from_id または to_id が未登録",
    "std::invalid_argument": "自己参照、既に張られた根拠の重複、循環"
  }
}
*/
void ResearchRegistry::link(std::string_view from_id, std::string_view to_id) {
    const auto from = entries_.find(from_id);
    if (from == entries_.end()) {
        throw std::out_of_range("未登録の項目です: " + std::string(from_id));
    }
    if (entries_.find(to_id) == entries_.end()) {
        throw std::out_of_range("未登録の項目です: " + std::string(to_id));
    }
    if (from_id == to_id) {
        throw std::invalid_argument("自己参照は拒否します: " + std::string(from_id));
    }
    for (const std::string& reference : from->second.evidence_ids) {
        if (reference == to_id) {
            throw std::invalid_argument("根拠が重複しています: " + std::string(from_id) + " -> " + std::string(to_id));
        }
    }
    // to の根拠の先に from があれば、from -> to の追加で循環になる。
    if (reaches(entries_, to_id, from_id)) {
        throw std::invalid_argument("循環する根拠は拒否します: " + std::string(from_id) + " -> " + std::string(to_id));
    }
    from->second.evidence_ids.emplace_back(to_id);
}

/*
{
  "責務": {
    "find": "識別子に対応する項目を返す"
  },
  "処理": [
    "識別子で表を検索する"
  ],
  "引数": {
    "id": "検索する項目の識別子"
  },
  "戻り値": {
    "entry": "見つかった項目へのポインタ。無ければ nullptr"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "返すポインタは次の add または link まで有効"
  ]
}
*/
const Entry* ResearchRegistry::find(std::string_view id) const {
    const auto found = entries_.find(id);
    return found == entries_.end() ? nullptr : &found->second;
}

/*
{
  "責務": {
    "trace_evidence": "ある項目から根拠として直接・間接に参照される項目の全集合を返す"
  },
  "処理": [
    "起点の項目が登録済みか確認する",
    "根拠の辺を深さ優先でたどり、到達した識別子を重複なく集める",
    "起点自身は結果に含めず、識別子の昇順に並べて返す"
  ],
  "引数": {
    "id": "根拠をたどる起点の項目の識別子"
  },
  "戻り値": {
    "ids": "根拠の識別子の昇順の列（根拠が無ければ空）"
  },
  "副作用": {},
  "エラー": {
    "std::out_of_range": "起点の識別子が未登録"
  },
  "補足": [
    "同じ入力からは常に同じ順序の結果を返す"
  ]
}
*/
std::vector<std::string> ResearchRegistry::trace_evidence(std::string_view id) const {
    if (entries_.find(id) == entries_.end()) {
        throw std::out_of_range("未登録の項目です: " + std::string(id));
    }
    // 到達した根拠の全集合。std::set のため昇順に並ぶ。
    std::set<std::string, std::less<>> reached{};
    // たどる途中の識別子
    std::vector<std::string_view> stack{id};
    while (!stack.empty()) {
        const std::string_view current = stack.back();
        stack.pop_back();
        for (const std::string& next : entries_.find(current)->second.evidence_ids) {
            if (reached.insert(next).second) {
                stack.push_back(next);
            }
        }
    }
    // 循環は拒否されているが、起点が含まれても結果から外す
    reached.erase(std::string(id));
    return std::vector<std::string>(reached.begin(), reached.end());
}

/*
{
  "責務": {
    "ids": "登録済みの項目の識別子を昇順に返す"
  },
  "処理": [
    "表のキー順に識別子を集める"
  ],
  "引数": {},
  "戻り値": {
    "ids": "識別子の昇順の列"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<std::string> ResearchRegistry::ids() const {
    std::vector<std::string> result{};
    result.reserve(entries_.size());
    for (const auto& [key, entry] : entries_) {
        result.push_back(key);
    }
    return result;
}

/*
{
  "責務": {
    "size": "登録済みの項目数を返す"
  },
  "処理": [
    "表の要素数を返す"
  ],
  "引数": {},
  "戻り値": {
    "count": "登録済みの項目数"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::size_t ResearchRegistry::size() const {
    return entries_.size();
}

/*
{
  "責務": {
    "set_status": "既存の項目の状態を変更する（rejected は reject を使う）"
  },
  "処理": [
    "識別子が登録済みか確認する",
    "rejected への変更は拒否する",
    "項目の status を更新する"
  ],
  "引数": {
    "id": "状態を変更する項目の識別子",
    "status": "新しい状態"
  },
  "戻り値": {},
  "副作用": {
    "entries_": "対象の項目の status を変更する"
  },
  "エラー": {
    "std::out_of_range": "識別子が未登録",
    "std::invalid_argument": "status が rejected"
  }
}
*/
void ResearchRegistry::set_status(std::string_view id, Status status) {
    const auto found = entries_.find(id);
    if (found == entries_.end()) {
        throw std::out_of_range("未登録の項目です: " + std::string(id));
    }
    if (status == Status::rejected) {
        throw std::invalid_argument("不採用には reject を使ってください: " + std::string(id));
    }
    found->second.status = status;
}

/*
{
  "責務": {
    "reject": "既存の項目を不採用にし、条件・失敗理由・再検証条件を保存する"
  },
  "処理": [
    "識別子が登録済みか確認する",
    "3つの理由がすべて利用可能か検査する",
    "状態を rejected にし、理由を保存する（項目は削除しない）"
  ],
  "引数": {
    "id": "不採用にする項目の識別子",
    "verdict": "不採用の理由"
  },
  "戻り値": {},
  "副作用": {
    "entries_": "対象の項目の status と verdict を更新する（失敗時は変更しない）"
  },
  "エラー": {
    "std::out_of_range": "識別子が未登録",
    "std::invalid_argument": "理由のいずれかが空、または4096バイト超"
  }
}
*/
void ResearchRegistry::reject(std::string_view id, Verdict verdict) {
    const auto found = entries_.find(id);
    if (found == entries_.end()) {
        throw std::out_of_range("未登録の項目です: " + std::string(id));
    }
    if (!is_valid_verdict(verdict)) {
        throw std::invalid_argument("条件・失敗理由・再検証条件は空でなく4096バイト以下にしてください: " +
                                    std::string(id));
    }
    found->second.status = Status::rejected;
    found->second.verdict = std::move(verdict);
}

/*
{
  "責務": {
    "status_name": "状態を英語の識別子の文字列に変換する"
  },
  "処理": [
    "Status の各値に対応する文字列を返す"
  ],
  "引数": {
    "status": "変換する状態"
  },
  "戻り値": {
    "name": "proposed などの文字列"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::string_view status_name(Status status) {
    switch (status) {
    case Status::proposed:
        return "proposed";
    case Status::implementing:
        return "implementing";
    case Status::tested:
        return "tested";
    case Status::adopted:
        return "adopted";
    case Status::rejected:
        return "rejected";
    case Status::superseded:
        return "superseded";
    }
    return "";
}

/*
{
  "責務": {
    "parse_status": "文字列から状態を読み取る"
  },
  "処理": [
    "全状態の文字列と比較し、一致する状態を返す",
    "一致しなければ空を返す"
  ],
  "引数": {
    "name": "proposed などの文字列"
  },
  "戻り値": {
    "status": "読み取れた状態。未知の文字列なら空"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<Status> parse_status(std::string_view name) {
    constexpr Status all[] = {Status::proposed, Status::implementing, Status::tested,
                              Status::adopted,  Status::rejected,     Status::superseded};
    for (const Status status : all) {
        if (status_name(status) == name) {
            return status;
        }
    }
    return std::nullopt;
}

} // namespace kadoka::research_registry
