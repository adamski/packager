$ErrorActionPreference = 'Stop'
$desktop = [Environment]::GetFolderPath('CommonDesktopDirectory')
[IO.File]::Delete((Join-Path $desktop "$env:INSTALL_PRODUCT.lnk"))
