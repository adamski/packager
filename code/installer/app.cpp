#include "app.h"
#include "platform_ui.h"
#include "../common/locations.h"

REFLEX_BEGIN_INTERNAL(Installer)

#if REFLEX_DEBUG
Async::Worker::Result PreviewInstall(bool retry, Async::Worker::Context & context)
{
	const UInt last = retry ? 20 : 11;
	for (UInt step = retry ? 11 : 0; step <= last; ++step)
	{
		context.SetProgress(Float32(step) / 20.0f);
		System::SuspendThread(100);
	}
	return { .success = retry };
}
#endif

class AppImpl final : public App
{
public:
	AppImpl(const Reference<Data::PropertySet> & package, bool preview);

	bool IsValid() const override { return m_valid; }
	WString::View GetVersion() const override { return Data::GetWString(m_install.package, "version"); }
	WString::View GetWelcome() const override { return Data::GetWString(m_install.package, "welcome"); }
	WString::View GetComponentsText() const override { return Data::GetWString(m_install.package, "components_text", L"Select the components you want to install"); }
	bool IsUninstaller() const override { return Data::GetBool(m_install.package, "uninstaller"); }
	Pair<WString> GetProduct() const override;
	WString GetLegalText() const override;

	void EnumerateComponents(const ComponentFn & fn) const override;
	bool IsComponentEnabled(Key32 id) const override;
	void ToggleComponent(Key32 id) override;
	UInt32 GetSizeMB() const override;

	void EnumerateLocations(const LocationFn & fn) const override;
	void SetLocation(Key32 id, WString::View path) override;

	void EnumerateActions(const ActionFn & fn) const override;
	bool ToggleAction(Key32 id) override;

	WString GetWarnings() const override { return m_preview ? WString() : CheckLocations(m_install); }
	WString GetNotes() const override { return m_install.notes; }
	bool NeedsRestart() const override { return m_install.restart; }

	bool CanInstall() const override;
	void Install() override;
	bool IsBusy() const override { return bool(m_worker); }
	Float32 GetProgress() const override { return m_progress; }
	bool InstallFailed() const override { return m_error != 0; }
	bool CanRetry() const override { return m_error && (m_preview || Platform::CanRetryInstall(m_error)); }
	bool NeedsApproval() const override { return m_error == kNotApproved; }
	WString::View GetProblemPath() const override { return m_problem; }
	WString::View GetRetryHeadline() const override { return Platform::RetryHeadline(m_error); }
	WString GetErrorMessage() const override
	{
		if (m_preview && m_error) return WString(L"The file is in use by another process.");
		return ErrorMessage(m_error);
	}

private:
	using JobResult = ObjectOf<Pair<UInt32, WString>>;

	void OnReset(Key32) override {}
	void OnRestore(Data::Archive::View &, Key32) override {}
	void OnStore(Data::Archive &) const override {}
	void PollInstall();

	Installer::Install m_install;
	WString m_problem;
	UInt32 m_error = 0;
	Float32 m_progress = 0;
	bool m_valid = false;
	bool m_preview = false;
	Reference<Async::Task> m_worker;
	Reference<Object> m_clock;
};

AppImpl::AppImpl(const Reference<Data::PropertySet> & package, bool preview)
	: App(K32("Installer"), 0)
	, m_preview(preview)
{
	m_install.package = package;
	if (IsUninstaller())
	{
		m_valid = true;
		m_clock = Async::CreatePeriodicClock(0.1f, [this]() { PollInstall(); });
		return;
	}
	m_valid = Data::GetPropertySetArray(package, "files").size && (m_preview || Platform::HasPackageResources());
	if (m_valid && !m_preview) DetectLocations(m_install);
	if (m_valid) LoadChoices(m_install, m_preview ? Data::PropertySet::null : *Bootstrap::global->prefs);
	m_clock = Async::CreatePeriodicClock(0.1f, [this]() { PollInstall(); });
}

Pair<WString> AppImpl::GetProduct() const
{
	return { WString(Data::GetWString(m_install.package, "vendor")), WString(Data::GetWString(m_install.package, "product", L"Installer")) };
}

WString AppImpl::GetLegalText() const
{
#if REFLEX_DEBUG
	if (m_preview) return Data::GetWString(m_install.package, "license");
#endif
	return Data::DecodeUTF8(Resource(kLicense));
}

void AppImpl::EnumerateComponents(const ComponentFn & fn) const
{
	for (auto & entry : Data::GetPropertySetArray(m_install.package, "components"))
	{
		auto id = Data::GetKey32(entry, "id");
		bool available = IsAvailable(m_install, id);
		auto desc = Data::GetWString(entry, "desc");
		auto details = Data::GetWString(entry, "details");
		for (auto & file : Data::GetPropertySetArray(m_install.package, "files"))
		{
			if (Data::GetKey32(file, "component") != id) continue;
			if (auto message = LeftOut(m_install, file)) details = message;
		}
		fn({ id, available ? WString(desc) : Join(desc, L" (not found)"), Data::GetWString(entry, "group"), details, available && Data::GetBool(entry, "optional") });
	}
}

UInt32 AppImpl::GetSizeMB() const
{
	auto total = Data::GetUInt32(m_install.package, "size_kb");
	for (auto & entry : Data::GetPropertySetArray(m_install.package, "components"))
	{
		if (IsComponentEnabled(Data::GetKey32(entry, "id"))) total += Data::GetUInt32(entry, "size_kb");
	}
	return (total + 1023) / 1024;
}

