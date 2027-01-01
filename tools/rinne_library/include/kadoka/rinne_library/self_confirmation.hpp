#pragma once

/* {"責務": "図書委員のリンネの自己確認（self-confirmation）防止の純粋関数（資料の由来の区分、学習候補の採用・除外、held-out 検証への分割）を提供する", "依存": "標準ライブラリのみ（rinne_library.hpp に依存しない）", "補足": "#406 の Self-confirmation 対策のうち、terminal truth 優先・自己探索資料と外部資料の分離・held-out validation を判定だけ実装する。学習の実行、対局による効果測定、Dataset Registry への接続は未実装（#406 依存先未達）"} */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::rinne_library {

/* {"責務": "kDefaultHeldOutPercent: 学習から外し held-out 検証に回す割合（%）", "補足": "初期値10は #406 の暫定値。実測後に見直す"} */
inline constexpr unsigned kDefaultHeldOutPercent = 10;

/* {"責務": "EvidenceOrigin: 資料を生成した由来。自己探索・生成リーグ・外部棋譜を区別し、索引を分けるために使う", "補足": "#406 の『自身の探索資料と外部資料は別索引』『由来を分離』に対応する"} */
enum class EvidenceOrigin {
    kSelfSearch,
    kLeague,
    kExternal,
};

/* {"責務": "origin_name: 由来の英字名を返す", "引数": {"origin": "由来"}, "戻り値": {"name": "由来の英字名"}, "副作用": "なし", "エラー": "なし"} */
std::string origin_name(EvidenceOrigin origin);

/* {"責務": "TrainingSample: 学習候補1件の、自己確認防止の判定に必要な要素", "フィールド": {"position_key": "局面キー（held-out の分割に使う。空でなく空白・制御文字を含まないこと）", "origin": "由来", "evaluator": "資料を生成した評価器の識別子", "proven": "終局などで証明済みか"}} */
struct TrainingSample {
    std::string position_key;
    EvidenceOrigin origin = EvidenceOrigin::kSelfSearch;
    std::string evaluator;
    bool proven = false;
};

/* {"責務": "SampleDecision: 学習候補1件の判定結果", "フィールド": {"train": "学習に使うか", "validation": "held-out 検証に使うか", "reason": "理由（proven, external_or_league, other_evaluator, self_confirmation, held_out のいずれか。除外時は self_confirmation）"}, "補足": "train と validation は同時に真にならない。両方偽なら除外"} */
struct SampleDecision {
    bool train = false;
    bool validation = false;
    std::string reason;
};

/* {"責務": "validate_training_sample: 学習候補の要素が判定に使える形かを確かめる", "処理": ["1: position_key が空でなく制御文字・空白・カンマを含まないかを確かめる", "2: evaluator が空でなく制御文字・空白・カンマを含まないかを確かめる"], "引数": {"sample": "検査する学習候補"}, "戻り値": {}, "副作用": "なし", "エラー": "不正なら invalid_argument"} */
void validate_training_sample(const TrainingSample& sample);

/* {"責務": "held_out_bucket: 局面キーから決定的に 0 以上 99 以下の区分を求める（同じ局面は常に同じ区分）", "処理": ["1: FNV-1a 64bit の hash を局面キーから求める", "2: 100 で割った余りを返す"], "引数": {"position_key": "局面キー"}, "戻り値": {"bucket": "0以上99以下の区分"}, "副作用": "なし", "エラー": "なし"} */
unsigned held_out_bucket(const std::string& position_key);

/* {"責務": "decide_training_sample: 学習候補1件について、学習・held-out・除外を決める", "処理": ["1: validate_training_sample で要素を検査する", "2: 自己探索資料で評価器が trainer_evaluator と同じかつ未証明なら除外する（reason=self_confirmation）", "3: held-out の区分（held_out_bucket < held_out_percent）に入るものは学習から外し検証に回す（reason=held_out）", "4: proven なら terminal truth を優先して学習に使う（reason=proven）", "5: 自己探索資料で別の評価器により生成されたものは学習に使う（reason=other_evaluator）", "6: 外部・リーグ由来は学習に使う（reason=external_or_league）"], "引数": {"sample": "学習候補", "trainer_evaluator": "学習する評価器の識別子", "held_out_percent": "検証に回す割合（0以上100以下）"}, "戻り値": {"decision": "判定結果"}, "副作用": "なし", "エラー": "要素が不正、または held_out_percent が100を超える時 invalid_argument"} */
SampleDecision decide_training_sample(const TrainingSample& sample, const std::string& trainer_evaluator,
                                      unsigned held_out_percent = kDefaultHeldOutPercent);

/* {"責務": "SafeguardPlan: 学習候補全体の分割結果。由来ごとの索引を分けて持つ", "フィールド": {"train_indices": "学習に使う候補の添字", "validation_indices": "held-out 検証に使う候補の添字", "excluded_indices": "除外した候補の添字", "self_search_train_count": "学習に使う自己探索資料の件数（由来別の索引の件数）", "external_train_count": "学習に使う外部・リーグ資料の件数"}} */
struct SafeguardPlan {
    std::vector<std::size_t> train_indices;
    std::vector<std::size_t> validation_indices;
    std::vector<std::size_t> excluded_indices;
    std::size_t self_search_train_count = 0;
    std::size_t external_train_count = 0;
};

/* {"責務": "plan_training_samples: 学習候補全体を自己確認防止の規則で分割し、由来ごとの件数を数える", "処理": ["1: 候補ごとに decide_training_sample を呼ぶ", "2: train・validation・除外の添字を振り分ける", "3: 学習に使う候補を由来ごとに数える"], "引数": {"samples": "学習候補の一覧", "trainer_evaluator": "学習する評価器の識別子", "held_out_percent": "検証に回す割合"}, "戻り値": {"plan": "分割結果"}, "副作用": "なし", "エラー": "いずれかの候補が不正なら invalid_argument"} */
SafeguardPlan plan_training_samples(const std::vector<TrainingSample>& samples, const std::string& trainer_evaluator,
                                    unsigned held_out_percent = kDefaultHeldOutPercent);

} // namespace kadoka::rinne_library
