$ErrorActionPreference = 'Stop'
$programs = [Environment]::GetFolderPath('CommonPrograms')
$vendor = Join-Path $programs $env:INSTALL_VENDOR
$folder = Join-Path $vendor $env:INSTALL_PRODUCT
[IO.File]::Delete((Join-Path $folder "$env:INSTALL_PRODUCT.lnk"))
foreach ($dir in $folder, $vendor) {
    if ([IO.Directory]::Exists($dir) -and ![IO.Directory]::GetFileSystemEntries($dir).Length) {
        [IO.Directory]::Delete($dir)
    }
}
