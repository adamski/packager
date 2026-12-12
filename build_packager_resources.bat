@echo off
setlocal EnableExtensions DisableDelayedExpansion
copy /y "%~dp0packager_resources.xml" "%~f1\packager_resources.xml" >nul || exit /b 1
"%~2" build-resources --path "%~f1\packager_resources.xml" --terminate-on-assert
exit /b %ERRORLEVEL%
