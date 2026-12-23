#include "install.h"
#include "locations.h"

using namespace Reflex;

bool Installer::IsSelected(const Install & install, const Data::PropertySet & entry)
{
	auto component = Data::GetKey32(entry, "component");
	return IsUnset(component) || Search(install.selected, component);
}

bool Installer::ActionApplies(const Install & install, const Data::PropertySet & action)
{
	auto components = Data::GetKey32Array(action, "components");
	for (auto id : components)
	{
		if (Search(install.selected, id)) return true;
	}
	return !components;
}

bool Installer::ShouldRunAction(const Install & install, const Data::PropertySet & action)
{
	return ActionApplies(install, action) && (Data::GetBool(action, "automatic") || Data::GetBool(install.actions, Data::GetKey32(action, "id")));
}

Array<WString> Installer::ScriptEnvironment(const Install & install)
{
	auto & package = install.package;
	Array<WString> env = {
		Join(L"INSTALL_PRODUCT=", Data::GetWString(package, "product")),
		Join(L"INSTALL_VENDOR=", Data::GetWString(package, "vendor")),
		Join(L"INSTALL_VERSION=", Data::GetWString(package, "version")),
		Join(L"INSTALL_APP_ID=", GetUTF8String(package, "app_id"))
	};
	for (auto & location : Data::GetPropertySetArray(package, "locations"))
	{
		auto id = Data::GetWString(location, "name");
		env.Push(Join(L"INSTALL_LOCATION_", id, L"=", ResolveLocation(install, id)));
	}
	for (auto & entry : Data::GetPropertySetArray(package, "components"))
	{
		bool selected = bool(Search(install.selected, Data::GetKey32(entry, "id")));
		env.Push(Join(L"INSTALL_COMPONENT_", Data::GetWString(entry, "name"), selected ? L"=1" : L"=0"));
	}
	return env;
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
		auto id = Data::GetKey32(entry, "id");
		if (!Data::GetBool(entry, "optional") || Data::GetBool(components, id, true)) install.selected.Push(id);
	}
	auto custom = Data::GetPropertySet(prefs, "custom");
	for (auto & action : Data::GetPropertySetArray(install.package, "custom"))
	{
		if (Data::GetBool(action, "automatic")) continue;
		auto id = Data::GetKey32(action, "id");
		Data::SetBool(install.actions, id, Data::GetBool(custom, id, Data::GetBool(action, "default")));
	}
	install.location_overrides = Data::PropertySet{};
	auto locations = Data::GetPropertySet(prefs, "locations");
	for (auto & entry : Data::GetPropertySetArray(install.package, "locations"))
	{
		if (!Data::GetBool(entry, "editable")) continue;
		auto id = Data::GetKey32(entry, "id");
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
		auto id = Data::GetKey32(entry, "id");
		Data::SetBool(components, id, bool(Search(install.selected, id)));
	}
	auto custom = Data::AcquirePropertySet(prefs, "custom");
	for (auto & action : Data::GetPropertySetArray(install.package, "custom"))
	{
		if (Data::GetBool(action, "automatic") || !ActionApplies(install, action)) continue;
		auto id = Data::GetKey32(action, "id");
		Data::SetBool(custom, id, Data::GetBool(install.actions, id));
	}
	auto locations = Data::AcquirePropertySet(prefs, "locations");
	for (auto & entry : Data::GetPropertySetArray(install.package, "locations"))
	{
		if (!Data::GetBool(entry, "editable")) continue;
		auto id = Data::GetKey32(entry, "id");
		if (auto path = Data::GetWString(install.location_overrides, id)) Data::SetWString(locations, id, path);
		else Data::UnsetWString(locations, id);
	}
}

WString Installer::ErrorMessage(UInt32 error)
{
	if (error == kInvalidData) return L"The installer data is invalid.";
	if (error == kScriptFailed) return L"A custom installation script failed.";
	return Platform::ErrorMessage(error);
}
