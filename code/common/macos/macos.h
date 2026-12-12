#pragma once

#include "../install.h"

namespace Installer::Platform
{
	WString ResourceFolder();
	Int32 Run(const WString & tool, ArrayView<WString> args, WString * details = nullptr, const Function<void(UInt)> & progress = {});
	bool IsMacDestination(WString::View path);
}
