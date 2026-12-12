#pragma once

#include "../package_format.h"

namespace Installer::Windows
{
	constexpr Reflex::WString::View kUninstallRoot = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\";

	inline WString UninstallCommand(const WString & exe)
	{
		return Join(L"\"", Replace(exe, L'/', L'\\'), L"\"");
	}
}
