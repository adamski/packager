#pragma once

#include "reflex/file.h"

namespace Installer
{
	using namespace Reflex;

	inline WString GetUTF8String(const Data::PropertySet & properties, Key32 key)
	{
		return Data::DecodeUTF8(Data::Pack(Data::GetCString(properties, key)));
	}

	constexpr Reflex::UInt16 kPackageManifest = 301;
	constexpr Reflex::UInt16 kLicense = 302;
	constexpr Reflex::UInt16 kUninstaller = 303;
	constexpr Reflex::UInt16 kTheme = 304;
	constexpr Reflex::UInt16 kFirstPayload = 1000;
	constexpr Reflex::Int32 kFormatVersion = 2;
	constexpr Reflex::UInt32 kMaxPayloadFileSize = 1024 * 1024 * 1024;
	constexpr WString::View kStylesheetPath = L":res:Installer/styles.glx";
}
