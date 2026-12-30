#include "../package_platform.h"
#include "../../common/macos/macos.h"

using namespace Reflex;
using namespace Installer::Packaging;

static void RunTool(const WString & tool, ArrayView<WString> arguments)
{
	WString details;
	auto status = Installer::Platform::Run(tool, arguments, nullptr, &details);
	Require(status == 0, Join("macOS packaging command failed: ", ToCString(tool), "\n", ToCString(details)));
}

// Every file and link inside a folder, for the receipt. A bundle inside it counts as one item.
static void ListContents(Array<WString> & output, const WString & folder, WString::View relative)
{
	auto [folders, files] = File::List(Join(folder, L"/", relative), true);
	for (auto & file : files) output.Push(Join(relative, file.key));
	for (auto & child : folders)
	{
		auto name = File::RemoveTrailingStroke(ToView(child.key));
		if (File::GetExtension(name)) output.Push(Join(relative, name));
		else ListContents(output, folder, Join(relative, name, L"/"));
	}
}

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
		RunTool(L"/usr/bin/ditto", { L"--noqtn", template_path, staging });
		auto resources = Join(staging, L"/Contents/Resources/InstallerPayload/");
		Require(!File::Exists(resources), "Supply an unpackaged installer template");
		File::MakePath(resources);

		auto plist = Join(staging, L"/Contents/Info.plist");
		auto product_name = Join(Data::GetWString(manifest, "product"), L" Setup");
		WString version(Data::GetWString(manifest, "version"));
		RunTool(L"/usr/bin/plutil", { L"-replace", L"CFBundleIdentifier", L"-string", bundle_id, plist });
		RunTool(L"/usr/bin/plutil", { L"-replace", L"CFBundleName", L"-string", product_name, plist });
		RunTool(L"/usr/bin/plutil", { L"-replace", L"CFBundleShortVersionString", L"-string", version, plist });
		RunTool(L"/usr/bin/plutil", { L"-replace", L"CFBundleVersion", L"-string", version, plist });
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
				RunTool(L"/usr/bin/plutil", { L"-remove", L"CFBundleIconName", plist });
			RunTool(L"/usr/bin/plutil", { L"-replace", L"CFBundleIconFile", L"-string", icon_name, plist });
		}

		// Copied before the payload goes in. A separate app rather than a changed copy of setup, because a change would
		// break setup's signature. Sign it before the app around it.
		auto uninstaller_name = Join(L"Uninstall ", Data::GetWString(manifest, "product"));
		auto uninstaller = Join(staging, L"/Contents/Helpers/", uninstaller_name, L".app");
		auto uninstaller_copy = Join(output_folder, L".uninstaller-", ToWString(System::GetProcessID()), L".app");
		RunTool(L"/usr/bin/ditto", { staging, uninstaller_copy });
		File::MakePath(Join(staging, L"/Contents/Helpers/"));
		Require(File::Rename(uninstaller_copy, uninstaller), "Cannot add the uninstaller");
		auto uninstaller_plist = Join(uninstaller, L"/Contents/Info.plist");
		RunTool(L"/usr/bin/plutil", { L"-replace", L"CFBundleIdentifier", L"-string", Join(L"com.", vendor, L".uninstaller.", ToWString(Data::GetCString(manifest, "app_id"))), uninstaller_plist });
		RunTool(L"/usr/bin/plutil", { L"-replace", L"CFBundleName", L"-string", uninstaller_name, uninstaller_plist });
		Data::PropertySet uninstaller_manifest;
		Data::SetInt32(uninstaller_manifest, "format", kFormatVersion);
		Data::SetBool(uninstaller_manifest, "uninstaller", true);
		Data::SetCString(uninstaller_manifest, "app_id", Data::GetCString(manifest, "app_id"));
		for (auto key : { K32("product"), K32("vendor"), K32("version") }) Data::SetWString(uninstaller_manifest, key, Data::GetWString(manifest, key));
		auto uninstaller_resources = Join(uninstaller, L"/Contents/Resources/InstallerPayload/");
		Require(File::Save(Join(uninstaller_resources, ToWString(kTheme)), theme)
			&& File::Save(Join(uninstaller_resources, ToWString(kPackageManifest)), Data::EncodePropertySet(Data::kPropertySetFormat, uninstaller_manifest)), "Cannot write the uninstaller");

		auto payload = Data::AcquirePropertySetArray(manifest, "files");
		UInt resource = kFirstPayload;
		struct SolidGroup { UInt resource; Array<WString> names; };
		Map<UInt, SolidGroup> groups;
		auto group_folder = [&](UInt group) { return Join(resources, L"solid-", ToWString(group), L"/"); };
		for (auto & file : files)
		{
			auto component = Data::GetKey32(file, "component");
			auto src = Required(file, "src");
			auto source = expand_build_path(src);
			File::RemoveTrailingStroke(source);
			WString name = File::SplitFilename(source).b;
			auto destination = ConfigPath(Required(file, "dest"));
			// "folder/" installs what is inside the folder, so the archive holds it under the destination's own name.
			const bool tree = src.GetLast() == '/';
			if (tree)
			{
				WString trimmed = File::RemoveTrailingStroke(destination);
				auto [parent, last] = File::SplitFilename(trimmed);
				name = last;
				destination = File::RemoveTrailingStroke(parent);
				Require(bool(destination) && !Search(name, L"$("), Join("A source ending in / needs a destination that names a folder: ", ToCString(trimmed)));
			}
			Require(Platform::IsMacDestination(ExpandPath(destination, manifest)) && IsPathComponent(name), Join("Invalid Mac destination or source name: ", ToCString(destination)));
			Require(File::Exists(source), Join("Missing macOS payload: ", ToCString(source)));
			const bool directory = File::IsDirectory(source);
			const bool replace = Data::GetBool(file, "replace", !Data::GetBool(file, "merge", true));
			const bool merge = directory && !replace;
			Require(!merge || !File::GetExtension(name), Join("macOS folders with a filename extension require replace: true: ", ToCString(source)));
			Require(resource <= 65535, "There are too many payload resources");
			Require(!tree || merge, Join("A source ending in / must be a folder that is merged: ", ToCString(source)));
			auto group = Data::GetInt32(file, "solid_group");
			Require(group >= 0, "solid_group must be a positive integer");
			auto id = resource;
			if (group)
			{
				auto & solid = groups.Acquire(UInt(group));
				if (!solid.names) solid.resource = resource++;
				id = solid.resource;
				Require(!Search(solid.names, name), Join("Two sources in a solid_group have the same name: ", ToCString(name)));
				for (auto c : name) Require(c != L'*' && c != L'?' && c != L'[' && c != L'\\', Join("A source in a solid_group has a wildcard in its name: ", ToCString(name)));
				solid.names.Push(name);
				File::MakePath(group_folder(UInt(group)));
				RunTool(L"/usr/bin/ditto", { L"--noqtn", L"--noacl", source, Join(group_folder(UInt(group)), name) });
			}
			else
			{
				auto packed = source;
				if (tree)
				{
					packed = Join(resources, L"tree/", name);
					RunTool(L"/usr/bin/ditto", { L"--noqtn", L"--noacl", source, packed });
				}
				Array<WString> options = { L"-c", L"-k", L"--sequesterRsrc", L"--noqtn", L"--noacl" };
				if (directory) options.Push(L"--keepParent");
				options.Push(packed);
				options.Push(Join(resources, ToWString(resource++), L".zip"));
				RunTool(L"/usr/bin/ditto", options);
				if (tree) RunTool(L"/bin/rm", { L"-rf", Join(resources, L"tree") });
			}
			auto entry = Data::AddPropertySet(payload);
			Data::SetWString(entry, "destination", destination);
			Data::SetWString(entry, "relative_path", name);
			Data::SetKey32(entry, "component", component);
			Data::SetBool(entry, "merge", merge);
			Data::SetBool(entry, "keep", Data::GetBool(file, "keep"));
			if (merge)
			{
				Array<WString> contents;
				ListContents(contents, source, {});
				Data::SetWStringArray(entry, "contents", contents);
			}
			if (Data::GetBool(file, "newer_only"))
			{
				WString bundle_version;
				auto status = Platform::Run(L"/usr/libexec/PlistBuddy", { L"-c", L"Print :CFBundleVersion", Join(source, L"/Contents/Info.plist") }, &bundle_version);
				Require(status == 0 && Trim(ToView(bundle_version)), Join("newer_only needs a bundle with a CFBundleVersion: ", ToCString(source)));
				Data::SetWString(entry, "bundle_version", Trim(ToView(bundle_version)));
			}
			Data::SetUInt32(entry, "resource", id);
			Data::SetBool(entry, "solid", group != 0);
		}
		for (auto & group : groups)
		{
			// Level 9 has a 64 MB window. A copy further back than that is stored in full.
			auto folder = group_folder(group.key);
			Array<WString> options = { L"-cJf", Join(resources, ToWString(group.value.resource), L".txz"), L"--options", L"xz:compression-level=9", L"-C", folder };
			for (auto & name : group.value.names) options.Push(Join(L"./", name));
			RunTool(L"/usr/bin/tar", options);
			RunTool(L"/bin/rm", { L"-rf", folder });
		}
		auto license = ReadFileBytes(expand_build_path(Required(cfg, "license")));
		Require(license.GetSize() && File::Save(Join(resources, ToWString(kLicense)), license), "Cannot write the license");
		Require(File::Save(Join(resources, ToWString(kTheme)), theme), "Cannot write the theme");
		Require(File::Save(Join(resources, ToWString(kPackageManifest)), Data::EncodePropertySet(Data::kPropertySetFormat, manifest)), "Cannot write the manifest");
		Require(File::Rename(staging, output), Join("Cannot publish ", ToCString(output)));
		File::WriteLine(out, Join(L"Created ", output, L" with ", ToWString(resource - kFirstPayload), L" payload archives"));
	}
	catch (...)
	{
		Platform::Run(L"/bin/rm", { L"-rf", Join(output_folder, L".uninstaller-", ToWString(System::GetProcessID()), L".app") });
		Platform::Run(L"/bin/rm", { L"-rf", staging });
		throw;
	}
}
