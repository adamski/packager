#include "install.h"
#include "locations.h"

using namespace Reflex;

bool Installer::IsSelected(const Install & install, const Data::PropertySet & entry)
{
	auto component = Data::GetKey32(entry, "component");
	return (IsUnset(component) || Search(install.selected, component)) && !LeftOut(install, entry);
}

bool Installer::UsesLocation(WString::View path, WString::View token, ArrayView<ConstReference<Data::PropertySet>> locations, UInt depth)
{
	if (Search(path, token)) return true;
	if (depth == locations.size) return false;
	for (auto & location : locations)
	{
		auto reference = Join(L"$(", Data::GetWString(location, "name"), L")");
		if (Search(path, reference) && UsesLocation(Data::GetWString(location, "path"), token, locations, depth + 1)) return true;
	}
	return false;
}

WString::View Installer::LeftOut(const Install & install, const Data::PropertySet & file)
{
	auto locations = Data::GetPropertySetArray(install.package, "locations");
	for (auto & location : locations)
	{
		auto message = Data::GetWString(location, "if_missing");
		if (!message || !Data::GetBool(location, "missing")) continue;
		if (UsesLocation(Data::GetWString(file, "destination"), Join(L"$(", Data::GetWString(location, "name"), L")"), locations)) return message;
	}
	return {};
}

bool Installer::IsAvailable(const Install & install, Key32 component)
{
	auto locations = Data::GetPropertySetArray(install.package, "locations");
	for (auto & location : locations)
	{
		if (!Data::GetBool(location, "missing") || Data::GetWString(location, "if_missing")) continue;
		auto token = Join(L"$(", Data::GetWString(location, "name"), L")");
		for (auto & file : Data::GetPropertySetArray(install.package, "files"))
		{
			if (Data::GetKey32(file, "component") == component && UsesLocation(Data::GetWString(file, "destination"), token, locations)) return false;
		}
	}
	return true;
}

void Installer::DetectLocations(Install & install)
{
#if defined(REFLEX_OS_LINUX)
	Platform::PrepareInstall(install);
#endif
	for (auto & location : Data::AcquirePropertySetArray(install.package, "locations")->value)
	{
		if (!Data::GetWString(location, "detect")) continue;
		WString path;
		if (!Platform::DetectLocation(install, location, path))
		{
			Data::SetBool(location, "missing", true);
			continue;
		}
		if (!path) continue;		// keep the configured path
		path = File::CorrectStrokes(path);
		if (!System::IsAbsolutePath(path) || Search(path, L"$(")) Data::SetBool(location, "missing", true);
		else
		{
			Data::SetWString(location, "path", File::RemoveTrailingStroke(ToView(path)));
		}
	}
}

Reflex::WString Installer::CheckLocations(const Install & install)
{
	WString output = install.system_warning;
	auto locations = Data::GetPropertySetArray(install.package, "locations");
	for (auto & location : locations)
	{
		if (!Data::GetWString(location, "check")) continue;
		auto token = Join(L"$(", Data::GetWString(location, "name"), L")");
		for (auto & file : Data::GetPropertySetArray(install.package, "files"))
		{
			if (!IsSelected(install, file) || !UsesLocation(Data::GetWString(file, "destination"), token, locations)) continue;
			if (auto message = Platform::CheckLocation(install, location))
			{
				if (output) output.Append(L"\n\n");
				output.Append(message);
			}
			break;
		}
	}
	return output;
}

// The elevated worker can run as another account, so it uses what was found in the user's session.
void Installer::SaveDetected(const Install & install, Data::PropertySet & choices)
{
	auto detected = Data::AcquirePropertySet(choices, "detected");
	for (auto & location : Data::GetPropertySetArray(install.package, "locations"))
	{
		if (!Data::GetWString(location, "detect")) continue;
		Data::SetWString(detected, Data::GetKey32(location, "id"), Data::GetBool(location, "missing") ? WString::View() : Data::GetWString(location, "path"));
	}
}

void Installer::LoadDetected(Install & install, const Data::PropertySet & choices)
{
	auto detected = Data::GetPropertySet(choices, "detected");
	for (auto & location : Data::AcquirePropertySetArray(install.package, "locations")->value)
	{
		if (!Data::GetWString(location, "detect")) continue;
		if (auto path = Data::GetWString(detected, Data::GetKey32(location, "id"))) Data::SetWString(location, "path", WString(path));
		else Data::SetBool(location, "missing", true);
	}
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
		bool wanted = !Data::GetBool(entry, "optional") || Data::GetBool(components, id, Data::GetBool(entry, "default", true));
		if (wanted && IsAvailable(install, id)) install.selected.Push(id);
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
