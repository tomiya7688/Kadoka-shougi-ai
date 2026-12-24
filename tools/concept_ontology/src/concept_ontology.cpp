#include "kadoka/concept_ontology/concept_ontology.hpp"

#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::concept_ontology {
namespace {

// 概念IDの最大長。外部データのキーとして扱いやすい長さに限る。
constexpr std::size_t kMaxConceptIdLength = 64;

/*
{
  "責務": { "is_lower_or_digit_or_underscore": "文字が英小文字・数字・アンダースコアのいずれかかを判定する" },
  "処理": ["ASCIIの範囲で判定する"],
  "引数": { "c": "判定する文字" },
  "戻り値": { "ok": "該当すればtrue" },
  "副作用": {},
  "エラー": {}
}
*/
bool is_lower_or_digit_or_underscore(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}

/*
{
  "責務": { "validate_games": "対象ゲーム名の列が1つ以上で、空や重複を含まないかを確かめ、集合にして返す" },
  "処理": [
    "列が空でないか確かめる",
    "各名前が空でないか確かめる",
    "同じ名前が2回現れないか確かめて集合に入れる"
  ],
  "引数": { "games": "検査する対象ゲーム名の列" },
  "戻り値": { "set": "検査済みのゲーム名の集合" },
  "副作用": {},
  "エラー": {
    "invalid_argument": "列が空、空の名前、または重複した名前がある"
  }
}
*/
std::set<std::string> validate_games(const std::vector<std::string>& games) {
    if (games.empty())
        throw std::invalid_argument("concept must target at least one game");
    std::set<std::string> result;
    for (const auto& game : games) {
        if (game.empty())
            throw std::invalid_argument("game name must be non-empty");
        // 同じゲームを2回指定すると対象の数え方が曖昧になるため拒否する。
        if (!result.insert(game).second)
            throw std::invalid_argument("duplicate game name in concept");
    }
    return result;
}

} // namespace

/*
{
  "責務": { "is_valid_concept_id": "概念IDが英字のsnake_caseの形式かを判定する" },
  "処理": [
    "空でないことと長さの上限を確かめる",
    "先頭が英小文字か確かめる",
    "以降が英小文字・数字・アンダースコアだけか確かめる"
  ],
  "引数": { "id": "検査する概念ID" },
  "戻り値": { "valid": "形式に合うならtrue" },
  "副作用": {},
  "エラー": {},
  "補足": ["ID は外部データとの対応キーになるため、空白や大文字を許さない"]
}
*/
bool is_valid_concept_id(std::string_view id) {
    if (id.empty() || id.size() > kMaxConceptIdLength)
        return false;
    if (!(id.front() >= 'a' && id.front() <= 'z'))
        return false;
    for (const char c : id) {
        if (!is_lower_or_digit_or_underscore(c))
            return false;
    }
    return true;
}

/*
{
  "責務": { "add_concept": "概念を1つ辞書に登録する" },
  "処理": [
    "IDの形式を確かめる",
    "説明が空でないか確かめる",
    "対象ゲームを検査する",
    "同じIDの概念が無いか確かめて登録する"
  ],
  "引数": {
    "id": "英字の概念ID",
    "description": "概念の説明",
    "games": "対象ゲーム名の列"
  },
  "戻り値": [],
  "副作用": { "辞書": "概念を1つ追加する" },
  "エラー": {
    "invalid_argument": "不正なID、空の説明、対象ゲームの不備、重複したID"
  }
}
*/
void ConceptOntology::add_concept(std::string id, std::string description, std::vector<std::string> games) {
    if (!is_valid_concept_id(id))
        throw std::invalid_argument("concept id must be lower snake_case within 64 characters");
    if (description.empty())
        throw std::invalid_argument("concept description must be non-empty");
    auto targets = validate_games(games);
    // 同じIDの概念は2つの定義を持つことになるため、上書きせず拒否する。
    if (concepts_.contains(id))
        throw std::invalid_argument("duplicate concept id");
    ConceptEntry entry{id, std::move(description), std::move(targets)};
    concepts_.emplace(std::move(id), std::move(entry));
}

