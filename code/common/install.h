#pragma once

#include "package_format.h"

namespace Installer
{
	constexpr UInt32 kInvalidData = 0xffffffff;

	struct Install
	{
		Reference<Data::PropertySet> package;
		Data::PropertySet location_overrides;
		Array<CString> selected;
		bool desktop = true;
		UInt next_file = 0;
		Array<WString> installed;
	};

	Data::Archive::View Resource(UInt16 id);
	bool IsSelected(const Install & install, const Data::PropertySet & entry);
	ConstAlreadyRetained<Data::PropertySet> ShortcutTarget(const Install & install);
	WString ExpandPath(const Install & install, WString::View path);
	WString ResolveLocation(const Install & install, WString::View id);
	void LoadChoices(Install & install, const Data::PropertySet & prefs);
	void SaveChoices(const Install & install, Data::PropertySet & prefs);
	WString ErrorMessage(UInt32 error);

	namespace Platform
	{
		bool CanRetryInstall(UInt32 error);
		UInt32 InstallFiles(Install & install, Function<void(Float32)> progress, WString & problem);
		WString ErrorMessage(UInt32 error);
	}
}
