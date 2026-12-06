param([switch]$Draft, [switch]$Publish)
if ($Publish) { $Draft = $true }
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

function Run($program, [string[]]$arguments) {
    & $program @arguments
    if ($LASTEXITCODE -ne 0) { throw "$program exited with code $LASTEXITCODE." }
}

$repo = 'mandala-dev/RevPad'
$productVersion = (Get-Content version.txt -TotalCount 1).Trim()
if ($productVersion -notmatch '^(\d+\.\d+)\.0\.0$') { throw 'Unexpected release version in version.txt.' }
$version = $Matches[1]
$tag = "v$version"
$output = "bin\releases\$version"
$work = 'obj\release-packaging'
if ($Draft) {
    $changelog = Get-Content CHANGELOG.md -Raw -Encoding UTF8
    $heading = [regex]::Escape($tag)
    $entries = [regex]::Matches($changelog, "(?ms)^## $heading[ \t]*\r?\n(.*?)(?=^## |\z)")
    if ($entries.Count -ne 1 -or !$entries[0].Groups[1].Value.Trim()) {
        throw "Expected one nonempty '## $tag' section in CHANGELOG.md."
    }
    $notesFile = Join-Path $work 'release-notes.md'
    $changes = Run git @('status', '--porcelain')
    if ($changes) { throw 'Commit the release sources before creating a GitHub draft. Use --package-only to build locally.' }
    $commit = Run git @('rev-parse', 'HEAD')
    $remote = Run git @('ls-remote', "https://github.com/$repo.git", 'refs/heads/main', "refs/tags/$tag", "refs/tags/$tag^{}")
    if (($remote -split "\s+") -notcontains $commit) { throw 'Push the release commit to main or its release tag first.' }
    $tagRefs = @($remote | Where-Object { $_ -match 'refs/tags/' })
    if ($tagRefs -and (($tagRefs -split "\s+") -notcontains $commit)) { throw "$tag already points to another commit." }
    Run gh @('auth','status','--hostname','github.com','--active')
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = Run $vswhere @('-latest','-products','*','-requires','Microsoft.Component.MSBuild','-find','MSBuild\Current\Bin\MSBuild.exe') | Select-Object -First 1
if (!$msbuild) { throw 'Install Visual Studio 2022 with the x86, x64 and ARM64 C++ tools and Windows SDK.' }
New-Item -ItemType Directory -Force -Path $work,$output | Out-Null
$wix = "$work\wix-3.14.1"
if (!(Test-Path "$wix\tools\light.exe")) {
    $archive = "$work\wix-3.14.1.zip"
    Invoke-WebRequest -UseBasicParsing 'https://api.nuget.org/v3-flatcontainer/wix/3.14.1/wix.3.14.1.nupkg' -OutFile $archive
    if ((Get-FileHash $archive).Hash -ne '15D50463C73DCE31FBEA5440AC33AF47E92D54D4188166D207E9E39577B8FE0F') { throw 'WiX package checksum mismatch.' }
    Expand-Archive -LiteralPath $archive -DestinationPath $wix -Force
}
$assets = @()
$installer = New-Object -ComObject WindowsInstaller.Installer
$platforms = [ordered]@{ x64 = @('x64','Release64'); x86 = @('Win32','Release'); arm64 = @('ARM64','ReleaseARM64') }
foreach ($arch in $platforms.Keys) {
    $platform, $configuration = $platforms[$arch]
    Run $msbuild @('RevPad.sln','/t:RevPad','/m:3','/v:minimal','/p:Configuration=Release',"/p:Platform=$platform")
    $exe = Get-Item "bin\$configuration\bin\RevPad.exe"
    if ($exe.VersionInfo.ProductVersion -ne $productVersion) { throw "Unexpected product version in $exe." }

    $stage = "$work\$arch"
    New-Item -ItemType Directory -Force -Path $stage | Out-Null
    Copy-Item $exe.FullName "$stage\RevPad.exe" -Force
    Copy-Item "$($exe.DirectoryName)\RevPadReview.exe" $stage -Force
    Copy-Item "$($exe.DirectoryName)\cppcheck" $stage -Recurse -Force
    Copy-Item LICENSE "$stage\LICENSE" -Force
    $zip = "$output\RevPad-$version-$arch-portable.zip"
    Compress-Archive -Path "$stage\RevPad.exe","$stage\LICENSE","$stage\RevPadReview.exe","$stage\cppcheck" -DestinationPath $zip -Force
    $msi = "$output\RevPad-$version-$arch.msi"
    Run "$wix\tools\candle.exe" @('-nologo','-arch',$arch,"-dEditorVersion=$version.0","-dEditor=$($exe.FullName)","-dEditorDir=$($exe.DirectoryName)",'-out',"$stage\RevPad.wixobj",'src\Setup\RevPad.wxs')
    Run "$wix\tools\light.exe" @('-nologo','-out',$msi,'-pdbout',"$stage\RevPad.wixpdb","$stage\RevPad.wixobj")
    $summary = $installer.SummaryInformation((Get-Item $msi).FullName, 0)
    $msiPlatform = ($summary.Property(7) -split ';')[0]
    $expectedPlatform = if ($arch -eq 'x86') { 'Intel' } else { $arch }
    if ($msiPlatform -ne $expectedPlatform) { throw "Unexpected installer platform $msiPlatform in $msi." }
    $database = $installer.OpenDatabase((Get-Item $msi).FullName, 0)
    $query = $database.OpenView('SELECT `Value` FROM `Property` WHERE `Property`=''ProductVersion''')
    $query.Execute()
    if ($query.Fetch().StringData(1) -ne "$version.0") { throw "Unexpected MSI version in $msi." }
    $query.Close()
    $unpacked = Join-Path $work "verify-$arch"
    Expand-Archive -LiteralPath $zip -DestinationPath $unpacked -Force
    foreach ($file in 'RevPad.exe','RevPadReview.exe','cppcheck\cppcheck.exe','cppcheck\cfg\std.cfg') {
        if ((Get-FileHash "$unpacked\$file").Hash -ne (Get-FileHash "$stage\$file").Hash) {
            throw "Incorrect $file in $zip."
        }
    }
    if ($arch -ne 'arm64') {
        $engineVersion = Run "$unpacked\cppcheck\cppcheck.exe" @('--version')
        if ($engineVersion -notmatch 'Cppcheck 2\.22') { throw "Unexpected packaged engine: $engineVersion" }
    }
    $assets += $zip,$msi
}
$clangdZip = & "$PSScriptRoot\ClangdPackage.ps1" -Destination $output
$assets += $clangdZip
$assets += & "$PSScriptRoot\WindowsSetup.ps1" -Archive $clangdZip -EditorMsi "$output\RevPad-$version-x64.msi" -ReleaseTag $tag -WixTools "$wix\tools"
Copy-Item version.txt "$output\version.txt" -Force
$assets += "$output\version.txt"
Write-Host "Packages are in $output."
if ($Draft) {
    $releases = Run gh @('release','list','--repo',$repo,'--json','tagName,isDraft') | ConvertFrom-Json
    $changeset = $entries[0].Groups[1].Value.Trim()
    [IO.File]::WriteAllText((Join-Path $PWD $notesFile), "<details>`n<summary>Changeset</summary>`n`n$changeset`n`n</details>")
    $existing = $releases | Where-Object tagName -eq $tag
    if ($existing) {
        $details = Run gh @('release','view',$tag,'--repo',$repo,'--json','isDraft,targetCommitish') | ConvertFrom-Json
        if (!$details.isDraft -and $Publish -and $tagRefs -and (($tagRefs -split "\s+") -contains $commit)) {
            # Publication succeeded on a previous run. Resume asset verification and cleanup.
        } elseif (!$details.isDraft -or $details.targetCommitish -ne $commit) {
            throw "A release already exists for $tag. Only a draft for this exact commit can be resumed."
        } else {
            Run gh @('release','edit',$tag,'--repo',$repo,'--notes-file',$notesFile)
            Run gh (@('release','upload',$tag,'--repo',$repo,'--clobber') + $assets)
        }
    } else {
        Run gh (@('release','create',$tag,'--repo',$repo,'--target',$commit,'--title',"RevPad $version",'--draft','--notes-file',$notesFile) + $assets)
    }
}

if ($Publish) {
    if (!$existing -or $existing.isDraft) {
        Run gh @('release','edit',$tag,'--repo',$repo,'--draft=false','--latest')
    }
    $latest = Run gh @('api',"repos/$repo/releases/latest") | ConvertFrom-Json
    if ($latest.tag_name -ne $tag) { throw "Expected $tag to be the latest published release." }
    foreach ($asset in $assets) {
        $published = $latest.assets | Where-Object name -eq (Split-Path $asset -Leaf)
        $expected = 'sha256:' + (Get-FileHash -LiteralPath $asset -Algorithm SHA256).Hash.ToLowerInvariant()
        # A resumed publication has newly rebuilt MSIs with new package IDs.
        # Compare local bytes only for assets uploaded by this invocation.
        $uploadedNow = !$existing -or $existing.isDraft
        if (!$published -or $published.state -ne 'uploaded' -or $published.size -le 0 -or
            $published.digest -notmatch '^sha256:[0-9a-f]{64}$' -or ($uploadedNow -and $published.digest -ne $expected)) {
            throw "Published asset failed verification: $asset."
        }
    }
    foreach ($release in $releases) {
        if (!$release.isDraft -and $release.tagName -match '^v(\d+\.\d+(?:\.\d+){0,2})$' -and [version]$Matches[1] -lt [version]$tag.Substring(1)) {
            Run gh @('release','delete',$release.tagName,'--repo',$repo,'--yes')
        }
    }
}
