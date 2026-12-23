$ErrorActionPreference = 'Stop'
$desktop = [Environment]::GetFolderPath('CommonDesktopDirectory')
$link = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $desktop "$env:INSTALL_PRODUCT.lnk"))
$link.TargetPath = Join-Path $env:INSTALL_LOCATION_ExampleLocation "$env:INSTALL_PRODUCT.exe"
$link.WorkingDirectory = $env:INSTALL_LOCATION_ExampleLocation
$link.Save()
