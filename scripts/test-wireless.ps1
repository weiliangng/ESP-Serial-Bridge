$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'MSVC compiler not found' }
$setup = Join-Path $vs 'VC/Auxiliary/Build/vcvars64.bat'
$out = Join-Path $repo '.pio/host-tests'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$command = 'call "{0}" >nul && cl /nologo /EHsc /std:c++17 /W4 /WX /LD /I"{1}" "{2}" /Fe"{3}"' -f $setup, (Join-Path $repo 'tests/host'), (Join-Path $repo 'tests/wireless_host.cpp'), (Join-Path $out 'wireless_host.dll')
Push-Location $out
try {
    & $env:ComSpec /d /s /c $command
    if ($LASTEXITCODE -ne 0) { throw 'Wireless host compilation failed' }
    $python = Join-Path $repo '../scv2-dashboard/.venv/Scripts/python.exe'
    & $python -c "import ctypes; assert ctypes.CDLL('./wireless_host.dll').RunWirelessHostTests()==0; print('Wireless capture/TCP/HTTP host scenarios passed')"
    if ($LASTEXITCODE -ne 0) { throw 'Wireless host tests failed' }
} finally { Pop-Location }