bool AppImpl::IsComponentEnabled(Key32 id) const
{
	return bool(Search(m_install.selected, id));
}

void AppImpl::ToggleComponent(Key32 id)
{
	REFLEX_ASSERT(!IsBusy());
	for (auto & entry : Data::GetPropertySetArray(m_install.package, "components"))
	{
		if (Data::GetKey32(entry, "id") != id) continue;
		auto selected = Search(m_install.selected, id);
		REFLEX_ASSERT(Data::GetBool(entry, "optional"));
		if (selected) m_install.selected.Remove(selected.value);
		else m_install.selected.Push(id);
		Notify(false);
		return;
	}
	REFLEX_ASSERT(false);
}

void AppImpl::EnumerateLocations(const LocationFn & fn) const
{
	auto locations = Data::GetPropertySetArray(m_install.package, "locations");
	auto files = Data::GetPropertySetArray(m_install.package, "files");
	for (auto & location : locations)
	{
		if (!Data::GetBool(location, "editable")) continue;
		auto name = Data::GetWString(location, "name");
		auto token = Join(L"$(", name, L")");
		for (auto & file : files)
		{
			if (!IsSelected(m_install, file) || !UsesLocation(Data::GetWString(file, "destination"), token, locations)) continue;
			fn(Data::GetKey32(location, "id"), Data::GetWString(location, "desc"), ResolveLocation(m_install, name));
			break;
		}
	}
}

void AppImpl::SetLocation(Key32 id, WString::View path)
{
	REFLEX_ASSERT(!IsBusy());
	auto normalized = File::CorrectStrokes(path);
	REFLEX_ASSERT(System::IsAbsolutePath(normalized));
	Data::SetWString(m_install.location_overrides, id, normalized);
	Notify(false);
}

void AppImpl::EnumerateActions(const ActionFn & fn) const
{
	for (auto & action : Data::GetPropertySetArray(m_install.package, "custom"))
	{
		if (Data::GetBool(action, "automatic") || !ActionApplies(m_install, action)) continue;
		auto id = Data::GetKey32(action, "id");
		fn(id, Data::GetWString(action, "desc"), Data::GetBool(m_install.actions, id));
	}
}

bool AppImpl::ToggleAction(Key32 id)
{
	REFLEX_ASSERT(!IsBusy());
	bool checked = !Data::GetBool(m_install.actions, id);
	Data::SetBool(m_install.actions, id, checked);
	Notify(false);
	return checked;
}

bool AppImpl::CanInstall() const
{
	for (auto & entry : Data::GetPropertySetArray(m_install.package, "files"))
	{
		if (IsSelected(m_install, entry)) return true;
	}
	return false;
}

void AppImpl::Install()
{
	REFLEX_ASSERT(!IsBusy() && (IsUninstaller() || CanInstall()));
	const bool retry = m_error != 0;
	m_progress = 0;
	m_error = 0;
	m_problem.Clear();
	m_worker = Async::Worker::Create([this, retry](Async::Worker::Context & context) -> Async::Worker::Result
	{
		auto result = Make<JobResult>();
		auto & [error, problem] = result->value;
#if REFLEX_DEBUG
		if (m_preview)
		{
			error = PreviewInstall(retry, context).success ? 0 : 1;
			if (error)
			{
				auto files = Data::GetPropertySetArray(m_install.package, "files");
				const auto & file = files[files.size / 2];
				auto folder = ExpandPath(m_install, Data::GetWString(file, "destination"));
				problem = Join(File::CorrectTrailingStroke(folder), Data::GetWString(file, "relative_path"));
			}
			return { .success = !error, .payload = result };
		}
#else
		[[maybe_unused]] auto fuck_xcode = retry;
#endif
		const auto start = System::GetElapsedTime();
#if !defined(REFLEX_OS_WINDOWS)
		if (IsUninstaller()) error = Platform::UninstallFiles(m_install, problem);
		else
#endif
		error = Platform::InstallFiles(m_install, [&context](Float32 progress) { context.SetProgress(progress); }, problem);
		const auto remaining_ms = (2.0 - (System::GetElapsedTime() - start)) * 1000.0;
		if (!error && remaining_ms > 0.0) System::SuspendThread(UInt(remaining_ms) + 1);
		return { .success = !error, .payload = result };
	});
	Notify(false);
}

void AppImpl::PollInstall()
{
	if (!m_worker) return;
	m_progress = m_worker->GetProgress();
	if (m_worker->Completed())
	{
		auto ok = m_worker->GetStatus() == Async::Task::kStatusCompleted;
		m_worker->Wait();
		auto result = Cast<JobResult>(m_worker->GetResult());
		m_error = result->value.a;
		m_problem = std::move(result->value.b);
		m_worker.Clear();
		if (ok && !m_preview && !IsUninstaller())
		{
			SaveChoices(m_install, Bootstrap::global->prefs);
			Bootstrap::global->CommitPreferences();
		}
	}
	Notify(false);
}

REFLEX_END_INTERNAL

Reflex::Unretained<Installer::App> Installer::App::Create(const Reference<Data::PropertySet> & package, bool preview)
{
	return New<AppImpl>(package, preview);
}
