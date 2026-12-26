#pragma once

#include "package_format.h"

namespace Installer
{
	constexpr UInt32 kInvalidData = 0xffffffff;
	constexpr UInt32 kScriptFailed = 0xfffffffd;
	constexpr UInt32 kNotApproved = 0xfffffffc;		// the request for administrator rights was refused, and nothing has changed

	struct Install
	{
		Reference<Data::PropertySet> package;
		Data::PropertySet location_overrides;
		Array<Key32> selected;
		Data::PropertySet actions;
		UInt next_file = 0;
		Array<WString> installed;
		Array<WString> folders;			// folders this product created, removed on uninstall when empty
		WString system_warning;			// what this system lacks to run the product
		WString notes;					// problems that did not stop the installation
		bool restart = false;
		bool cleaned = false;
		bool silent = false;
		Array<WString> obsolete;		// macOS: what to remove, kept for a retry
#if defined(REFLEX_OS_WINDOWS)
		void * worker_pipe = nullptr;
		~Install();
#endif
	};

	Data::Archive::View Resource(UInt16 id);
	bool IsSelected(const Install & install, const Data::PropertySet & entry);
	bool UsesLocation(WString::View path, WString::View token, ArrayView<ConstReference<Data::PropertySet>> locations, UInt depth = 0);
	bool IsAvailable(const Install & install, Key32 component);
	// The if_missing text of a location this file needs and this machine lacks.
	WString::View LeftOut(const Install & install, const Data::PropertySet & file);
	bool ActionApplies(const Install & install, const Data::PropertySet & action);
	bool ShouldRunAction(const Install & install, const Data::PropertySet & action);
	Array<WString> ScriptEnvironment(const Install & install);
	WString ExpandPath(const Install & install, WString::View path);
	void DetectLocations(Install & install);
	WString CheckLocations(const Install & install);
	void SaveDetected(const Install & install, Data::PropertySet & choices);
	void LoadDetected(Install & install, const Data::PropertySet & choices);
	WString ResolveLocation(const Install & install, WString::View id);
	void LoadChoices(Install & install, const Data::PropertySet & prefs);
	void SaveChoices(const Install & install, Data::PropertySet & prefs);
	WString ErrorMessage(UInt32 error);
	Int32 InstallSilently(const Data::PropertySet & args, const Reference<Data::PropertySet> & package);

	namespace Platform
	{
		constexpr UInt32 kRestartRequired = 3010;		// what a Windows script returns: ERROR_SUCCESS_REBOOT_REQUIRED
		bool CanRetryInstall(UInt32 error);
		// Runs a location's detect script as the current user. False means the location does not exist on this machine.
		bool DetectLocation(const Install & install, const Data::PropertySet & location, WString & path);
		WString CheckLocation(const Install & install, const Data::PropertySet & location);
		UInt32 InstallFiles(Install & install, Function<void(Float32)> progress, WString & problem);
		WString ErrorMessage(UInt32 error);
#if !defined(REFLEX_OS_WINDOWS)
		// The wizard is also the uninstaller here. Windows has its own program.
		UInt32 UninstallFiles(Install & install, WString & problem);
#endif
#if defined(REFLEX_OS_LINUX)
		void PrepareInstall(Install & install);
#endif
	}
}
