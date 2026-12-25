#pragma once

#include "../install.h"

namespace Installer::Platform
{
	WString ResourceFolder();
	Int32 Run(const WString & tool, ArrayView<WString> args, WString * output = nullptr, WString * errors = nullptr, const Function<void()> & poll = {});
	Int32 RunAsUser(const WString & tool, ArrayView<WString> args, WString * output = nullptr, WString * errors = nullptr, const Function<void()> & poll = {});
	bool IsMacDestination(WString::View path);
}
