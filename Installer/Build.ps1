param([string]$OutputDirectory="..",[string]$Loader="$env:USERPROFILE\Downloads\WINHTTP.dll",[switch]$Test)
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
 if((Get-FileHash -LiteralPath $Loader).Hash -ne 'CA9F32023085608046DA0105F071DE56AAA77B7EE1782551BC370200C289C2F0'){throw 'Unexpected loader'}
 $flags=@('/nologo','/platform:x64','/optimize+','/r:System.IO.Compression.dll','/win32icon:Buffers.ico',"/resource:$Loader,loader",'/resource:..\assets\Custom-Buffers-v6.zip,dx11','/resource:..\assets\DX12-preview\Custom-Buffers-v6-DX12-preview.zip,dx12')
 $compiler="$env:windir\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
 & $compiler @flags /target:winexe /out:$OutputDirectory\Custom-Buffers-v1-Setup.exe Setup.cs Window.cs
 if($LASTEXITCODE){throw 'Build failed'}
 $file=Get-Item $OutputDirectory\Custom-Buffers-v1-Setup.exe
 "$((Get-FileHash $file.FullName).Hash.ToLower())  $($file.Name)" | Set-Content $OutputDirectory\Custom-Buffers-v1-Setup.sha256 -Encoding ascii
 if($Test){
  & $compiler @flags /target:exe /main:Checks /out:Checks.exe Setup.cs Window.cs Checks.cs
  if($LASTEXITCODE){throw 'Test build failed'}
  & .\Checks.exe
  if($LASTEXITCODE){throw 'Test failed'}
 }
} finally {Pop-Location}


