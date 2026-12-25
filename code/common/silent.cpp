#include "install.h"
#include "locations.h"

REFLEX_USE(Reflex);

// <setup> --silent [--components "A,B"] [--actions "C,D"] [--log file]
// Without --components the defaults are installed. Exit codes: 0 done, 3010 done and restart, 1 failed.
Reflex::Int32 Installer::InstallSilently(const Data::PropertySet & args, const Reference<Data::PropertySet> & package)
{
	Install install;
	install.package = package;
	install.silent = true;
	DetectLocations(install);
	Data::PropertySet choices;
	WString log;
	auto select = [&](Key32 arg, Key32 list, Key32 section, CString::View flag) -> bool
	{
		if (!args.QueryProperty<Data::CStringProperty>(arg)) return true;
		auto target = Data::AcquirePropertySet(choices, section);
		auto entries = Data::GetPropertySetArray(package, list);
		for (auto & entry : entries) Data::SetBool(target, Data::GetKey32(entry, "id"), false);
		for (auto name : Split(Data::GetCString(args, arg), ','))
		{
			if (!Trim(name) || Trim(name) == "none") continue;
			bool known = false;
			for (auto & entry : entries) known |= Data::GetKey32(entry, "id") == Key32(Trim(name));
			if (!known)
			{
				log.Append(Join(L"Unknown name in ", ToWString(flag), L": ", ToWString(name), L"\n"));
				return false;
			}
			Data::SetBool(target, Key32(Trim(name)), true);
		}
		return true;
	};
	UInt32 error = kInvalidData;
	if (select("components", "components", "components", "--components") && select("actions", "custom", "custom", "--actions"))
	{
		LoadChoices(install, choices);
		for (auto & location : Data::GetPropertySetArray(package, "locations"))
		{
			auto name = Data::GetWString(location, "name");
			log.Append(Join(name, L" = ", Data::GetBool(location, "missing") ? WString(L"(not found)") : ResolveLocation(install, name), L"\n"));
		}
		for (auto & entry : Data::GetPropertySetArray(package, "components"))
		{
			if (IsAvailable(install, Data::GetKey32(entry, "id")) && Search(install.selected, Data::GetKey32(entry, "id"))) log.Append(Join(L"+ ", Data::GetWString(entry, "name"), L"\n"));
		}
		log.Append(CheckLocations(install));
		WString problem;
		error = Platform::InstallFiles(install, [](Float32) {}, problem);
		log.Append(install.notes);
		if (error) log.Append(Join(L"\nInstallation failed.\n", problem, L"\n", ErrorMessage(error)));
		else log.Append(install.restart ? L"\nInstalled. Restart required." : L"\nInstalled.");
	}
	if (auto path = GetUTF8String(args, "log")) File::Save(File::CorrectStrokes(path), Data::EncodeUTF8(log));
	return error ? 1 : install.restart ? Int32(Platform::kRestartRequired) : 0;
}
