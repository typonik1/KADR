param($Variant)
$ErrorActionPreference='Stop'
cd $PSScriptRoot
$env:ZIG_GLOBAL_CACHE_DIR='C:\BOTS\_build\zigcache';$env:ZIG_LOCAL_CACHE_DIR='C:\BOTS\_build\zigcache-local'
$flags=@();if($Variant -eq 'source'){$flags+='-DMODIFIED'}
& C:\BOTS\_toolchain\ziglang\zig.exe c++ -target x86_64-windows-gnu -std=c++20 -O2 -DUNICODE -D_UNICODE -DNOMINMAX -I $Variant @flags quality.cpp -o "test-$Variant.exe" -lcomdlg32 -lgdiplus -lole32 -lshell32 -luuid -lcomctl32 -ladvapi32 -lgdi32 -luser32
if($LASTEXITCODE){exit $LASTEXITCODE}
& ".\test-$Variant.exe";exit $LASTEXITCODE
