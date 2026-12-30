#include "app.h"
#include "../common/install.h"
#if defined(REFLEX_OS_WINDOWS)
#include "../common/windows/windows.h"
#elif defined(REFLEX_OS_MACOS)
#include "../common/macos/macos.h"
#endif

#if REFLEX_DEBUG
#include "test_resources.cpp"
#endif

namespace Installer
{
	Unretained<GLX::Object> CreateView(App & app);
}

REFLEX_BEGIN_INTERNAL(Installer)

struct ThemeLocator : public File::VirtualFileSystem::Locator
{
	REFLEX_OBJECT(ThemeLocator, File::VirtualFileSystem::Locator);

	ThemeLocator(File::VirtualFileSystem::Lock & lock, Data::Archive::View theme_bytes)
		: Locator(K32("res"), { 1, 1 }) 
	{
		if (Data::kPropertySetFormat->Decode(theme_bytes, m_theme))
		{
			lock.Attach(*this);
		}
	}

	Unretained<System::FileHandle> OnRead(ArrayView<WString::View> subdomain, WString::View path, File::Attributes & attributes) const override
	{
		if (subdomain[0] == L"Installer")
		{
			for (const auto & asset : Data::GetPropertySetArray(m_theme, "assets"))
			{
				if (Data::GetWString(asset, "path") != path) continue;
				auto bytes = Data::GetBinary(asset, "data");
				attributes.size_time = { bytes.size, 1 };
				return File::Detail::CreateMemoryReader(bytes);
			}
		}

		return {};
	}

	Data::PropertySet m_theme;

	bool m_valid;
};

void Require(bool test, CString::View errormsg)
{
	if (!test) throw(errormsg);
}

REFLEX_END_INTERNAL

Reflex::Unretained <Reflex::Object> Reflex::System::App::OnStart(const ArrayView<CString::View> & cmdline, Configuration & config)
{
#if defined(REFLEX_OS_MACOS)
	if (cmdline && ToWString(cmdline.GetFirst()) == Installer::Platform::kAuthorize)
	{
		System::Detail::Terminate(Installer::Platform::Authorize(Mid(cmdline, 1)));
	}
#endif
	auto args = Bootstrap::ParseCmdlineArgs(cmdline, true);
#if REFLEX_DEBUG
	if (Data::GetBool(args, "terminate-on-assert"))
	{
		System::Detail::DebugBreak = [](const char *) { System::Detail::Terminate(1); };
	}
#endif
	Bootstrap::Detail::PublishAppView(config, [](Object & instance) -> Unretained<GLX::Object>
	{
		return Installer::CreateView(Cast<Installer::App>(instance));
	});
	
	try
	{
		auto manifest = Installer::Resource(Installer::kPackageManifest);
		auto theme = Installer::Resource(Installer::kTheme);

		auto package = Make<Data::PropertySet>();
		auto manifest_format = Cast<const Data::Format>(Data::kPropertySetFormat);	//need const -> Reflex bug!
#if REFLEX_DEBUG
		if (!manifest)
		{
			manifest_format = Data::kPropertySheetFormat;
#if defined(REFLEX_OS_WINDOWS)
			manifest = Installer::test_manifest_windows.data;
#else
			manifest = Installer::test_manifest_mac.data;
#endif
		}
#endif

		Installer::Require(manifest_format->Decode(manifest, package), "invalid manifest");
		Installer::Require(Data::GetInt32(package, "format") == Installer::kFormatVersion, "unsupported package version");
#if defined(REFLEX_OS_WINDOWS)
		if (auto channel = Installer::GetUTF8String(args, "setup-worker"))
		{
			Installer::Platform::InstallWorker(channel, package);
			return {};
		}
#endif

		if (Data::GetBool(args, "silent"))
		{
#if !defined(REFLEX_OS_WINDOWS)
			if (Data::GetBool(package, "uninstaller"))
			{
				Installer::Install install;
				install.package = package;
				install.silent = true;
				WString problem;
				const auto error = Installer::Platform::UninstallFiles(install, problem);
				if (auto path = Installer::GetUTF8String(args, "log")) File::Save(File::CorrectStrokes(path), Data::EncodeUTF8(Join(install.notes, problem)));
				System::Detail::Terminate(error || install.notes ? 1 : 0);
			}
#endif
			System::Detail::Terminate(Installer::InstallSilently(args, package));
		}

		auto vendor_utf8 = Data::EncodeUTF8(Data::GetWString(package, "vendor"));
		CString vendor = Data::Unpack<CString::View>(vendor_utf8);
		Installer::Require(True(vendor), "undefined vendor");

		auto global = Bootstrap::StartApp<Installer::App>(config, vendor, "Installer", K32("Installer"), __FILE__, package, REFLEX_DEBUG);

		{
			File::VirtualFileSystem::Lock lock(Bootstrap::global->filesystem);

#if REFLEX_DEBUG
			WString debug_theme_path = File::ResolveIncludePath(Bootstrap::Detail::ExtractProjectDir(__FILE__), L"../example/theme/");
			if (auto theme_path = Installer::GetUTF8String(args, "theme-path"))
			{
				debug_theme_path = File::ResolveIncludePath(System::GetCurrentDirectory(), File::CorrectStrokes(theme_path));
			}
			lock.Attach(IDE::ProxyPath::Create(K32("res"), K32("Installer"), File::CorrectTrailingStroke(debug_theme_path)));
#else
			auto locator = Make<Installer::ThemeLocator>(lock, theme);
			Installer::Require(locator->GetList(), "could not load theme");
#endif
			File::Attributes attributes;
			Installer::Require(IsValid(AutoRelease(lock.Read(Installer::kStylesheetPath, attributes))), "could not load styles.glx");
		}

		return global;
	}
	catch (CString::View msg)
	{
		System::ShowMessageBox(0, L"Error", { L"Unable to start installer", ToWString(msg)}, 0);

		return {};
	}
}
