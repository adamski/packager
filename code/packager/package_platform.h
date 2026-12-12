#pragma once

#include "../common/locations.h"

namespace Installer::Packaging
{
	void Require(bool condition, CString::View message);
	CString::View Required(const Data::PropertySet & cfg, CString::View key);
	WString Path(WString::View base, CString::View value);
	WString ConfigPath(CString::View value);
	Data::Archive ReadFileBytes(const WString & filename);
	Data::Archive PackTheme(const WString & folder);
	void MakeManifest(Data::PropertySet & manifest, const Data::PropertySet & cfg, const Data::PropertySet & platform);
}

namespace Installer::Platform
{
	extern const CString::View kPackagePlatform;
	void Pack(Data::PropertySet & manifest, const Data::PropertySet & cfg, const Data::PropertySet & platform, const Data::PropertySet & args,
		const Function<WString(CString::View)> & expand_build_path, const WString & output, System::FileHandle & out);
}
