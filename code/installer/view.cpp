#include "app.h"
#include "platform_ui.h"
#include "updater.h"

namespace Installer
{
	Unretained<GLX::Object> CreateView(App & app);
}

REFLEX_BEGIN_INTERNAL(Installer)

//Page IDs
constexpr Key32 kWelcome = "Welcome";
constexpr Key32 kLegal = "Legal";
constexpr Key32 kComponents = "Components";
constexpr Key32 kCustomise = "Customise";
constexpr Key32 kOptions = "Options";
constexpr Key32 kProgress = "progress";
constexpr Key32 kPaused = "paused";
constexpr Key32 kApproval = "approval";
constexpr auto kDisabled = GLX::FlowDialog::kDisabled;
constexpr Key32 kFailed = "failed";
constexpr Key32 kComplete = "complete";

void AutoUpdate(App & app, GLX::Object & object, const Function <void()> & onupdate)
{
	auto monitor = Make<ObjectOf<App::Monitor>>(app);

	GLX::AttachAnimationClock(object, {}, [&object, monitor](Float32)
	{
		if (monitor->value.Poll())
		{
			object.Update();
		}
	});

	GLX::SetOnUpdate(object, {}, onupdate);

	object.Update();
}

void SetStyleID(GLX::Object & object, Key32 id)
{
	Data::SetKey32(object, "style_id", id);
}

void AutoStyle(GLX::Object & object, const GLX::Style & style)
{
	for (auto & child : object)
	{
		GLX::Detail::ApplySubStyle(child, style, Data::GetKey32(child, "style_id"));
	}
}

Unretained<GLX::Object> CreatePage(WString::View title, WString::View headline, WillRetain <GLX::Object> body = New<GLX::Object>())
{
	auto page = New<GLX::Label>(title);

	GLX::SetText(page, headline, "headline");

	GLX::SetFlow(page, GLX::kFlowY);

	GLX::SetOnStyle(page, {}, Bind(&AutoStyle, page, _P1));

	GLX::AddInlineFlex(page, body);

	return page;
}

Unretained <GLX::Scrollable<GLX::Object>> CreateScrollArea(Key32 style_id)
{
	auto scroller = New<GLX::Scrollable<GLX::Object>>();

	auto content = scroller->GetContent();

	GLX::SetOnStyle(content, {}, Bind(&AutoStyle, content, _P1));

	GLX::SetFlow(content, GLX::kFlowY);
	
	GLX::EnableAutoFit(content, false, true);

	scroller->EnableViewBars(false, true);

	SetStyleID(scroller, style_id);

	return scroller;
}

Unretained<GLX::Button> CreateButton(WString::View name, Key32 id, Key32 style_id)
{
	auto button = New<GLX::Button>(name);
	button->id = id;
	SetStyleID(button, style_id);
	return button;
}

// The welcome text, and below it the offer of a newer installer once the updater finds one.
Unretained<GLX::Object> CreateWelcome(App & app, const Reference<Updater> & updater)
{
	auto body = New<GLX::Object>();
	GLX::SetFlow(body, GLX::kFlowY);
	GLX::SetOnStyle(body, {}, Bind(&AutoStyle, body, _P1));
	SetStyleID(body, "Notes");

	auto notice = GLX::AddInline(body, New<GLX::Object>());
	notice->SetProperty(GLX::kvalue, GLX::Text::Create(app.GetWelcome(), true));
	SetStyleID(notice, "Notice");

	struct Offer : public Object
	{
		Reference<GLX::Object> text;
		Reference<GLX::Object> button;
		Updater::Status shown;
	};
	auto offer = Make<Offer>();
	GLX::AttachAnimationClock(body, "update", [&app, updater, offer, body = NoRetain(body)](Float32)
	{
		auto status = updater->GetStatus();
		if (status.phase == offer->shown.phase && status.percent == offer->shown.percent) return;
		if (status.phase == Updater::kNone) return;
		if (offer->shown.phase == Updater::kNone)
		{
			offer->text = GLX::AddInline(body, New<GLX::Object>());
			SetStyleID(offer->text, "Notice");
			offer->button = GLX::AddInline(body, CreateButton({}, {}, "UpdateButton"));
			GLX::BindClick(offer->button, [updater]() { updater->Download(); });
			AutoStyle(body, body->GetStyle());
		}
		offer->shown = status;

		auto message = Join(L"Version ", status.version, L" is available. This installer has version ", app.GetVersion(), L".");
		WString action = Join(L"Get version ", status.version);
		if (status.phase == Updater::kReady)
		{
			if (updater->Open())
			{
				System::App::Quit();
				return;
			}
			status.phase = Updater::kFailed;
		}
		if (status.phase == Updater::kDownloading) action = Join(L"Downloading ", ToWString(status.percent), L"%");
		if (status.phase == Updater::kFailed) message = Join(L"Version ", status.version, L" could not be downloaded. Try again, or continue with version ", app.GetVersion(), L".");
		GLX::SetMultiLineText(offer->text, message);
		GLX::SetText(offer->button, action);
		GLX::Activate(offer->button, status.phase != Updater::kDownloading);
		body->Realign();
	});
	return body;
}

