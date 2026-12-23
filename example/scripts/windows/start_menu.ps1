$ErrorActionPreference = 'Stop'
$programs = [Environment]::GetFolderPath('CommonPrograms')
$folder = Join-Path $programs "$env:INSTALL_VENDOR\$env:INSTALL_PRODUCT"
[IO.Directory]::CreateDirectory($folder) | Out-Null
$link = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $folder "$env:INSTALL_PRODUCT.lnk"))
$link.TargetPath = Join-Path $env:INSTALL_LOCATION_ExampleLocation "$env:INSTALL_PRODUCT.exe"
$link.WorkingDirectory = $env:INSTALL_LOCATION_ExampleLocation
$link.Save()
