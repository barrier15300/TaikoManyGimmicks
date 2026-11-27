# 古い版 (DxLib・vcxproj) を Legacy/ に移し、リファクタリング版 (refactored/) をプロジェクトの直下に移す。
#
#   使い方 (プロジェクトの直下で):
#     pwsh tools/MigrateLegacy.ps1 -DryRun   … 何をするかを表示するだけ (何も変えない)
#     pwsh tools/MigrateLegacy.ps1           … 移す
#   共有フォルダーで動かすときは、CLAUDE.md の Mutex の手順 (_WORKING ファイル) を守ること。
#   git のリポジトリなら、追跡しているファイルは git mv で移す (履歴が追える)。コミットはしない。
#
#   移した後:
#     古い版:   Legacy/TaikoManyGimmicks.vcxproj (ソースは Legacy/src、NuGet は Legacy/packages)。出力は Legacy/<構成>/TaikoManyGimmicks_Legacy.exe
#               (TaikoManyGimmicks.slnx は Legacy/TaikoManyGimmicks.vcxproj を開く)
#     新しい版: 直下の CMakeLists.txt・CMakePresets.json・src・third_party・manifest・cmake・dist・説明書 (….md)。出力は今までどおり x64/<構成>/ で、
#               exe の名前は TaikoManyGimmicks.exe になる (_Refactored を付けない。CMakeLists.txt が直下にあるかで決める)
#               (Visual Studio は「フォルダーを開く」でプロジェクトの直下を開く。ビルドの作業場所は out/)
#     refactored/README.md は直下の REFACTORED.md になる (-DesignDocName で変えられる)。
#     Resource.rc・resource.h・TaikoManyGimmicks.ico・math_expr_jit_cpp・Skins は直下のまま (両方が使う。古い版は Skins の skinconfig.ini、新しい版は skinconfig.json)。
#   最後に、説明文などに残っている "refactored/" の書き方の一覧を出す (手で直す)。
param(
	[switch]$DryRun,
	[string]$Root = (Split-Path -Parent $PSScriptRoot),
	[string]$DesignDocName = "REFACTORED.md",
	[switch]$RemoveOldBuild   # refactored/out (CMake の作業場所。消してもビルドし直せば戻る) も消す
)
$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path $Root).Path
$useGit = Test-Path (Join-Path $Root ".git")

function Say([string]$text) { Write-Host $text }

# ---- 始める前に確かめる ----
$problems = @()
if (-not (Test-Path (Join-Path $Root "refactored\CMakeLists.txt"))) { $problems += "refactored/CMakeLists.txt がありません (もう移した?)" }
if (Test-Path (Join-Path $Root "Legacy")) { $problems += "Legacy/ がもうあります" }
if (-not (Test-Path (Join-Path $Root "TaikoManyGimmicks.vcxproj"))) { $problems += "TaikoManyGimmicks.vcxproj がありません" }
foreach ($name in @("src", "third_party", "manifest", "cmake", "dist", "CMakeLists.txt", "CMakePresets.json", "TMG_FORMAT.md", "EDITOR.md", "SKIN_SCRIPT.md", $DesignDocName)) {
	# (src は古い版を先に移すので、直下にあってよい)
	if ($name -ne "src" -and (Test-Path (Join-Path $Root $name))) { $problems += "直下に $name がもうあります (refactored/$name と重なる)" }
}
$working = Get-ChildItem $Root -Filter "*_WORKING" -File -ErrorAction SilentlyContinue
if ($problems.Count -gt 0) {
	$problems | ForEach-Object { Write-Host "中止: $_" -ForegroundColor Red }
	exit 1
}
if ($working) { Say ("注意: Mutex ファイルがあります: " + (($working | ForEach-Object Name) -join ", ") + " (自分のものか確かめてください)") }