REFLEX_END_INTERNAL

Reflex::Unretained<Reflex::GLX::Object> Installer::CreateView(App & app)
{
	constexpr auto kExit = GLX::FlowDialog::kExit;

	REFLEX_USE_ENUM(GLX::FlowDialog, Direction);

	auto name = app.GetProduct().b;
	auto accepted = Make<ObjectOf<bool>>(false);
	auto dialog = New<GLX::FlowDialog>(Join(name, L" Setup"));

	for (auto & button : dialog->footer) GLX::EnableInline<false>(button);
	auto status = GLX::AddInlineFlex(dialog->footer, New<GLX::Label>());
	status->SendBottom();
	GLX::SetOnStyle(dialog->footer, {}, [status = NoRetain(status)](const GLX::Style & style)
	{
		GLX::Detail::ApplySubStyle(status, style, "status");
	});
	AutoUpdate(app, status, [&app, dialog = NoRetain(dialog), status = NoRetain(status)]()
	{
		WString text;
		if (!app.IsUninstaller())
		{
			if (dialog->GetCurrentPage() == kWelcome) text = Join(L"Version ", app.GetVersion());
			if (dialog->GetCurrentPage() == kComponents && app.GetSizeMB()) text = Join(L"About ", ToWString(app.GetSizeMB()), L" MB");
		}
		GLX::SetText(status, text);
	});
	GLX::BindEvent(dialog, GLX::FlowDialog::kShowPage, [status = NoRetain(status)](GLX::Object &, GLX::Event &)
	{
		status->Update();
		return false;
	});

	GLX::BindEvent(dialog, GLX::kRequestClose, [&app](GLX::Object &, GLX::Event &)
	{
		if (!app.IsBusy()) System::App::Quit();
		return true;
	});

	// The window starts out named after this program, which is "Installer" for every product.
	GLX::AttachAnimationClock(dialog, "window_title", [dialog = NoRetain(dialog), title = Join(app.GetProduct().b, L" Setup")](Float32) mutable
	{
		if (!title) return;
		dialog->GetWindow()->SetTitle(title);
		title.Clear();
	});

	if (!app.IsValid())
	{
		dialog->RegisterPage(kFailed, kDisabled, kExit, { .next = L"Finish" }, [](GLX::FlowDialog &)
		{
			return CreatePage(L"Setup Package Unavailable", L"The setup package is missing or invalid. Open the packaged product installer");
		});
		dialog->ShowPage(kFailed);
		Bootstrap::SetStyleSheet(dialog, kStylesheetPath);
		return dialog;
	}

	if (app.IsUninstaller())
	{
		dialog->RegisterPage(kWelcome, kExit, kProgress, { .prev = L"Cancel", .next = L"Uninstall" }, [name](GLX::FlowDialog &)
		{
			return CreatePage(Join(L"Uninstall ", name), L"This removes the program from your computer. Your documents and settings are kept");
		});
	}
	else dialog->RegisterPage(kWelcome, kExit, kLegal, { .prev = L"Cancel" }, [&app, name, updater = Reference<Updater>(Updater::Create(app.GetVersion()))](GLX::FlowDialog &)
	{
		auto headline = app.GetWelcome() ? WString() : Join(L"This wizard will install version ", app.GetVersion(), L" on your computer");
		return CreatePage(Join(L"Welcome to ", name), headline, CreateWelcome(app, updater));
	});

	dialog->RegisterPage(kLegal, kWelcome, kDisabled, {}, [&app, accepted](GLX::FlowDialog & dlg)
	{
		auto scroller = CreateScrollArea("LicenceScroller");

		auto page = CreatePage(L"License Agreement", L"Please read and accept the license agreement to continue", scroller);

		scroller->GetContent()->SetProperty(GLX::kvalue, GLX::Text::Create(app.GetLegalText(), true));
		
		auto button = GLX::AddInline(page, CreateButton(L"I accept the license agreement", {}, "CheckBox"));

		auto update_button = [&dlg, button](bool accepted)
		{
			GLX::Select(button, accepted);
			
			dlg.UpdateButton(kLegal, kButtonNext, accepted ? kComponents : kDisabled);
		};

		GLX::BindClick(button, [accepted, update_button]()
		{
			accepted->value = !accepted->value;
			update_button(accepted->value);
		});

		update_button(accepted->value);
		
		return page;
	});

	dialog->RegisterPage(kComponents, kLegal, kCustomise, {}, [&app](GLX::FlowDialog & dlg)
	{
		auto scroller = CreateScrollArea("OptionsList");

		auto page = CreatePage(L"What would you like to install?", app.GetComponentsText(), scroller);

		auto content = NoRetain(scroller->GetContent());

		auto update_navigation = [&app, &dlg]()
		{
			auto next = kOptions;
			app.EnumerateLocations([&next](Key32, WString::View, WString::View)
			{
				next = kCustomise;
			});
			dlg.UpdateButton(kComponents, kButtonNext, next);
			dlg.UpdateButton(kOptions, kButtonBack, next == kCustomise ? kCustomise : kComponents);
		};
		update_navigation();

		WString::View group;
		app.EnumerateComponents([&app, &group, content, update_navigation](const App::Component & component)
		{
			if (component.group != group) SetStyleID(GLX::AddInline(content, New<GLX::Label>(component.group)), "GroupTitle");
			else if (group) SetStyleID(GLX::AddInline(content, New<GLX::Object>()), "Separator");
			group = component.group;

			auto button = GLX::AddInline(content, CreateButton(component.name, component.id, component.details ? K32("DetailedCheckBox") : K32("CheckBox")));
			GLX::SetText(button, component.details, "details");

			GLX::Activate(button, component.optional);

			GLX::BindClick(button, [&app, id = component.id, update_navigation]()
			{
				app.ToggleComponent(id);
				update_navigation();
			});
		});


		AutoUpdate(app, content, [&app, content]()
		{
			for (auto & child : content)
			{
				GLX::Select(child, app.IsComponentEnabled(child.id));
			}
		});

		return page;
	});

	dialog->RegisterPage(kCustomise, kComponents, kOptions, {}, [&app](GLX::FlowDialog &)
	{
		auto scroller = CreateScrollArea("OptionsList");
		auto page = CreatePage(L"Select Locations", L"Select an install location for each component", scroller);
		auto content = NoRetain(scroller->GetContent());

		app.EnumerateLocations([&app, content](Key32 id, WString::View name, WString::View path)
		{
			auto row = GLX::AddInline(content, CreateButton(name, id, "LocationRow"));
			GLX::SetText(row, path, "location_path");
			GLX::BindClick(row, [&app, id, row = NoRetain(row)]()
			{
				if (auto chosen = GLX::ShowFolderDialog(true, GLX::GetText(row, "location_path")))
				{
					app.SetLocation(id, chosen);
				}
			});
		});

		AutoUpdate(app, content, [&app, content]()
		{
			app.EnumerateLocations([content](Key32 id, WString::View, WString::View path)
			{
				GLX::SetText(*GLX::QueryChildById(content, id), WString(path), "location_path");
			});
		});

		return page;
	});

	dialog->RegisterPage(kOptions, kComponents, kProgress, {}, [&app, name](GLX::FlowDialog & dlg)
	{
		auto scroller = CreateScrollArea("OptionsList");
		auto page = CreatePage(L"Ready to Install", Join(L"Click Next to install ", name), scroller);
		auto content = NoRetain(scroller->GetContent());
		dlg.UpdateButton(kOptions, kButtonNext, app.CanInstall() ? kProgress : kDisabled);

		if (auto warnings = app.GetWarnings())
		{
			auto notice = GLX::AddInline(content, New<GLX::Object>());
			notice->SetProperty(GLX::kvalue, GLX::Text::Create(warnings, true));
			SetStyleID(notice, "Notice");
		}

		app.EnumerateActions([&app, content](Key32 id, WString::View desc, bool checked)
		{
			auto button = GLX::AddInline(content, CreateButton(desc, id, "CheckBox"));
			GLX::Select(button, checked);
			GLX::BindClick(button, [&app, id, button = NoRetain(button)]()
			{
				GLX::Select(button, app.ToggleAction(id));
			});
		});

		return page;
	});

	dialog->RegisterPage(kProgress, kDisabled, kDisabled, {}, [&app, name](GLX::FlowDialog & dlg)
	{
		auto progress = New<GLX::Label>(L"0%");
		SetStyleID(progress, "Progress");
		auto region = Make<GLX::RangeProperty>(GLX::Range{ 0, 0 });
		progress->SetProperty("region", region);

		auto monitor = Make<ObjectOf<App::Monitor>>(app);
		GLX::AttachAnimationClock(progress, "install_progress", [&app, &dlg, progress = NoRetain(progress), region, monitor](Float32)
		{
			if (dlg.GetCurrentPage() != kProgress || !monitor->value.Poll()) return;

			if (!app.IsBusy())
			{
				auto next = kComplete;
				if (app.InstallFailed()) next = app.NeedsApproval() ? kApproval : app.CanRetry() ? kPaused : kFailed;
				dlg.ShowPage(next);
				return;
			}

			auto value = app.GetProgress();
			region->value.length = value;
			GLX::SetText(progress, Join(ToWString(UInt32(value * 100)), L"%"));
			progress->Realign();
		});
		app.Install();

		if (app.IsUninstaller()) return CreatePage(Join(L"Removing ", name), L"Please wait...", progress);
		return CreatePage(Join(L"Installing ", name), Join(L"Please wait while ", name, L" installs..."), progress);
	});

	dialog->RegisterPage(kPaused, kDisabled, kProgress, { .next = L"Retry" }, [&app](GLX::FlowDialog &)
	{
		auto error = New<GLX::Object>();
		auto problem = app.GetProblemPath();
		const bool multiline = bool(Search(problem, L'\n'));
		error->SetProperty(GLX::kvalue, GLX::Text::Create(problem, multiline));
		SetStyleID(error, multiline ? Key32("ErrorText") : Key32("ErrorPath"));
		return CreatePage(Platform::kWizardPresentation.retry_title, app.GetRetryHeadline(), error);
	});

	dialog->RegisterPage(kApproval, app.IsUninstaller() ? kWelcome : kOptions, kProgress, kPaused, { .next = L"Try Again" }, [&app](GLX::FlowDialog &)
	{
		const auto & presentation = Platform::kWizardPresentation;
		return CreatePage(presentation.approval_title, Join(app.IsUninstaller() ? L"Nothing has been removed yet. " : L"Nothing has been installed yet. ", presentation.approval_headline));
	});

	dialog->RegisterPage(kFailed, kDisabled, kExit, { .next = L"Finish" }, [&app](GLX::FlowDialog &)
	{
		auto message = app.GetErrorMessage();
		if (auto path = app.GetProblemPath(); path && Platform::kWizardPresentation.show_failure_path) message.Append(Join(L"\n", path));
		auto error = New<GLX::Label>(message);
		SetStyleID(error, "ErrorText");
		if (app.IsUninstaller()) return CreatePage(L"Uninstall Stopped", L"Some files could not be removed.", error);
		return CreatePage(L"Installation Stopped", L"Setup could not finish installing the selected components.", error);
	});

	dialog->RegisterPage(kComplete, kDisabled, REFLEX_DEBUG ? kWelcome : kExit, { .next = L"Finish" }, [&app, name](GLX::FlowDialog &)
	{
		const bool notes_left = bool(app.GetNotes());
		auto headline = Join(name, notes_left ? WString::View(L" is installed, with something left to do") : WString::View(L" is now ready to use"));
		if (app.IsUninstaller()) headline = Join(name, notes_left ? WString::View(L" was removed, with something left to do") : WString::View(L" was removed"));
		else if (app.NeedsRestart()) headline = Join(L"Restart your computer to finish setting up ", name);
		auto notes = New<GLX::Object>();
		notes->SetProperty(GLX::kvalue, GLX::Text::Create(app.GetNotes(), true));
		SetStyleID(notes, "Notice");
		return CreatePage(app.IsUninstaller() ? L"Uninstall Complete" : L"Setup Complete", headline, notes);
	});

	dialog->ShowPage(kWelcome);
	status->Update();

	Data::SetBool(dialog, GLX::kresizable, true);

	Bootstrap::SetStyleSheet(dialog, kStylesheetPath);

	return dialog;
}
