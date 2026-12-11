# Downloads what the Windows build needs besides Visual Studio, cargo, LLVM and 7-Zip, each checked against its SHA-256,
# and prints the environment build-release.cmd reads (into $env:GITHUB_ENV and $env:GITHUB_PATH when a workflow runs it):
#
#   powershell -File packaging\windows\fetch-deps.ps1 [-Dest C:\deps]

param([string]$Dest = "C:\deps")
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

$qtRepo = "https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/qt6_6121_msvc2022_64"
$qtBuild = "6.12.1-0-202611180427"
$qtSuffix = "-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z"

# Qt's modules: the package each comes in, and the archive's SHA-256.
$qt = @(
    @("qtbase",         "qt.qt6.6121.win64_msvc2022_64",                      "7e96dac9569f350c4e328be9f4a53ed18175ebfeec3e997cdd16832582ceb71e"),
    @("qtsvg",          "qt.qt6.6121.win64_msvc2022_64",                      "a45551f4e5876ad1b2cd8d969967f78f5040f3c31cf9991892a3da130b8ee739"),
    @("qttools",        "qt.qt6.6121.win64_msvc2022_64",                      "38870d9905d612d6801d2b2e0d2a1e48dc84a641f0674ee7106df3a80f820215"),
    @("qttranslations", "qt.qt6.6121.win64_msvc2022_64",                      "716a4c98a0a9db9f1ef043be44eac7a711e165f19e7b882625ba311617298a3e"),
    @("qtmultimedia",   "qt.qt6.6121.addons.qtmultimedia.win64_msvc2022_64",   "f70caa38a0d3eb7203e361965eb52dba287710f653c18bb71e7f767cf9705b05"),
    @("qtimageformats", "qt.qt6.6121.addons.qtimageformats.win64_msvc2022_64", "5f757033000aba6f7e60b0886333c2baf8fd81b94be0f4d7bd48e4732b094612")
)
$sodium = @("https://download.libsodium.org/libsodium/releases/libsodium-1.0.22-msvc.zip",
            "3e03a726fac4bc09cb61d8f29d658ef7a5eca0811de59082130414f7ca2e4279")
$protoc = @("https://github.com/protocolbuffers/protobuf/releases/download/v37.0/protoc-37.0-win64.zip",
            "52c6d9c7e3172f1b4fdd4fe4701f6f743acd95a0cb8cbc8d780cf540ce98ec54")
$nsis = @("https://downloads.sourceforge.net/project/nsis/NSIS%203/3.13/nsis-3.13.zip",
          "ba63dffc4410ee89193e1cb5a41989991bd77c61068da17e3156d136b7b0b3d8")

# One download, refused unless its SHA-256 is the expected one. A browser's user agent would get SourceForge's download page.
function Get-Checked([string]$url, [string]$sha256, [string]$file) {
    Invoke-WebRequest -Uri $url -OutFile $file -UseBasicParsing -UserAgent "Wget"
    $actual = (Get-FileHash -Algorithm SHA256 $file).Hash.ToLower()
    if ($actual -ne $sha256) { throw "$url has SHA-256 $actual, expected $sha256" }
}

$sevenZip = Join-Path $env:ProgramFiles "7-Zip\7z.exe"
New-Item -ItemType Directory -Force -Path $Dest | Out-Null
$archives = Join-Path $Dest "archives"
New-Item -ItemType Directory -Force -Path $archives | Out-Null

foreach ($module in $qt) {
    $name = "$qtBuild$($module[0])$qtSuffix"
    $file = Join-Path $archives $name
    Get-Checked "$qtRepo/$($module[1])/$name" $module[2] $file
    & $sevenZip x -y -bso0 "-o$Dest\Qt" $file
    if ($LASTEXITCODE -ne 0) { throw "7-Zip could not unpack $name" }
}

$file = Join-Path $archives "libsodium.zip"
Get-Checked $sodium[0] $sodium[1] $file
Expand-Archive -Force -Path $file -DestinationPath $Dest

$file = Join-Path $archives "protoc.zip"
Get-Checked $protoc[0] $protoc[1] $file
Expand-Archive -Force -Path $file -DestinationPath (Join-Path $Dest "protoc")

$file = Join-Path $archives "nsis.zip"
Get-Checked $nsis[0] $nsis[1] $file
Expand-Archive -Force -Path $file -DestinationPath $Dest

Remove-Item -Recurse -Force $archives

$env_lines = @(
    "CMAKE_PREFIX_PATH=$Dest\Qt",
    "SODIUM_ROOT_DIR=$Dest\libsodium",
    "PROTOC=$Dest\protoc\bin\protoc.exe"
)
# CPack finds makensis on the PATH.
$nsisDir = "$Dest\nsis-3.13"
if ($env:GITHUB_ENV) {
    $env_lines | Add-Content -Path $env:GITHUB_ENV
    $nsisDir | Add-Content -Path $env:GITHUB_PATH
} else {
    $env_lines
    "PATH=$nsisDir;%PATH%"
}
