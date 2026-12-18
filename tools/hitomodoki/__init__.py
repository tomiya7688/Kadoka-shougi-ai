"""ヒトモドキ（Issue #315）。対局の着手列を Transformer で読む公式 AI の実装。

入口: usi_tokens（着手 ID）、game_record（対局記録と特徴量）、train（A/B 5 条件・学習）、
search（KV キャッシュの対局セッションと探索への接続）、expert_if（メリースライムへの返却）、
league（自分の対局での学習）、diagnostics（履歴の診断とベンチマーク）、manifest（公式 AI と登録）。
"""
