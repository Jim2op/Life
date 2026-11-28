# Loads the Visual Studio x64 developer environment (MSVC, Ninja, bundled vcpkg) into this PowerShell session.
# Usage: . .\tools\scripts\dev-shell.ps1   (note the leading dot)
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { Write-Error "Visual Studio with the C++ workload was not found."; return }
$env:PATH = "$(Split-Path $vswhere);$env:PATH"  # VsDevCmd's extension scripts call vswhere by name
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=x64 -host_arch=x64" | Out-Null
# The Vulkan SDK installer sets VULKAN_SDK machine-wide; shells opened before the install miss it.
if (-not $env:VULKAN_SDK) { $env:VULKAN_SDK = [Environment]::GetEnvironmentVariable("VULKAN_SDK", "Machine") }
Write-Host "VS developer shell ready: $vs"
