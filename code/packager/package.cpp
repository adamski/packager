#include "package.h"
#include "package_platform.h"

using namespace Reflex;

void Installer::Packaging::Require(bool condition, CString::View message)
{
	if (!condition) throw CString(message);
}

CString::View Installer::Packaging::Required(const Data::PropertySet & cfg, CString::View key)
{
	auto value = Data::GetCString(cfg, Key32(key));
	Require(bool(value), Join("Missing config field ", key));
	return value;
}

WString Installer::Packaging::Path(WString::View base, CString::View value)
{
	return File::ResolveIncludePath(base, File::CorrectStrokes(Data::DecodeUTF8(Data::Pack(value))));
}

WString Installer::Packaging::ConfigPath(CString::View value)
{
	Require(!Search(value, '\\') && !Search(value, '\n') && !Search(value, '\r'),
		Join("Installer cfg paths must use forward slashes and fit on one line: ", value));
	return Data::DecodeUTF8(Data::Pack(value));
}

Data::Archive Installer::Packaging::ReadFileBytes(const WString & filename)
{
	auto file = Make<System::FileHandle>(filename);
	Require(bool(file), Join("Cannot open ", ToCString(filename)));
	auto size = file->GetSize();
	Require(size <= kMaxPayloadFileSize, Join("File exceeds the package limit ", ToCString(filename)));
	auto bytes = File::ReadBytes(*file, UInt(size));
	Require(bytes.GetSize() == size, Join("Cannot read ", ToCString(filename)));
	return bytes;
}

Data::Archive Installer::Packaging::PackTheme(const WString & folder)
{
	const auto root = File::CorrectTrailingStroke(folder);
	const auto styles = Join(root, L"styles.glx");
	Require(File::Exists(styles) && !File::IsDirectory(styles), Join("Missing theme stylesheet: ", ToCString(styles)));
	Data::PropertySet theme;
	auto assets = Data::AcquirePropertySetArray(theme, "assets");
	auto add_tree = [&](WString::View relative, auto && add_tree) -> void
	{
		auto [folders, files] = File::List(Join(root, relative), true);
		for (auto & child : folders) add_tree(Join(relative, child.key), add_tree);
		for (auto & file : files)
		{
			auto path = Join(relative, file.key);
			auto asset = Data::AddPropertySet(assets);
			Data::SetWString(asset, "path", path);
			Data::SetBinary(asset, "data", ReadFileBytes(Join(root, path)));
		}
	};
	add_tree({}, add_tree);
	return Data::EncodePropertySet(Data::kPropertySetFormat, theme);
}

void Installer::Packaging::MakeManifest(Data::PropertySet & manifest, const Data::PropertySet & cfg, const Data::PropertySet & platform)
{
	Data::SetInt32(manifest, "format", kFormatVersion);
	for (auto key : { CString::View("product"), CString::View("vendor"), CString::View("version"), CString::View("app_id") })
	{
		auto text = Required(cfg, key);
		auto value = Data::DecodeUTF8(Data::Pack(text));
		if (key != "version") Require(IsPathComponent(value) && !Search(value, L':'), "Invalid product metadata");
		if (key == "app_id") Data::SetCString(manifest, Key32(key), text);
		else Data::SetWString(manifest, Key32(key), value);
	}
	auto manifest_locations = Data::AcquirePropertySetArray(manifest, "locations");
	Array<CString> location_ids;
	for (auto & location : Data::GetPropertySetArray(platform, "locations"))
	{
		auto target = Data::AddPropertySet(manifest_locations);
		auto id = Required(location, "id");
		Require(id != "Product" && id != "Vendor" && !Platform::GetSystemLocation(Data::DecodeUTF8(Data::Pack(id))) && !Search(location_ids, id),
			Join("Reserved or duplicate location ", id));
		location_ids.Push(id);
		Data::SetCString(target, "id", id);
		Data::SetWString(target, "path", ConfigPath(Required(location, "path")));
		Data::SetBool(target, "editable", Data::GetBool(location, "editable"));
		if (auto desc = GetUTF8String(location, "desc")) Data::SetWString(target, "desc", desc);
	}
	for (auto & location : Data::GetPropertySetArray(manifest, "locations"))
	{
		auto path = Data::GetWString(location, "path");
		Require(bool(ExpandPath(path, manifest)), Join("Invalid location path or variable: ", ToCString(path)));
	}

	auto manifest_components = Data::AcquirePropertySetArray(manifest, "components");
	Array<CString> ids;
	for (auto & component : Data::GetPropertySetArray(platform, "components"))
	{
		auto id = Required(component, "id");
		Require(!Search(ids, id), Join("Duplicate component ", id));
		ids.Push(id);
		auto target = Data::AddPropertySet(manifest_components);
		Data::SetCString(target, "id", id);
		auto desc = Data::GetCString(component, "desc", Data::GetCString(component, "name", id));
		Data::SetWString(target, "desc", Data::DecodeUTF8(Data::Pack(desc)));
		Data::SetBool(target, "optional", Data::GetBool(component, "optional"));
	}
	for (auto & file : Data::GetPropertySetArray(platform, "files"))
	{
		auto component = Data::GetCString(file, "component");
		Require(!component || Search(ids, component), Join("Unknown component ", component));
	}
}