# ---- 移す (git で追跡していれば git mv、ほかは Move-Item) ----
function Move-Entry([string]$from, [string]$to) {
	$src = Join-Path $Root $from
	$dst = Join-Path $Root $to
	if (-not (Test-Path $src)) { Say "  (無いので飛ばす) $from"; return }
	Say "  移す: $from -> $to"
	if ($DryRun) { return }
	$parent = Split-Path -Parent $dst
	if (-not (Test-Path $parent)) { New-Item -ItemType Directory -Force $parent | Out-Null }
	if ($useGit) {
		# 追跡しているものだけ git mv。追跡していないもの (packages など) と、混ざっているフォルダーは残りを Move-Item で
		$gitFrom = $from.Replace('\', '/'); $gitTo = $to.Replace('\', '/')
		$tracked = git -C $Root ls-files -- $gitFrom
		if ($tracked) {
			git -C $Root mv -k -- $gitFrom $gitTo
			# (失敗したら、そこで止める: 続けると、git の記録と違う場所にファイルを動かしてしまう。
			#  ほかのプログラム (Visual Studio など) が中のファイルを開いていると、名前を変えられずに失敗する)
			if ($LASTEXITCODE -ne 0) { throw "git mv $gitFrom $gitTo に失敗しました (ここまでに移したものは、そのままです)" }
			if (Test-Path $src) {
				# 残ったもの (追跡していないファイル) を、1 つずつ同じ場所へ移してから、空になったフォルダーを消す
				# (フォルダーごと Move-Item すると、行き先にもうあるフォルダーとまとめられない)
				Get-ChildItem $src -Recurse -File -Force | ForEach-Object {
					$target = Join-Path $dst $_.FullName.Substring($src.Length + 1)
					$folder = Split-Path -Parent $target
					if (-not (Test-Path $folder)) { New-Item -ItemType Directory -Force $folder | Out-Null }
					Move-Item -LiteralPath $_.FullName $target
				}
				Remove-Item $src -Force -Recurse
			}
			return
		}
	}
	Move-Item $src $dst
}

# 書き換え (UTF-8。BOM があれば残す)
function Edit-Text([string]$path, [scriptblock]$change) {
	$full = Join-Path $Root $path
	if ($DryRun) { Say "  書き換え: $path"; return }
	if (-not (Test-Path $full)) { Say "  (無いので飛ばす) $path"; return }
	$bytes = [System.IO.File]::ReadAllBytes($full)
	$bom = $bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF
	$text = [System.Text.Encoding]::UTF8.GetString($bytes, ($bom ? 3 : 0), $bytes.Length - ($bom ? 3 : 0))
	$new = & $change $text
	if ($new -ne $text) {
		Say "  書き換え: $path"
		[System.IO.File]::WriteAllText($full, $new, (New-Object System.Text.UTF8Encoding($bom)))
	}
}

# vcxproj・filters の Include="…" を Legacy/ から見た場所にする
#   src\… と packages.config は Legacy/ に移るのでそのまま。refactored\X は ..\X (README.md は ..\<DesignDocName>)。ほかの直下のファイルは ..\X
#   (<Filter Include="ソース ファイル"> のようなフィルターの名前は変えない)
function Fix-Includes([string]$text) {
	return [regex]::Replace($text, '<(None|Text|ClInclude|ClCompile|ResourceCompile|Image) Include="([^"]+)"', {
		param($m)
		$kind = $m.Groups[1].Value
		$path = $m.Groups[2].Value
		if ($path -match '^(src\\|packages\\|packages\.config$|\$\(|\.\.\\)') { return $m.Value }
		if ($path -eq 'refactored\README.md') { return "<$kind Include=`"..\$DesignDocName`"" }
		if ($path -like 'refactored\*') { return "<$kind Include=`"..\" + $path.Substring('refactored\'.Length) + '"' }
		return "<$kind Include=`"..\" + $path + '"'
	})
}

Say "== 古い版を Legacy/ へ"
Move-Entry "src" "Legacy\src"
foreach ($name in @("TaikoManyGimmicks.vcxproj", "TaikoManyGimmicks.vcxproj.filters", "TaikoManyGimmicks.vcxproj.user", "packages.config", "packages")) {
	Move-Entry $name "Legacy\$name"
}
Edit-Text "Legacy\TaikoManyGimmicks.vcxproj" {
	param($t)
	$t = Fix-Includes $t
	# 出力先: Legacy/<構成>/ (中間ファイルは Legacy/obj/<プラットフォーム>/<構成>/)。
	# resource.h は直下に残る (新しい版も使う) ので、直下をインクルードの場所に足す
	if ($t -notmatch '<OutDir>') {
		$t = $t.Replace('<PropertyGroup Label="UserMacros" />', "<PropertyGroup Label=`"UserMacros`" />`r`n  <PropertyGroup>`r`n    <OutDir>`$(ProjectDir)`$(Configuration)\</OutDir>`r`n    <IntDir>`$(ProjectDir)obj\`$(Platform)\`$(Configuration)\</IntDir>`r`n    <IncludePath>`$(ProjectDir)..;`$(IncludePath)</IncludePath>`r`n    <TargetName>`$(ProjectName)_Legacy</TargetName>`r`n  </PropertyGroup>")
	}
	return $t
}
Edit-Text "Legacy\TaikoManyGimmicks.vcxproj.filters" { param($t) Fix-Includes $t }
Edit-Text "TaikoManyGimmicks.slnx" { param($t) $t.Replace('Path="TaikoManyGimmicks.vcxproj"', 'Path="Legacy/TaikoManyGimmicks.vcxproj"') }

Say "== リファクタリング版を直下へ"
$newNames = @("src", "third_party", "manifest", "cmake", "dist", "CMakeLists.txt", "CMakePresets.json", "TMG_FORMAT.md", "EDITOR.md", "SKIN_SCRIPT.md")
foreach ($name in $newNames) {
	Move-Entry "refactored\$name" $name
}
Move-Entry "refactored\README.md" $DesignDocName
# (上に無いもの (docs.zip など) も直下へ。ビルドの作業場所 (out・obj・.vs) は残す。直下に同じ名前があれば移さずに知らせる)
Get-ChildItem (Join-Path $Root "refactored") -Force -ErrorAction SilentlyContinue |
	Where-Object { $_.Name -notin ($newNames + @("README.md", "out", "obj", ".vs")) } |
	ForEach-Object {
		if (Test-Path (Join-Path $Root $_.Name)) { Write-Host "  移さない (直下に同じ名前がある): refactored/$($_.Name)" -ForegroundColor Yellow }
		else { Move-Entry ("refactored\" + $_.Name) $_.Name }
	}
$oldBuild = Join-Path $Root "refactored\out"
if (Test-Path $oldBuild) {
	if ($RemoveOldBuild) {
		Say "  消す: refactored/out (CMake の作業場所)"
		if (-not $DryRun) { Remove-Item $oldBuild -Recurse -Force }
	}
	else { Say "  残す: refactored/out (CMake の作業場所。-RemoveOldBuild で消す。新しい作業場所は out/)" }
}
if (-not $DryRun -and (Test-Path (Join-Path $Root "refactored")) -and -not (Get-ChildItem (Join-Path $Root "refactored") -Force)) {
	Remove-Item (Join-Path $Root "refactored") -Force
}

Say "== .gitignore"
Edit-Text ".gitignore" {
	param($t)
	if ($t -match 'Legacy/obj/') { return $t }
	return $t.TrimEnd() + "`r`n`r`n# 古い版 (Legacy/TaikoManyGimmicks.vcxproj) の出力と中間ファイル`r`nLegacy/Debug/`r`nLegacy/Release/`r`nLegacy/obj/`r`n"
}

# ---- 手で直すもの: "refactored/" が残っている説明文など ----
Say "== 'refactored' が残っている場所 (説明文など。手で直す)"
if ($DryRun) { Say "  (-DryRun では移していないので、移した後に出ます)" }
else {
	# (変更履歴・過去の記録 (CHANGES.md・bug.md・docs/) は、そのときの場所の記録なので除く)
	$skip = '\\(\.git|\.vs|out|x64|docs|Legacy\\(Debug|Release|obj|packages)|refactored\\out)\\'
	Get-ChildItem $Root -Recurse -File -Include *.md, *.txt, *.cmake, CMakeLists.txt, *.json, *.ps1, *.sh, *.cmd, *.cpp, *.h, *.slnx, *.vcxproj*, .gitignore -ErrorAction SilentlyContinue |
		Where-Object { $_.FullName -notmatch $skip -and $_.Name -notin @("MigrateLegacy.ps1", "CHANGES.md", "bug.md", "TODO.md") -and $_.Name -notmatch '^(ninja_cmds|build_)' } |
		# (exe の名前は TaikoManyGimmicks.exe になるので、説明文の古い名前も出す。CMake のターゲットも TaikoManyGimmicks)
		Select-String -Pattern 'refactored[/\\]|TaikoManyGimmicks_Refactored(\.exe|\(\.exe\))' -SimpleMatch:$false |
		ForEach-Object { $line = $_.Line.Trim(); if ($line.Length -gt 140) { $line = $line.Substring(0, 140) + "…" }; "  {0}:{1}: {2}" -f $_.Path.Substring($Root.Length + 1), $_.LineNumber, $line } |
		Select-Object -First 200
}
Say ($DryRun ? "(-DryRun: 何も変えていません)" : "終わりました。コミットはしていません")
