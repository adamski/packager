#pragma once

#include "../install.h"

namespace Installer::Platform
{
	// Starts the app as Authorize, in installer/macos/authorize.mm.
	constexpr WString::View kAuthorize = L"--authorize";
	constexpr Int32 kAuthorizeCancelled = 2;
	Int32 Authorize(ArrayView<CString::View> args);

	WString ResourceFolder();
	Int32 Run(const WString & tool, ArrayView<WString> args, WString * output = nullptr, WString * errors = nullptr, const Function<void()> & poll = {});
	Int32 RunAsUser(const WString & tool, ArrayView<WString> args, WString * output = nullptr, WString * errors = nullptr, const Function<void()> & poll = {});
	bool IsMacDestination(WString::View path);
}
