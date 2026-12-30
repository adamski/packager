#pragma once

#include "../common/package_format.h"
#include "reflex_ext.h"

namespace Installer
{

	class App : public Bootstrap::App
	{
	public:
		static Unretained<App> Create(const Reference<Data::PropertySet> & package, bool preview);

		struct Component
		{
			Key32 id;
			WString name;
			WString::View group;
			WString::View details;
			bool optional;
		};

		using ComponentFn = Function<void(const Component & component)>;
		using LocationFn = Function<void(Key32 id, WString::View name, WString::View path)>;

		virtual bool IsValid() const = 0;
		virtual bool IsUninstaller() const = 0;
		virtual WString::View GetVersion() const = 0;
		virtual WString::View GetWelcome() const = 0;
		virtual WString::View GetComponentsText() const = 0;
		virtual Pair<WString> GetProduct() const = 0;
		virtual WString GetLegalText() const = 0;

		virtual void EnumerateComponents(const ComponentFn & fn) const = 0;
		virtual bool IsComponentEnabled(Key32 id) const = 0;
		virtual void ToggleComponent(Key32 id) = 0;
		virtual UInt32 GetSizeMB() const = 0;

		virtual void EnumerateLocations(const LocationFn & fn) const = 0;
		virtual void SetLocation(Key32 id, WString::View path) = 0;

		using ActionFn = Function<void(Key32 id, WString::View name, bool checked)>;
		virtual void EnumerateActions(const ActionFn & fn) const = 0;
		virtual bool ToggleAction(Key32 id) = 0;

		virtual WString GetWarnings() const = 0;
		virtual WString GetNotes() const = 0;
		virtual bool NeedsRestart() const = 0;

		virtual bool CanInstall() const = 0;
		virtual void Install() = 0;
		virtual bool IsBusy() const = 0;
		virtual Float32 GetProgress() const = 0;
		virtual bool InstallFailed() const = 0;
		virtual bool CanRetry() const = 0;
		virtual bool NeedsApproval() const = 0;
		virtual WString::View GetProblemPath() const = 0;
		virtual WString::View GetRetryHeadline() const = 0;
		virtual WString GetErrorMessage() const = 0;

	protected:
		using Bootstrap::App::App;
	};

}