/*
{
  "責務": { "add_game_mapping": "ゲーム固有の要素を、そのゲームが対象とする概念へ写像して登録する" },
  "処理": [
    "ゲーム名と要素名が空でないか確かめる",
    "概念IDが辞書に存在するか確かめる",
    "概念の対象ゲームにゲーム名が含まれるか確かめる",
    "同じ(ゲーム名, 要素)の写像が無いか確かめて登録する"
  ],
  "引数": {
    "game": "ゲーム名",
    "element": "ゲーム固有の要素を表す名前",
    "concept_id": "写像先の概念ID"
  },
  "戻り値": [],
  "副作用": { "対応表": "写像を1つ追加する" },
  "エラー": {
    "invalid_argument": "空の名前、未登録の概念、対象外のゲーム、重複した写像"
  },
  "補足": ["同じ要素を2つの概念へ写すと結果が一意に決まらないため、上書きせず拒否する"]
}
*/
void ConceptOntology::add_game_mapping(std::string game, std::string element, std::string concept_id) {
    if (game.empty() || element.empty())
        throw std::invalid_argument("game and element must be non-empty");
    const auto concept_found = concepts_.find(concept_id);
    if (concept_found == concepts_.end())
        throw std::invalid_argument("mapping target concept is not registered");
    // 対象外のゲームに概念を割り当てると、Adapterの宣言に無い概念を使うことになるため拒否する。
    if (!concept_found->second.games.contains(game))
        throw std::invalid_argument("concept is not declared for this game");
    auto key = std::make_pair(std::move(game), std::move(element));
    if (mappings_.contains(key))
        throw std::invalid_argument("duplicate game mapping");
    mappings_.emplace(std::move(key), std::move(concept_id));
}

/*
{
  "責務": { "contains": "概念IDが辞書に登録されているかを返す" },
  "処理": ["IDで辞書を探す"],
  "引数": { "id": "探す概念ID" },
  "戻り値": { "found": "登録されていればtrue" },
  "副作用": {},
  "エラー": {}
}
*/
bool ConceptOntology::contains(std::string_view id) const {
    return concepts_.find(id) != concepts_.end();
}

/*
{
  "責務": { "find_concept": "概念IDに対応する登録内容を探す" },
  "処理": ["IDで辞書を探し、見つかれば内容の写しを返す"],
  "引数": { "id": "探す概念ID" },
  "戻り値": { "entry": "見つかった概念の内容。無ければnullopt" },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<ConceptEntry> ConceptOntology::find_concept(std::string_view id) const {
    const auto found = concepts_.find(id);
    if (found == concepts_.end())
        return std::nullopt;
    return found->second;
}

/*
{
  "責務": { "concept_for": "ゲーム固有の要素に対応する概念IDを探す" },
  "処理": ["(ゲーム名, 要素)の組で写像を探す"],
  "引数": {
    "game": "ゲーム名",
    "element": "ゲーム固有の要素名"
  },
  "戻り値": { "concept_id": "写像先の概念ID。無ければnullopt" },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<std::string> ConceptOntology::concept_for(std::string_view game, std::string_view element) const {
    const auto found = mappings_.find(std::make_pair(std::string(game), std::string(element)));
    if (found == mappings_.end())
        return std::nullopt;
    return found->second;
}

/*
{
  "責務": { "concepts_for_game": "ゲームが対象とする概念IDを列挙する" },
  "処理": ["辞書を順に見て、対象ゲームに含まれる概念IDを集める"],
  "引数": { "game": "ゲーム名" },
  "戻り値": { "ids": "概念IDの列（IDの昇順）。対象が無ければ空" },
  "副作用": {},
  "エラー": {},
  "補足": ["Adapterが宣言に無い概念を使わないかの検査に使う"]
}
*/
std::vector<std::string> ConceptOntology::concepts_for_game(std::string_view game) const {
    std::vector<std::string> ids;
    // concepts_ は ID の昇順に並ぶため、そのまま集めれば昇順になる。
    for (const auto& [id, entry] : concepts_) {
        if (entry.games.contains(std::string(game)))
            ids.push_back(id);
    }
    return ids;
}

/*
{
  "責務": { "concept_count": "登録されている概念の数を返す" },
  "戻り値": { "count": "概念の数" },
  "副作用": {},
  "エラー": {}
}
*/
std::size_t ConceptOntology::concept_count() const {
    return concepts_.size();
}

/*
{
  "責務": { "mapping_count": "登録されているゲーム固有の写像の数を返す" },
  "戻り値": { "count": "写像の数" },
  "副作用": {},
  "エラー": {}
}
*/
std::size_t ConceptOntology::mapping_count() const {
    return mappings_.size();
}