void Installer::Pack(const Data::PropertySet & args, System::FileHandle & out, bool output_path_only)
{
	using namespace Packaging;

	Require(!args.QueryProperty<Data::CStringProperty>(K32("output")) && !Data::GetBool(args, "output"),
		"Use --output-folder to select an output folder and output_filename in the installer cfg to name the installer");
	Require(!args.QueryProperty<Data::CStringProperty>(K32("print-output-path")) && !Data::GetBool(args, "print-output-path"),
		"Use packager get-output-path to resolve the installer path");
	Require(!Data::GetBool(args, "output-folder"), "Specify a folder after --output-folder");
	auto cwd = System::GetCurrentDirectory();
	auto config_path = Data::GetCString(args, "path", Data::GetCString(args, "value"));
	Require(bool(config_path), "Specify an installer cfg as the first argument or with --path");
	auto path = Path(cwd, config_path);
	Data::PropertySet cfg;
	Require(Data::kPropertySheetFormat->Decode(cfg, ReadFileBytes(path)), Join("Invalid installer cfg ", ToCString(path)));
	Require(!Data::GetCString(args, "artifacts") && !Data::GetCString(args, "factory"), "Set build paths in the installer cfg");
	auto platform_name = Data::GetCString(args, "platform", Platform::kPackagePlatform);
	Require(platform_name == Platform::kPackagePlatform, Join("Native packaging is unavailable for ", platform_name));
	auto platform = Data::GetPropertySet(cfg, Key32(platform_name));
	Require(bool(platform), Join("Missing installer settings for ", platform_name));
	Require(Data::GetPropertySetArray(platform, "files") && Data::GetPropertySetArray(platform, "components"),
		"The installer config needs components and files");
	Data::PropertySet manifest;
	MakeManifest(manifest, cfg, *platform);
	auto expand_build_path = [&manifest, folder = File::SplitFilename(path).a](CString::View value)
	{
		auto expanded = ExpandPath(ConfigPath(value), manifest);
		Require(bool(expanded), Join("Invalid build path or variable: ", value));
		return File::ResolveIncludePath(folder, expanded);
	};
	auto cfg_folder = Data::GetCString(platform, "output_folder");
	auto cfg_filename = Data::GetCString(platform, "output_filename");
	auto filename = cfg_filename ? ExpandPath(ConfigPath(cfg_filename), manifest) : WString(Data::GetWString(manifest, "product"));
	WString folder;
	if (auto legacy_output = Data::GetCString(platform, "output"); legacy_output && !cfg_folder && !cfg_filename)
	{
		auto legacy_path = expand_build_path(legacy_output);
		auto [legacy_folder, legacy_filename] = File::SplitFilename(legacy_path);
		folder = legacy_folder;
		filename = legacy_filename;
	}
	if (auto output_folder = Data::GetCString(args, "output-folder")) folder = Path(cwd, output_folder);
	else if (!folder) folder = expand_build_path(cfg_folder ? cfg_folder : CString::View("output/"));
	Require(IsPathComponent(filename) && !Search(filename, L':'), "output_filename must be a filename without a directory");
	auto output = Join(File::CorrectTrailingStroke(folder), File::SetExtension(filename, platform_name == "windows" ? L"exe" : L"app"));
	if (output_path_only)
	{
		File::WriteLine(out, output);
		return;
	}
	Platform::Pack(manifest, cfg, *platform, args, expand_build_path, output, out);
}
