#include "install.h"
#include "locations.h"

using namespace Reflex;

bool Installer::IsSelected(const Install & install, const Data::PropertySet & entry)
{
	auto component = Data::GetCString(entry, "component");
	return !component || Search(install.selected, component);
}

ConstAlreadyRetained<Data::PropertySet> Installer::ShortcutTarget(const Install & install)
{
	for (auto & entry : Data::GetPropertySetArray(install.package, "files"))
	{
		if (Data::GetBool(entry, "start_menu") && IsSelected(install, entry)) return *entry;
	}
	return {};
}

WString Installer::ExpandPath(const Install & install, WString::View path)
{
	return ExpandPath(path, install.package, install.location_overrides);
}

WString Installer::ResolveLocation(const Install & install, WString::View id)
{
	return File::CorrectStrokes(ExpandPath(install, Join(L"$(", id, L")")));
}

void Installer::LoadChoices(Install & install, const Data::PropertySet & prefs)
{
	auto components = Data::GetPropertySet(prefs, "components");
	install.selected.Clear();
	for (auto & entry : Data::GetPropertySetArray(install.package, "components"))
	{
		auto id = Data::GetCString(entry, "id");
		if (!Data::GetBool(entry, "optional") || Data::GetBool(components, Key32(id), true)) install.selected.Push(id);
	}
	install.desktop = Data::GetBool(prefs, "desktop_shortcut", true);
	install.location_overrides = Data::PropertySet{};
	auto locations = Data::GetPropertySet(prefs, "locations");
	for (auto & entry : Data::GetPropertySetArray(install.package, "locations"))
	{
		if (!Data::GetBool(entry, "editable")) continue;
		auto id = Key32(GetUTF8String(entry, "id"));
		auto path = Data::GetWString(locations, id);
		if (System::IsAbsolutePath(path)) Data::SetWString(install.location_overrides, id, path);
	}
}

void Installer::SaveChoices(const Install & install, Data::PropertySet & prefs)
{
	auto components = Data::AcquirePropertySet(prefs, "components");
	for (auto & entry : Data::GetPropertySetArray(install.package, "components"))
	{
		if (!Data::GetBool(entry, "optional")) continue;
		auto id = Data::GetCString(entry, "id");
		Data::SetBool(components, Key32(id), bool(Search(install.selected, id)));
	}
	Data::SetBool(prefs, "desktop_shortcut", install.desktop);
	auto locations = Data::AcquirePropertySet(prefs, "locations");
	for (auto & entry : Data::GetPropertySetArray(install.package, "locations"))
	{
		if (!Data::GetBool(entry, "editable")) continue;
		auto id = Key32(GetUTF8String(entry, "id"));
		if (auto path = Data::GetWString(install.location_overrides, id)) Data::SetWString(locations, id, path);
		else Data::UnsetWString(locations, id);
	}
}

WString Installer::ErrorMessage(UInt32 error)
{
	if (error == kInvalidData) return L"The installer data is invalid.";
	return Platform::ErrorMessage(error);
}
