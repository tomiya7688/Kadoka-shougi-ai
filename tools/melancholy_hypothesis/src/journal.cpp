#include "kadoka/melancholy/journal.hpp"

namespace kadoka::melancholy {

/*
{
  "責務": { "build_journal": "仮説集合（#418）から終了した仮説の記録を、集合内の順序のまま作る" },
  "処理": [
    "状態が Falsified または Revised の仮説（#418）だけを対象にする",
    "反例になった予測（failed が true）の識別子を集める"
  ],
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "entries": "終了した仮説（#418）の記録の列。集合に無ければ空" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
std::vector<JournalEntry> build_journal(const HypothesisSet& set) {
    std::vector<JournalEntry> entries;
    for (const Hypothesis& h : set.entries()) {
        if (h.status != HypothesisStatus::Falsified && h.status != HypothesisStatus::Revised) {
            continue;
        }
        JournalEntry entry;
        entry.id = h.id;
        entry.parent = h.parent;
        entry.revision_generation = h.revision_generation;
        entry.status = h.status;
        entry.claim = h.claim;
        entry.scope = h.scope;
        entry.falsifiers = h.falsifiers;
        for (const Prediction& prediction : h.predictions) {
            if (prediction.failed) {
                entry.falsified_predictions.push_back(prediction.id);
            }
        }
        entries.push_back(entry);
    }
    return entries;
}

} /* namespace kadoka::melancholy */
