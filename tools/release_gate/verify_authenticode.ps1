# {
#   "責務": "Windows の配布バイナリの Authenticode 署名を検証する release gate（Issue #152）。",
#   "処理": "各ファイルについて、署名が有効、RFC 3161 などの時刻印がある、署名証明書が自己署名でないことを確かめる。署名する側は証明書の調達待ちで未接続（#152）。",
#   "引数": {"Path": "検証するファイル（1件以上）"},
#   "戻り値": "全て合格は終了コード 0、1件でも不合格または対象が無い場合は 1"
# }
param([Parameter(Mandatory = $true)][string[]]$Path)

$ErrorActionPreference = "Stop"
$failed = 0
foreach ($file in $Path) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
        Write-Host "NG (ファイルが無い): $file"
        $failed++
        continue
    }
    $signature = Get-AuthenticodeSignature -LiteralPath $file
    if ($signature.Status -ne "Valid") {
        Write-Host "NG (署名が有効でない: $($signature.Status)): $file"
        $failed++
    }
    elseif ($null -eq $signature.TimeStamperCertificate) {
        Write-Host "NG (時刻印が無い): $file"
        $failed++
    }
    elseif ($signature.SignerCertificate.Subject -eq $signature.SignerCertificate.Issuer) {
        Write-Host "NG (自己署名証明書): $file"
        $failed++
    }
    else {
        Write-Host "OK: $file"
    }
}
if ($failed -gt 0) { exit 1 }
exit 0
