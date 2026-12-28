"""Board-GhostNet の PyTorch 版と C++ 版の一致、学習 1 step、比較と Dashboard の試験（Issue #401）。"""

from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from ghost_net.report import matched_pairs, render_dashboard  # noqa: E402

try:
    import torch
except ImportError:  # torch が無い環境では C++ との一致確認を省く（Issue #401）
    torch = None


# {
#   "責務": {"check_report": "matched の対応と Dashboard の出力を確かめる"},
#   "処理": ["近い組だけが残ることを確かめる", "HTML に値と未測定が出ることを確かめる"],
#   "引数": {},
#   "戻り値": []
# }
def check_report() -> None:
    ours = [{"name": "a", "params": 100}, {"name": "b", "params": 200}]
    theirs = [{"name": "x", "params": 205}, {"name": "far", "params": 1000}]
    assert [(p["ours"], p["theirs"]) for p in matched_pairs(ours, theirs, "params")] == [("b", "x")]
    page = render_dashboard({"device": "<cpu>", "entries": ours})
    assert "&lt;cpu&gt;" in page and "未測定" in page


# {
#   "責務": {"check_parity": "学習 1 step 後の torch の重みを export し、C++ の出力と一致することを確かめる"},
#   "処理": ["WDL の損失で 1 step 学習する", "重みと入力をファイルへ書く", "C++ を --eval で実行して比べる（intrinsic-only も）"],
#   "引数": {"binary": "ghost_net_bench の path"},
#   "戻り値": []
# }
def check_parity(binary: str) -> None:
    from learning_core.ghostnet import BoardGhostNet, GhostNetConfig, export_parameters

    torch.manual_seed(401)
    torch.set_num_threads(1)
    for ratio, kernel, spatial, se in ((1, 3, 0, 0), (2, 3, 0, 0), (3, 5, 3, 4), (4, 3, 5, 2)):
        config = GhostNetConfig(input_channels=4, width=10, expand_channels=18, blocks=2, ratio=ratio, cheap_kernel=kernel,
                                spatial_kernel=spatial, se_reduction=se, policy_channels=2, value_hidden=6)
        model = BoardGhostNet(config)
        optimizer = torch.optim.SGD(model.parameters(), lr=0.01)
        logits, wdl = model.forward_wdl(torch.rand(8, 4, 9, 9))
        (logits.square().mean() + torch.nn.functional.cross_entropy(wdl, torch.arange(8) % 3)).backward()
        optimizer.step()
        model.eval()
        x = torch.rand(1, 4, 9, 9)
        with tempfile.TemporaryDirectory() as directory:
            weights = Path(directory) / "w.bin"
            planes = Path(directory) / "x.bin"
            weights.write_bytes(export_parameters(model).numpy().astype("<f4").tobytes())
            planes.write_bytes(x.numpy().astype("<f4").tobytes())
            for intrinsic_only in (False, True):
                args = [4, 10, 18, 2, ratio, kernel, spatial, se, 2, 6, weights, planes, int(intrinsic_only)]
                out = subprocess.run([binary, "--eval", *map(str, args)], check=True, capture_output=True, text=True).stdout
                got = torch.tensor([float(v) for v in out.split()])
                with torch.no_grad():
                    policy, wdl_logits = model.forward_wdl(x, intrinsic_only)
                want = torch.cat([policy[0], torch.softmax(wdl_logits[0], dim=0)])
                assert got.shape == want.shape
                assert torch.allclose(got, want, atol=1e-4, rtol=1e-4), (ratio, intrinsic_only, (got - want).abs().max())


if __name__ == "__main__":
    check_report()
    if torch is None:
        print("torch がないため、C++ との一致確認は省きました")
    else:
        check_parity(sys.argv[1])
