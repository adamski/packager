#include "../package_platform.h"
#include "../../common/macos/macos.h"

using namespace Reflex;
using namespace Installer::Packaging;

const CString::View Installer::Platform::kPackagePlatform = "macos";

void Installer::Platform::Pack(Data::PropertySet & manifest, const Data::PropertySet & cfg, const Data::PropertySet & platform, const Data::PropertySet & args,
	const Function<WString(CString::View)> & expand_build_path, const WString & output, System::FileHandle & out)
{
	WString vendor;
	for (auto c : Data::GetWString(manifest, "vendor"))
	{
		if (c >= L'A' && c <= L'Z') c = WChar(c - L'A' + L'a');
		if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'-') vendor.Push(c);
	}
	Require(bool(vendor), "The vendor must contribute a letter, digit or hyphen to the macOS bundle identifier");

	auto bundle_id = Join(L"com.", vendor, L".installer.", ToWString(Data::GetCString(manifest, "app_id")));
	Require(bundle_id.GetLast() != L'.' && !Search(bundle_id, L".."), "Empty component in macOS bundle identifier");
	for (auto c : bundle_id)
	{
		Require((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'-' || c == L'.',
			"Invalid character in macOS bundle identifier");
	}

	auto files = Data::GetPropertySetArray(platform, "files");
	auto theme = PackTheme(expand_build_path(Required(cfg, "theme_path")));
	auto cwd = System::GetCurrentDirectory();
	auto executable = System::GetExecutablePath();
	auto template_arg = Data::GetCString(args, "template");
	auto template_path = template_arg ? Path(cwd, template_arg) : File::ResolveIncludePath(File::SplitFilename(executable).a, L"../installer_template/installer_template.app");
	Require(File::CheckExtension(output, L"app") && !File::Exists(output), "Choose a new output .app path");
	Require(File::Exists(Join(template_path, L"/Contents/Info.plist")), "The installer template .app was not found");
	auto [output_folder, output_name] = File::SplitFilename(output);
	File::MakePath(WString(output_folder));
	auto staging = Join(output_folder, L".installer-", ToWString(System::GetProcessID()), L".app");
	Require(!File::Exists(staging), "A staging app already exists");
	try
	{
		auto run = [](const WString & tool, ArrayView<WString> arguments)
		{
			WString details;
			auto status = Platform::Run(tool, arguments, &details);
			Require(status == 0, Join("macOS packaging command failed: ", ToCString(tool), "\n", ToCString(details)));
		};
		run(L"/usr/bin/ditto", { L"--noqtn", template_path, staging });
		auto resources = Join(staging, L"/Contents/Resources/InstallerPayload/");
		Require(!File::Exists(resources), "Supply an unpackaged installer template");
		File::MakePath(resources);

		auto plist = Join(staging, L"/Contents/Info.plist");
		auto product_name = Join(Data::GetWString(manifest, "product"), L" Setup");
		WString version(Data::GetWString(manifest, "version"));
		run(L"/usr/bin/plutil", { L"-replace", L"CFBundleIdentifier", L"-string", bundle_id, plist });
		run(L"/usr/bin/plutil", { L"-replace", L"CFBundleName", L"-string", product_name, plist });
		run(L"/usr/bin/plutil", { L"-replace", L"CFBundleShortVersionString", L"-string", version, plist });
		run(L"/usr/bin/plutil", { L"-replace", L"CFBundleVersion", L"-string", version, plist });
		if (auto icon = Data::GetCString(platform, "icon"))
		{
			auto icon_path = expand_build_path(icon);
			Require(File::CheckExtension(icon_path, L"icns"), "macos.icon must point to an .icns file");
			auto bytes = ReadFileBytes(icon_path);
			Require(bytes.GetSize() > 8 && bytes[0] == 'i' && bytes[1] == 'c' && bytes[2] == 'n' && bytes[3] == 's',
				Join("Invalid macOS icon: ", ToCString(icon_path)));
			const WString icon_name(L"InstallerIcon.icns");
			Require(File::Save(Join(staging, L"/Contents/Resources/", icon_name), bytes), "Cannot write the macOS installer icon");
			if (Platform::Run(L"/usr/bin/plutil", { L"-extract", L"CFBundleIconName", L"xml1", L"-o", L"-", plist }) == 0)
				run(L"/usr/bin/plutil", { L"-remove", L"CFBundleIconName", plist });
			run(L"/usr/bin/plutil", { L"-replace", L"CFBundleIconFile", L"-string", icon_name, plist });
		}

		auto payload = Data::AcquirePropertySetArray(manifest, "files");
		UInt resource = kFirstPayload;
		for (auto & file : files)
		{
			auto component = Data::GetKey32(file, "component");
			Require(!Data::GetBool(file, "newer_only"), "newer_only is only implemented for Windows");
			auto source = expand_build_path(Required(file, "src"));
			File::RemoveTrailingStroke(source);
			auto name = File::SplitFilename(source).b;
			auto destination = ConfigPath(Required(file, "dest"));
			Require(Platform::IsMacDestination(ExpandPath(destination, manifest)) && IsPathComponent(name), Join("Invalid Mac destination or source name: ", ToCString(destination)));
			Require(File::Exists(source), Join("Missing macOS payload: ", ToCString(source)));
			const bool directory = File::IsDirectory(source);
			const bool replace = Data::GetBool(file, "replace", !Data::GetBool(file, "merge", true));
			const bool merge = directory && !replace;
			Require(!merge || !File::GetExtension(name), Join("macOS folders with a filename extension require replace: true: ", ToCString(source)));
			Require(resource <= 65535, "There are too many payload resources");
			auto archive = Join(resources, ToWString(resource), L".zip");
			Array<WString> options = { L"-c", L"-k", L"--sequesterRsrc", L"--noqtn", L"--noacl" };
			if (directory) options.Push(L"--keepParent");
			options.Push(source);
			options.Push(archive);
			run(L"/usr/bin/ditto", options);
			auto entry = Data::AddPropertySet(payload);
			Data::SetWString(entry, "destination", destination);
			Data::SetWString(entry, "relative_path", name);
			Data::SetKey32(entry, "component", component);
			Data::SetBool(entry, "merge", merge);
			Data::SetUInt32(entry, "resource", resource++);
		}
		auto license = ReadFileBytes(expand_build_path(Required(cfg, "license")));
		Require(license.GetSize() && File::Save(Join(resources, ToWString(kLicense)), license), "Cannot write the license");
		Require(File::Save(Join(resources, ToWString(kTheme)), theme), "Cannot write the theme");
		Require(File::Save(Join(resources, ToWString(kPackageManifest)), Data::EncodePropertySet(Data::kPropertySetFormat, manifest)), "Cannot write the manifest");
		Require(File::Rename(staging, output), Join("Cannot publish ", ToCString(output)));
		File::WriteLine(out, Join(L"Created ", output, L" with ", ToWString(payload->value.GetSize()), L" payload archives"));
	}
	catch (...)
	{
		Platform::Run(L"/bin/rm", { L"-rf", staging });
		throw;
	}
}
