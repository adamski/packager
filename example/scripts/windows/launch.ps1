$ErrorActionPreference = 'Stop'
$app = Join-Path $env:INSTALL_LOCATION_ExampleLocation "$env:INSTALL_PRODUCT.exe"
Start-Process -FilePath $app -WorkingDirectory $env:INSTALL_LOCATION_ExampleLocation -ArgumentList '--terminate-on-assert'