/*
{
  "責務": { "declare_concept_support": "Game Adapter が概念の推定器と教師ラベル源の有無を宣言して登録する" },
  "処理": [
    "ゲーム名が空でないか確かめる",
    "概念IDが辞書に存在し、そのゲームの対象に含まれるか確かめる",
    "同じ(ゲーム名, 概念ID)の宣言が無いか確かめて登録する"
  ],
  "引数": {
    "game": "ゲーム名",
    "concept_id": "宣言する概念ID",
    "has_estimator": "概念の推定器を持つか",
    "has_label_source": "教師ラベル源を持つか"
  },
  "戻り値": [],
  "副作用": { "宣言表": "宣言を1つ追加する" },
  "エラー": {
    "invalid_argument": "空のゲーム名、未登録の概念、対象外のゲーム、重複した宣言"
  },
  "補足": ["宣言は上書きせず拒否する。宣言の変更は辞書を作り直して行う"]
}
*/
void ConceptOntology::declare_concept_support(std::string game, std::string concept_id, bool has_estimator,
                                              bool has_label_source) {
    if (game.empty())
        throw std::invalid_argument("adapter game name must be non-empty");
    const auto concept_found = concepts_.find(concept_id);
    if (concept_found == concepts_.end())
        throw std::invalid_argument("declared concept is not registered");
    // 対象外のゲームの宣言は、そのゲームの対象概念の範囲を超えるため拒否する。
    if (!concept_found->second.games.contains(game))
        throw std::invalid_argument("concept is not declared for this game");
    auto key = std::make_pair(game, concept_id);
    if (supports_.contains(key))
        throw std::invalid_argument("duplicate concept support declaration");
    ConceptSupport support{std::move(game), std::move(concept_id), has_estimator, has_label_source};
    supports_.emplace(std::move(key), std::move(support));
}

/*
{
  "責務": { "find_concept_support": "(ゲーム名, 概念ID)に対応する推定器・教師ラベル源の宣言を探す" },
  "処理": ["(ゲーム名, 概念ID)の組で宣言を探す"],
  "引数": {
    "game": "ゲーム名",
    "concept_id": "概念ID"
  },
  "戻り値": { "support": "見つかった宣言。無ければnullopt" },
  "副作用": {},
  "エラー": {}
}
*/
std::optional<ConceptSupport> ConceptOntology::find_concept_support(std::string_view game,
                                                                    std::string_view concept_id) const {
    const auto found = supports_.find(std::make_pair(std::string(game), std::string(concept_id)));
    if (found == supports_.end())
        return std::nullopt;
    return found->second;
}

/*
{
  "責務": { "is_declared_for_game": "ゲームが概念を宣言しているかを返す。宣言に無い概念を補助学習や分析に使わないための検査に使う" },
  "処理": ["(ゲーム名, 概念ID)の宣言が登録されているかを調べる"],
  "引数": {
    "game": "ゲーム名",
    "concept_id": "使おうとする概念ID"
  },
  "戻り値": { "declared": "宣言が登録されていればtrue" },
  "副作用": {},
  "エラー": {}
}
*/
bool ConceptOntology::is_declared_for_game(std::string_view game, std::string_view concept_id) const {
    return supports_.contains(std::make_pair(std::string(game), std::string(concept_id)));
}

/*
{
  "責務": { "register_initial_concepts": "kInitialConcepts の12種を、指定した対象ゲームつきで辞書へ登録する" },
  "処理": [
    "定義を順に取り出す",
    "各定義を同じ対象ゲームで add_concept へ渡す"
  ],
  "引数": {
    "ontology": "登録先の辞書",
    "games": "全初期概念の対象ゲーム名の列"
  },
  "戻り値": [],
  "副作用": { "辞書": "初期概念を登録する" },
  "エラー": {
    "invalid_argument": "対象ゲームの不備、または辞書に同じIDの概念が既にある"
  },
  "補足": ["途中で失敗した場合、それまでに登録された概念は残る"]
}
*/
void register_initial_concepts(ConceptOntology& ontology, const std::vector<std::string>& games) {
    for (const auto& definition : kInitialConcepts)
        ontology.add_concept(std::string(definition.id), std::string(definition.description), games);
}

} // namespace kadoka::concept_ontology
