#include "../package_platform.h"
#include "../../common/linux/linux.h"

#include <cstring>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Reflex;
using namespace Installer::Packaging;

const CString::View Installer::Platform::kPackagePlatform = "linux";

static void RunTool(const WString & tool, ArrayView<WString> args, WString & output)
{
	const auto status = Installer::Linux::Run(tool, args, output, { L"LC_ALL=C" });
	Require(!status, Join(ToCString(tool), " failed: ", ToCString(output)));
}

// The oldest glibc a program runs on.
static CString GetRequiredGlibc(const WString & program)
{
	WString output;
	RunTool(L"readelf", { L"-V", L"--wide", program }, output);
	constexpr WString::View kName = L"Name: GLIBC_";
	CString newest;
	WString::View rest = output;
	while (auto found = Search(rest, kName))
	{
		rest = Mid(rest, found.value + kName.size);
		auto end = Search(rest, L' ');
		const auto version = ToCString(end ? Left(rest, end.value) : rest);
		const bool numbered = version && version.GetFirst() >= '0' && version.GetFirst() <= '9';		// not GLIBC_PRIVATE and the like
		if (numbered && strverscmp(version.GetData(), newest.GetData()) > 0) newest = version;
	}
	Require(bool(newest), Join("Cannot read the glibc version of ", ToCString(program)));
	return newest;
}

static void ListFiles(Array<WString> & output, const WString & root, const WString & folder)
{
	auto items = Make<System::DirectoryIterator>(Join(root, folder), true);
	System::DirectoryIterator::Item item;
	while (items->GetNext(item))
	{
		auto path = Join(folder, item.filename);
		if (item.is_directory) ListFiles(output, root, Join(path, L"/"));
		else output.Push(path);
	}
}

void Installer::Platform::Pack(Data::PropertySet & manifest, const Data::PropertySet & cfg, const Data::PropertySet & platform, const Data::PropertySet & args,
	const Function<WString(CString::View)> & expand_build_path, const WString & output, System::FileHandle & out)
{
	auto license = ReadFileBytes(expand_build_path(Required(cfg, "license")));
	auto theme = PackTheme(expand_build_path(Required(cfg, "theme_path")));
	const auto packager = System::GetExecutablePath();
	auto template_arg = Data::GetCString(args, "template");
	const auto template_path = template_arg ? Path(System::GetCurrentDirectory(), template_arg)
		: File::ResolveIncludePath(File::SplitFilename(packager).a, L"installer_template");
	Require(File::Exists(template_path) && !File::IsDirectory(template_path), "The installer template was not found. Build the installer_template target or pass --template");
	const auto launcher_path = File::ResolveIncludePath(File::SplitFilename(template_path).a, L"launcher");
	Require(File::Exists(launcher_path), "The launcher was not found beside the installer template");

	const auto [folder, filename] = File::SplitFilename(output);
	File::MakePath(folder);
	const Linux::StageFolder stage(folder);
	Require(bool(stage.path), Join("Cannot write to ", ToCString(folder)));

	const auto tree = Join(stage.path, L"files/");
	File::MakeDirectory(tree);
	auto payload = Data::AcquirePropertySetArray(manifest, "files");
	UInt resource = 0;
	for (auto & file : Data::GetPropertySetArray(platform, "files"))
	{
		Require(!Data::GetCStringArray(file, "exclude") && !Data::GetCStringArray(file, "exclude_types"), "exclude and exclude_types are not implemented for Linux");
		auto source = expand_build_path(Required(file, "src"));
		auto destination = ConfigPath(Required(file, "dest"));
		Require(System::IsAbsolutePath(ExpandPath(destination, manifest)), Join("Invalid destination or variable: ", ToCString(destination)));

		auto add = [&](const WString & path, WString::View relative)
		{
			Require(File::Exists(path) && !File::IsDirectory(path), Join("Not a file: ", ToCString(path)));
			auto entry = Data::AddPropertySet(payload);
			Data::SetWString(entry, "destination", destination);
			Data::SetWString(entry, "relative_path", relative);
			Data::SetKey32(entry, "component", Data::GetKey32(file, "component"));
			Data::SetUInt32(entry, "resource", resource);
			const auto link = Join(tree, ToWString(resource++));
			Require(!symlink(Linux::ToUTF8(path).GetData(), Linux::ToUTF8(link).GetData()), Join("Cannot stage ", ToCString(path)));
		};
		if (source.GetLast() == L'/')
		{
			Require(File::IsDirectory(source), Join("Expected a directory ", ToCString(source)));
			Array<WString> found;
			ListFiles(found, source, {});
			Sort(found);
			for (auto & relative : found) add(Join(source, relative), relative);
		}
		else add(source, File::SplitFilename(source).b);
	}
	Require(resource != 0, "The installer contains no files");

	// One stream: plug-in formats share most of their code, and xz finds it across files.
	const auto archive = Join(stage.path, L"payload.tar.xz");
	setenv("XZ_OPT", "-9", 1);
	WString details;
	RunTool(L"tar", { L"-chJf", archive, L"-C", tree, L"--hard-dereference", L"--sort=name", L"--owner=0", L"--group=0", L"--numeric-owner", L"." }, details);

	Data::PropertySet metadata;
	Data::SetBinary(metadata, "manifest", Data::EncodePropertySet(Data::kPropertySetFormat, manifest));
	Data::SetBinary(metadata, "license", license);
	Data::SetBinary(metadata, "theme", theme);
	const auto encoded = Data::EncodePropertySet(Data::kPropertySetFormat, metadata);

	const auto staged = Join(stage.path, filename);
	{
		auto file = Make<System::FileHandle>(staged, System::FileHandle::kModeOverwrite);
		auto append = [&file](const WString & path)
		{
			Require(File::Copy(Make<System::FileHandle>(path), file), Join("Cannot add ", ToCString(path)));
			return file->GetSize();
		};
		InstallerTrailer trailer = {};
		trailer.wizard_offset = append(launcher_path);
		trailer.payload_offset = append(template_path);
		trailer.payload_size = append(archive) - trailer.payload_offset;
		trailer.metadata_size = encoded.GetSize();
		std::strncpy(trailer.glibc, GetRequiredGlibc(template_path).GetData(), sizeof(trailer.glibc) - 1);
		MemCopy(INSTALLER_MAGIC, trailer.magic, sizeof(trailer.magic));
		const bool written = File::WriteBytes(file, encoded) == encoded.GetSize() && file->Write(&trailer, sizeof(trailer)) == sizeof(trailer);
		Require(written && file->Flush(true) && !chmod(Linux::ToUTF8(staged).GetData(), 0755), Join("Cannot write ", ToCString(output)));
	}

	// Browsers drop the execute permission from a bare download. A tar archive keeps it.
	RunTool(L"tar", { L"-czf", Join(output, L".tar.gz"), L"-C", stage.path, L"--owner=0", L"--group=0", L"--numeric-owner", filename }, details);
	Require(File::Rename(staged, output), Join("Cannot write ", ToCString(output)));
	File::WriteLine(out, Join(L"Created ", output, L" and its .tar.gz with ", ToWString(resource), L" payload files"));
}
